/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/worldclock/worldclock-module.c - 世界时钟弹窗模块（design.md §3.20）
 *
 * 右栏第 1 位（world-clock）：第 1 行固定"本地"、其后按设置列表顺序
 * 显示各城市"名称 时间"（批次 H 起本地与城市行同格式；F10 起格式
 * 默认 %R 可自定义，tick 间隔随含秒动态）。每行城市数 1|2 由
 * worldclock-per-row 设置；城市行/本地行均装入列均分 Grid 首列
 * （单城行时间与首列对齐）；store 变化实时重建。
 *
 * 等宽数字经 Pango tnum 字体特性（避免 GTK3 CSS 兼容性问题）；
 * 跟随主题 fg/bg，零硬编码色。
 */

#include "worldclock.h"
#include "worldclock-module.h"
#include "../../core/clock.h"
#include "../../core/format.h"
#include "../../panel-plugin/settings-store.h"
#include <gtk/gtk.h>
#include <glib/gi18n.h>

/* ── 行构建 ─────────────────────────────────────────────────────── */

/* 城市行部件集（重建时整体替换；tz 随行销毁） */
typedef struct
{
    GTimeZone *tz;          /* g_time_zone_new_identifier 一次，随行复用 */
    GtkWidget *time_label;
} WcRow;

static void
wc_rows_free (gpointer data)
{
    GPtrArray *rows = data;
    guint i;

    for (i = 0; i < rows->len; i++)
    {
        WcRow *row = g_ptr_array_index (rows, i);

        g_time_zone_unref (row->tz);
        g_slice_free (WcRow, row);
    }
    g_ptr_array_unref (rows);
}

static GPtrArray *
wc_rows_get (GtkWidget *rows_box)
{
    GPtrArray *rows = g_object_get_data (G_OBJECT (rows_box), "cal-wc-rows");

    if (rows == NULL)
    {
        rows = g_ptr_array_new ();
        g_object_set_data_full (G_OBJECT (rows_box), "cal-wc-rows", rows,
                                wc_rows_free);
    }
    return rows;
}

/* 时间标签：tabular-nums 防跳宽（Pango font-features，CSS 免解析风险） */
static void
label_set_tnum (GtkWidget *label)
{
    PangoAttrList *attrs = pango_attr_list_new ();

    pango_attr_list_insert (attrs, pango_attr_font_features_new ("tnum"));
    gtk_label_set_attributes (GTK_LABEL (label), attrs);
    pango_attr_list_unref (attrs);
}

/* 单个城市格：名称（左，ellipsize）+ 时间（右，tnum） */
static GtkWidget *
wc_city_cell_new (const gchar *name, GtkWidget **time_label_out)
{
    GtkWidget *cell = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *name_label = gtk_label_new (name);
    GtkWidget *time_label = gtk_label_new (NULL);

    gtk_label_set_ellipsize (GTK_LABEL (name_label), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign (GTK_LABEL (name_label), 0.0);
    gtk_widget_set_halign (name_label, GTK_ALIGN_FILL);
    gtk_widget_set_hexpand (name_label, TRUE);
    gtk_widget_set_valign (time_label, GTK_ALIGN_START);
    gtk_widget_set_halign (time_label, GTK_ALIGN_END);
    label_set_tnum (time_label);
    gtk_box_pack_start (GTK_BOX (cell), name_label, TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (cell), time_label, FALSE, FALSE, 0);
    *time_label_out = time_label;
    return cell;
}

/* ── 城市行重建（store 驱动） ───────────────────────────────────── */

/* 有效时间格式（验收调整批次 F5：默认/自定义 双态，默认 "%R"；
 * NULL store = 测试环境用内置默认） */
static const gchar *
wc_time_format (CalSettingsStore *store)
{
    if (store == NULL)
        return cal_settings_store_get_default_worldclock_time_format ();
    return cal_settings_store_get_effective_worldclock_time_format (store);
}

/* tick 间隔随格式含秒与否动态判定（验收调整批次 F5；同面板标签机制） */
static guint
wc_time_interval_ms (CalSettingsStore *store)
{
    return cal_format_has_seconds (wc_time_format (store)) ? 1000 : 60000;
}

/* 渲染城市行时间（rebuild 后立即调用 + tick 调用——重建的新行
 * 标签为空，若只靠"分钟变化才重绘"会空白到下一分钟，批次 K） */
static void
wc_render_city_rows (GPtrArray *rows, gint64 unix_time, const gchar *fmt)
{
    guint i;

    for (i = 0; i < rows->len; i++)
    {
        WcRow *row = g_ptr_array_index (rows, i);
        GDateTime *utc = g_date_time_new_from_unix_utc (unix_time);
        GDateTime *city = g_date_time_to_timezone (utc, row->tz);
        gchar *text = g_date_time_format (city, fmt);

        gtk_label_set_text (GTK_LABEL (row->time_label), text);
        g_free (text);
        g_date_time_unref (city);
        g_date_time_unref (utc);
    }
}

static void
wc_rebuild_rows (CalSettingsStore *store, GtkWidget *rows_box)
{
    GtkContainer *box = GTK_CONTAINER (rows_box);
    GPtrArray *rows = wc_rows_get (rows_box);
    const gchar *encoded;
    GPtrArray *entries;
    GPtrArray *cells;           /* 顺序与 rows 对齐的城市格 */
    gint per_row;
    GtkWidget *current_grid = NULL;
    gint in_row = 0;
    guint i;
    GList *children, *iter;

    /* 清空旧行与其 tz 缓存 */
    children = gtk_container_get_children (box);
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (box, GTK_WIDGET (iter->data));
    g_list_free (children);
    g_ptr_array_set_size (rows, 0);

    if (store == NULL)
        return;

    per_row = cal_settings_store_get_worldclock_per_row (store);
    if (per_row < 1)
        per_row = 1;
    if (per_row > 2)
        per_row = 2;

    encoded = cal_settings_store_get_worldclock_cities (store);
    entries = cal_worldclock_entries_parse (encoded);
    cells = g_ptr_array_new ();
    for (i = 0; i < entries->len; i++)
    {
        CalWorldclockEntry *entry = g_ptr_array_index (entries, i);
        GtkWidget *cell, *time_label;
        WcRow *row;
        GTimeZone *tz;

        /* 停用城市 = 保留配置不显示（阶段 10；类似删除，notify 即时生效）；
         * 显示顺序 = 启用组行序 = 设置列表勾选序 */
        if (!entry->enabled)
            continue;

        /* parse 已校验时区；异常（tzdata 变动）退 UTC 占位 */
        tz = g_time_zone_new_identifier (entry->tz_id);
        if (tz == NULL)
            tz = g_time_zone_new_identifier ("UTC");

        cell = wc_city_cell_new (entry->name, &time_label);
        g_ptr_array_add (cells, cell);

        row = g_slice_new0 (WcRow);
        row->tz = tz;
        row->time_label = time_label;
        g_ptr_array_add (rows, row);
    }
    g_ptr_array_unref (entries);

    /* 按每行城市数分组装箱（2 = 同行并排两城）。用 GtkGrid 列均分固定
     * 列位（F10 修正：单数城市时末行仅一格——hbox+expand 会让该格横跨
     * 整行，时间标签右对齐到第二列位置；Grid 列位固定使末行单城时间
     * 与上方首列时间对齐） */
    for (i = 0; i < cells->len; i++)
    {
        GtkWidget *cell = g_ptr_array_index (cells, i);

        if (current_grid == NULL || in_row >= per_row)
        {
            current_grid = gtk_grid_new ();
            gtk_grid_set_column_homogeneous (GTK_GRID (current_grid), TRUE);
            if (per_row > 1)
                gtk_grid_set_column_spacing (GTK_GRID (current_grid), 12);
            /* 行 Grid 必须横向扩展到模块全宽：列均分只在单个 Grid 内部
             * 生效，各行 Grid 各自等于自身自然宽的话，末行单格 Grid 宽
             * 仍只有一格、列位不对齐（首轮修正未生效的根因）。hexpand
             * 使所有行 Grid 等宽 → 列几何跨行一致 */
            gtk_widget_set_hexpand (current_grid, TRUE);
            gtk_box_pack_start (GTK_BOX (rows_box), current_grid,
                                FALSE, FALSE, 0);
            in_row = 0;
        }
        gtk_grid_attach (GTK_GRID (current_grid), cell, in_row, 0, 1, 1);
        in_row++;
    }
    g_ptr_array_unref (cells);

    /* 重建的新行必须自行 show：弹窗关闭只是 hide（窗口与模块复用），
     * 初始 show_all 不会再跑——不 show 则新行不可见（批次 I：设置增删
     * 城市后弹窗模块"无变化"、调整布局整面板重建才显示的根因；
     * 同阶段 3 批次 G 教训） */
    gtk_widget_show_all (rows_box);

    /* 新行标签为空：立即渲染当前时间（否则空白到下一分钟，批次 K） */
    {
        GDateTime *now = g_date_time_new_now_local ();

        wc_render_city_rows (rows, g_date_time_to_unix (now),
                             wc_time_format (store));
        g_date_time_unref (now);
    }
}

/* store 变化（connect_object 到模块 widget，widget 销毁自动断开） */
static void
wc_on_entries_changed (GObject *store, GParamSpec *pspec, GtkWidget *rows_box)
{
    (void) pspec;
    wc_rebuild_rows (CAL_SETTINGS_STORE (store), rows_box);
}

/* ── 时间刷新 ───────────────────────────────────────────────────── */

/* 模块状态（挂在外层内容 box 上） */
typedef struct
{
    CalSettingsStore *store;    /* 引用（时间格式读取；销毁时解） */
    CalClock *clock;            /* 间隔随格式含秒动态（F5），弹窗可见期间
                                 * 存在（显隐联动，修复批次 W；原"模块随
                                 * 弹窗销毁即常驻成立"注释系误——关闭仅
                                 * hide 复用，时钟自首次打开常驻至卸载/
                                 * 重建，违 B-5"关闭即停"） */
    GtkWidget *local_time_label;
    GtkWidget *rows_box;
} WcState;

static void
wc_state_free (gpointer data)
{
    WcState *state = data;

    g_clear_object (&state->clock);
    g_clear_object (&state->store);
    g_slice_free (WcState, state);
}

static void
wc_update_times (WcState *state, GDateTime *now)
{
    const gchar *fmt = wc_time_format (state->store);
    gchar *local_text;

    /* 行 1：本地（每秒；批次 H 起与城市行格式一致；F5 起格式可自定义） */
    local_text = g_date_time_format (now, fmt);
    gtk_label_set_text (GTK_LABEL (state->local_time_label), local_text);
    g_free (local_text);

    /* 城市行：批次 H 起含秒逐秒重渲染（原分钟对齐优化废止）；F5 起间隔
     * 随格式含秒动态判定 */
    wc_render_city_rows (wc_rows_get (state->rows_box),
                         g_date_time_to_unix (now), fmt);
}

static void
wc_on_tick (CalClock *clock, GDateTime *now, gpointer user_data)
{
    (void) clock;
    wc_update_times (user_data, now);
}

/* 时间格式变化（F5）：立即按新格式重渲染 + tick 间隔动态调整（行无需
 * 重建——名称/时区不变，仅时间文本与刷新频率随格式；state 经 rows_box
 * 数据键反查） */
static void
wc_on_time_format_changed (GObject *store, GParamSpec *pspec,
                           GtkWidget *rows_box)
{
    WcState *state = g_object_get_data (G_OBJECT (rows_box), "cal-wc-state");
    GDateTime *now;

    (void) store;
    (void) pspec;
    if (state == NULL)
        return;

    if (state->clock != NULL)
        cal_clock_set_interval (state->clock, wc_time_interval_ms (state->store));
    now = g_date_time_new_now_local ();
    wc_update_times (state, now);
    g_date_time_unref (now);
}

/* 网格选中日变化等触发的模块广播 update：时间照常刷新（不依赖 selected） */
static void
wc_module_update (CalSettingsStore *store, GtkWidget *widget, GDateTime *selected)
{
    WcState *state = g_object_get_data (G_OBJECT (widget), "cal-worldclock");
    GDateTime *now = g_date_time_new_now_local ();

    (void) store;
    (void) selected;
    if (state != NULL)
        wc_update_times (state, now);
    g_date_time_unref (now);
}

/* ── 模块 create ───────────────────────────────────────────────── */

static GtkWidget *
wc_module_create (CalSettingsStore *store)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *local_cell, *time_label;
    WcState *state = g_slice_new0 (WcState);

    state->store = (store != NULL) ? g_object_ref (store) : NULL;

    /* 行 1：固定"本地"（不存配置、不可删、恒最前）。装入与城市行同构
     * 的列均分 Grid 首列（F10：单城行时间与首列对齐——本地行同样生效，
     * 时间标签列位与各城市行对齐） */
    {
        GtkWidget *local_grid = gtk_grid_new ();
        gint per_row = cal_settings_store_get_worldclock_per_row (store);

        gtk_grid_set_column_homogeneous (GTK_GRID (local_grid), TRUE);
        if (per_row > 1)
            gtk_grid_set_column_spacing (GTK_GRID (local_grid), 12);
        /* 与城市行 Grid 同宽（模块全宽）——本地时间列位对齐的前提 */
        gtk_widget_set_hexpand (local_grid, TRUE);
        local_cell = wc_city_cell_new (_ ("Local"), &time_label);
        state->local_time_label = time_label;
        gtk_grid_attach (GTK_GRID (local_grid), local_cell, 0, 0, 1, 1);
        gtk_box_pack_start (GTK_BOX (box), local_grid, FALSE, FALSE, 0);
    }
    state->rows_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    /* 与本地行 Grid 同宽（模块全宽）——城市行 Grid 扩展的承载体 */
    gtk_widget_set_hexpand (state->rows_box, TRUE);
    /* 状态指针借宿行容器（时间格式变化路径经 rows_box 反查 state） */
    g_object_set_data (G_OBJECT (state->rows_box), "cal-wc-state", state);
    gtk_box_pack_start (GTK_BOX (box), state->rows_box, FALSE, FALSE, 0);

    /* 城市行（store 驱动重建；NULL store = 测试环境） */
    wc_rebuild_rows (store, state->rows_box);
    if (store != NULL)
    {
        g_signal_connect_object (store, "notify::worldclock-cities",
                                 G_CALLBACK (wc_on_entries_changed),
                                 state->rows_box, 0);
        g_signal_connect_object (store, "notify::worldclock-per-row",
                                 G_CALLBACK (wc_on_entries_changed),
                                 state->rows_box, 0);
        /* 时间格式变化 → 立即重渲染 + tick 间隔动态调整（F5；无需重建行） */
        g_signal_connect_object (store, "notify::worldclock-time-format",
                                 G_CALLBACK (wc_on_time_format_changed),
                                 state->rows_box, 0);
        g_signal_connect_object (store, "notify::worldclock-time-format-mode",
                                 G_CALLBACK (wc_on_time_format_changed),
                                 state->rows_box, 0);
    }

    /* 1s CalClock 不在 create 创建：随弹窗显隐生灭（修复批次 W，
     * B-5"关闭即停"），由 set_active 广播启动/销毁 */

    g_object_set_data_full (G_OBJECT (box), "cal-worldclock", state,
                            wc_state_free);
    return box;
}

/* ── 时钟启停（tooltip 同款形态：panel-button.c
 *    cal_panel_button_stop_tooltip_clock）────────────────────────── */

/* 启动：创建 CalClock（间隔随格式含秒动态，F5）并挂接；挂接即渲染一次
 * （防陈旧显示）。幂等（已存在则不动） */
static void
wc_clock_start (WcState *state)
{
    GDateTime *now;

    if (state->clock != NULL)
        return;
    state->clock = cal_clock_new (wc_time_interval_ms (state->store));
    g_signal_connect (state->clock, CAL_CLOCK_SIGNAL_TICK,
                      G_CALLBACK (wc_on_tick), state);
    now = g_date_time_new_now_local ();
    wc_update_times (state, now);
    g_date_time_unref (now);
}

/* 停止并销毁（非暂停）：断开 + 释放。幂等（已停止则不动） */
static void
wc_clock_stop (WcState *state)
{
    if (state->clock == NULL)
        return;
    g_signal_handlers_disconnect_by_data (G_OBJECT (state->clock), state);
    g_clear_object (&state->clock);
}

/* 弹窗显隐联动（CalPopupModule.set_active 可选钩子）：
 * active = 弹窗可见（show 广播）/ 不可见（hide 广播、重建替换） */
static void
wc_module_set_active (GtkWidget *widget, gboolean active)
{
    WcState *state = g_object_get_data (G_OBJECT (widget), "cal-worldclock");

    if (state == NULL)
        return;
    if (active)
        wc_clock_start (state);
    else
        wc_clock_stop (state);
}

/* ── 模块表与 feature ─────────────────────────────────────────── */

static const CalPopupModule worldclock_modules[] =
{
    {
        "world-clock",
        N_ ("World Time"),
        "right", 0,             /* 默认布局 R:0（用户定稿 2026-11-08） */
        wc_module_create,
        wc_module_update,
        wc_module_set_active,   /* 显隐联动（修复批次 W）：秒级 tick 生灭 */
    },
};

static const CalPopupModule *
worldclock_get_popup_modules (gsize *n)
{
    if (n != NULL)
        *n = G_N_ELEMENTS (worldclock_modules);
    return worldclock_modules;
}

static const CalFeature worldclock_feature =
{
    "worldclock",
    N_ ("World Time"),
    worldclock_get_popup_modules,
    NULL,                       /* 网格副行与世界时间无关 */
    cal_worldclock_create_settings_block,
    NULL,                       /* 无"月历面板"行（阶段 6 U-1） */
};

const CalFeature *
cal_feature_worldclock (void)
{
    return &worldclock_feature;
}
