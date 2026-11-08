/*
 * features/traditional/traditional.c - 传统历法 feature 实现（design.md §3.6/§3.10）
 *
 * - （2026-11-07 调整）传统历法详情并入核心 date-detail 模块；原
 *   选择后端格式化）+ 命中节日时追加"· 节日名"；未启用传统历法显示"—"。
 * - festival-info（"节日信息"）：选中日全部命中逐行列出（类别标注），无命中
 *   显示"—"；custom 条目标注"自定义"。
 * - 网格副行文本：festival-data 源链解析（custom → 启用类别按优先级 →
 *   所选后端日名兜底）。
 * - 设置区块：传统历法合并下拉（ICU 项按探测可用性显示）+ 副行优先级
 *   双列表（上/下排序、左/右启停，design.md §3.8/§3.12）。
 * - 数据热重载：GFileMonitor → "reloaded" 信号 → 各模块即时刷新。
 */

#include "traditional.h"
#include "festival-data.h"
#include "chinese-lunar.h"
#include "icu-backend.h"
#include <glib/gi18n.h>

/* ── 后端解析与可用性策略 ──────────────────────────────────────── */

static const CalTradBackend *
backend_by_id (const gchar *id)
{
    if (id == NULL || *id == '\0' || g_strcmp0 (id, "none") == 0)
        return NULL;
    if (g_strcmp0 (id, "lunar-zh") == 0)
        return (CalTradBackend *) cal_trad_backend_lunar_zh ();
    if (g_strcmp0 (id, "icu:chinese") == 0
        || g_strcmp0 (id, "icu:buddhist") == 0)
    {
        /* 阶段 6 U-1：所选 ICU 历法缺失（包卸载）→ NULL（配置值保留，
         * 详情行隐藏；重装后下一次探测恢复） */
        if (!cal_trad_icu_available ())
            return NULL;
        return (g_strcmp0 (id, "icu:chinese") == 0)
            ? cal_trad_backend_icu_chinese ()
            : cal_trad_backend_icu_buddhist ();
    }
    g_warning ("traditional-calendar 未知历法 id \"%s\"，回退内置农历", id);
    return (CalTradBackend *) cal_trad_backend_lunar_zh ();
}

const CalTradBackend *
cal_traditional_backend_from_setting (CalSettingsStore *store)
{
    g_return_val_if_fail (store == NULL || CAL_IS_SETTINGS_STORE (store), NULL);

    if (store == NULL)
        return NULL;
    /* 阶段 6 U-1：启用开关与历法选择分离——未启用或历法缺失（icu:* 而
     * 运行时不可用）均返回 NULL（详情行隐藏、无农历兜底） */
    if (!cal_settings_store_get_traditional_enabled (store))
        return NULL;
    return backend_by_id (cal_settings_store_get_traditional_calendar (store));
}

/* ── 副行优先级：启用顺序解析 ──────────────────────────────────── */

/* 当前生效的启用顺序（设置串；空 = 注册默认序）。返回 g_strfreev 可释放数组 */
static gchar **
enabled_order_from_store (CalSettingsStore *store)
{
    const gchar *setting;

    if (store == NULL)
        return NULL;
    setting = cal_settings_store_get_day_text_priority (store);
    if (setting == NULL || *setting == '\0')
        return NULL;
    return g_strsplit (setting, ",", -1);
}

/* ── 文本构建 ─────────────────────────────────────────────────── */

/* 农历类（lunar-zh / icu:chinese）详情组合（阶段 6 U-4，design.md
 * §3.22）：`农历 生肖年[闰]月名日名 干支年[干支月]干支日`——
 * 干支日 = (JDN+50) mod 60（1949-10-01 甲子日等 4 锚点校准）；
 * 干支月 = 最近已过"节"定月支 + 五虎遁定月干（2021–2028 权威节气
 * 数据，范围外省略月干支段）；年段 = 农历年干支（正月初一界，与
 * 生肖一致）。 */
static const struct
{
    const gchar *slug;
    gint zhi;                   /* 月支：子=0 .. 亥=11 */
} TERM_BRANCHES[] =
{
    { "lichun", 2 }, { "jingzhe", 3 }, { "qingming", 4 }, { "lixia", 5 },
    { "mangzhong", 6 }, { "xiaoshu", 7 }, { "liqiu", 8 }, { "bailu", 9 },
    { "hanlu", 10 }, { "lidong", 11 }, { "daxue", 0 }, { "xiaohan", 1 },
};

static const gchar *const GZ_STEMS[] =
{
    "甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸",
};

static const gchar *const GZ_BRANCHES[] =
{
    "子", "丑", "寅", "卯", "辰", "巳", "午", "未", "申", "酉", "戌", "亥",
};

static gchar *
compose_lunar_detail (const CalTradDate *ld, GDateTime *day)
{
    gchar zodiac[16], gy[16], gm[16] = "";
    gint year = g_date_time_get_year (day);
    gint best_zhi = -1, best_term_year = 0;
    const gchar *best_slug = NULL;
    gint64 best_unix = -1;      /* 最近已过节气的 unix 秒（不持有 GDateTime
                                 * ——批次的教训：best 指向循环内 unref 的
                                 * term 会构成 use-after-free） */
    gint yy, didx;
    guint t;

    cal_lunar_zodiac (ld->year, zodiac, sizeof zodiac);
    cal_lunar_ganzhi_year (ld->year, gy, sizeof gy);

    /* 干支月：当年与上一年中，最近一个已过（含当日）的"节" */
    for (yy = year; yy >= year - 1; yy--)
    {
        for (t = 0; t < G_N_ELEMENTS (TERM_BRANCHES); t++)
        {
            GDateTime *term = cal_festival_data_get_solar_term_day (
                cal_festival_data_get_default (), yy,
                TERM_BRANCHES[t].slug);

            if (term == NULL)
                continue;
            if (g_date_time_compare (term, day) <= 0
                && g_date_time_to_unix (term) > best_unix)
            {
                best_zhi = TERM_BRANCHES[t].zhi;
                best_slug = TERM_BRANCHES[t].slug;
                best_term_year = yy;
                best_unix = g_date_time_to_unix (term);
            }
            g_date_time_unref (term);
        }
    }

    if (best_zhi >= 0)
    {
        /* 月段所属干支年：小寒（丑月）在立春前 → 上一年干支年 */
        gint owning = (g_strcmp0 (best_slug, "xiaohan") == 0)
            ? best_term_year - 1 : best_term_year;
        gint cyc = (owning - 4) % 60;
        gint first_stem, stem;

        if (cyc < 0)
            cyc += 60;
        /* 五虎遁：甲己丙寅起、乙庚戊寅、丙辛庚寅、丁壬壬寅、戊癸甲寅 */
        first_stem = (2 * (cyc % 10) + 2) % 10;
        stem = (first_stem + (best_zhi - 2 + 12) % 12) % 10;
        g_snprintf (gm, sizeof gm, "%s%s月", GZ_STEMS[stem],
                    GZ_BRANCHES[best_zhi]);
    }

    /* JDN = unix 天数 + 2440588（1970-01-01 的整数 JDN），(JDN+49)%60
     * 为日干支序（甲子=0；1949-10-01 甲子日与 lunar_python 多锚点校准） */
    didx = ((gint) (g_date_time_to_unix (day) / 86400) + 2440588 + 49) % 60;
    /* 阶段 6 验收批 P：三段间用间隔符（与 festival-info " · " 一致） */
    return g_strdup_printf ("农历 · %s年%s%s · %s年%s%s%s日",
                            zodiac,
                            cal_lunar_month_name (ld->month,
                                                  ld->leap_month),
                            cal_lunar_day_name (ld->day),
                            gy, gm,
                            GZ_STEMS[didx % 10], GZ_BRANCHES[didx % 12]);
}

/* 农历类后端判定（详情新格式适用面：内置农历与 ICU 农历） */
static gboolean
backend_is_lunar_type (const CalTradBackend *backend)
{
    return backend != NULL
        && (g_strcmp0 (backend->id, "lunar-zh") == 0
            || g_strcmp0 (backend->id, "icu:chinese") == 0);
}

/* tooltip 传统历法行轻量格式（阶段 6 验收批 O 用户定稿）：仅
 * "生肖年[闰]月名日名"（如 马年十月十一）——无"农历"前缀与干支记法；
 * 干支全式只保留在弹窗日期详情 */
static gchar *
compose_lunar_tooltip (const CalTradDate *ld)
{
    gchar zodiac[16];

    cal_lunar_zodiac (ld->year, zodiac, sizeof zodiac);
    return g_strdup_printf ("%s年%s%s", zodiac,
                            cal_lunar_month_name (ld->month,
                                                  ld->leap_month),
                            cal_lunar_day_name (ld->day));
}

static gchar *
build_detail_text (CalSettingsStore *store, GDateTime *selected)
{
    const CalTradBackend *backend = cal_traditional_backend_from_setting (store);
    CalTradDate ld = { 0, };
    gchar *detail = NULL;

    /* 2026-11-07 起为"纯历法描述"（无节日后缀）——节日命中归
     * festival-info 模块与 tooltip 单独成行 */
    if (backend == NULL)
        detail = g_strdup ("—");            /* 未启用传统历法 */
    else if (backend->convert (backend, selected, &ld))
    {
        if (backend_is_lunar_type (backend))
            detail = compose_lunar_detail (&ld, selected);
        else
            detail = backend->format_detail (backend, &ld);
    }
    else
        detail = g_strdup (_ ("Out of supported range (1900-2100)"));

    return detail;
}

gchar *
cal_traditional_build_detail_text (CalSettingsStore *store, GDateTime *day)
{
    return build_detail_text (store, day);
}

/* 每格 tooltip（2026-11-07 用户规格）：每项一行——①完整公历（日期+星期）
 * ②完整传统历法（干支（生肖）年月名日名；未启用/超范围则整行省略）
 * ③命中的节日（按优先级序，每条一行）；②③无则不显示 */
gchar *
cal_traditional_build_tooltip_text (CalSettingsStore *store, GDateTime *day)
{
    const CalTradBackend *backend = cal_traditional_backend_from_setting (store);
    CalFestivalData *data = cal_festival_data_get_default ();
    gchar **enabled_order = enabled_order_from_store (store);
    GString *out = g_string_new (NULL);
    /* 阶段 6 验收批 P：首行 = 区域默认日期格式（%x），无星期 */
    gchar *gregorian = g_date_time_format (day, "%x");

    g_string_append (out, gregorian);

    if (backend != NULL)
    {
        CalTradDate ld = { 0, };

        if (backend->convert (backend, day, &ld))
        {
            gchar *detail = backend_is_lunar_type (backend)
                ? compose_lunar_tooltip (&ld)
                : backend->format_detail (backend, &ld);

            if (detail != NULL && *detail != '\0')
            {
                g_string_append_c (out, '\n');
                g_string_append (out, detail);
            }
            g_free (detail);
        }
        /* 转换失败（超出支持范围）→ 传统历法行整行省略 */
    }

    {
        GPtrArray *hits = cal_festival_data_get_hits (
            data, day, (const gchar * const *) enabled_order);
        GPtrArray *shown = g_ptr_array_new ();      /* 已显示简称（去重） */
        gboolean first = TRUE;
        guint i, j;

        /* 2026-11-07 用户反馈：命中节日合并为一行（英文逗号+空格分隔），
         * 与传统历法行之间换行（L 轮回归修复：漏了行首换行）；
         * 2026-11-08 起网格 tooltip 节日行用简称 sname（缺省回退 name，
         * design.md §3.15）；批次 G：相同简称只显示一个（同一节日常
         * 同时命中传统节日与法定假日两类别） */
        if (hits->len > 0)
            g_string_append_c (out, '\n');
        for (i = 0; i < hits->len; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);
            gboolean dup = FALSE;

            for (j = 0; j < shown->len && !dup; j++)
                dup = g_strcmp0 (g_ptr_array_index (shown, j),
                                 item->sname) == 0;
            if (dup)
                continue;
            g_ptr_array_add (shown, item->sname);
            if (!first)
                g_string_append (out, ", ");
            first = FALSE;
            g_string_append (out, item->sname);
        }
        g_ptr_array_unref (shown);
        g_ptr_array_unref (hits);
    }

    g_strfreev (enabled_order);
    g_free (gregorian);
    return g_string_free (out, FALSE);
}

/* ── festival-info 渲染 ────────────────────────────────────────── */

static GtkWidget *
special_days_line_new (const gchar *text)
{
    GtkWidget *label = gtk_label_new (text);

    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (label), 0.0);
    gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
    return label;
}

static void
fill_special_days (CalSettingsStore *store, GtkWidget *lines,
                   GDateTime *selected)
{
    CalFestivalData *data = cal_festival_data_get_default ();
    gchar **enabled_order = enabled_order_from_store (store);
    GPtrArray *hits;
    GPtrArray *cats;
    GList *children, *iter;
    guint i;

    /* 清空旧行 */
    children = gtk_container_get_children (GTK_CONTAINER (lines));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (lines), GTK_WIDGET (iter->data));
    g_list_free (children);

    hits = cal_festival_data_get_hits (data, selected,
                                       (const gchar * const *) enabled_order);
    /* 类别显示名一次性取回（深拷贝数组），在全部行拼完后再释放——
     * 之前在循环内 unref 后仍引用 display_name，构成 use-after-free
     * （表现为节日信息乱码且随每次刷新变化） */
    cats = hits->len > 0
        ? cal_festival_data_get_categories (data) : NULL;

    if (hits->len == 0)
    {
        /* 阶段 6 U-3：无命中显示空白（不再渲染"—"行） */
    }
    else
    {
        for (i = 0; i < hits->len; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);
            gchar *text;
            const gchar *category;

            if (item->is_custom)
            {
                category = _ ("Custom");
            }
            else
            {
                /* 类别标注：数据文件的类型显示名（locale 已解析） */
                guint j;

                category = item->type_id;
                for (j = 0; cats != NULL && j < cats->len; j++)
                {
                    CalFestivalCategory *cat = g_ptr_array_index (cats, j);

                    if (g_strcmp0 (cat->type_id, item->type_id) == 0)
                    {
                        category = cat->display_name;
                        break;
                    }
                }
            }

            /* 2026-11-09 起带时刻条目格式 = 类别·名称 (HH:MM[:SS])
             * （节气等，design.md §3.21）；普通条目仍 类别·名称 */
            text = cal_festival_data_format_line (category, item);
            gtk_box_pack_start (GTK_BOX (lines), special_days_line_new (text),
                                FALSE, FALSE, 0);
            g_free (text);
        }
    }
    if (cats != NULL)
        g_ptr_array_unref (cats);
    g_ptr_array_unref (hits);
    g_strfreev (enabled_order);

    gtk_widget_show_all (lines);
}

/* ── 模块 create / update ─────────────────────────────────────── */

typedef struct
{
    CalSettingsStore *store;    /* traditional-calendar/day-text-priority 读取 */
    GtkWidget *lines;           /* festival-info：逐行命中的 GtkBox */
    GDateTime *last_selected;   /* 最近一次选中日（热重载刷新用，NULL=今天） */
} TradModuleState;

static void
trad_module_state_free (gpointer user_data)
{
    TradModuleState *state = user_data;

    if (state->store != NULL)
        g_object_unref (state->store);
    if (state->last_selected != NULL)
        g_date_time_unref (state->last_selected);
    g_slice_free (TradModuleState, state);
}

static TradModuleState *
trad_module_get_state (GtkWidget *widget)
{
    return g_object_get_data (G_OBJECT (widget), "cal-trad-state");
}

void cal_traditional_module_update (CalSettingsStore *store,
                                    GtkWidget        *widget,
                                    GDateTime        *selected);

/* 数据热重载：以上次选中日（缺省今天）重渲染本模块 */
static void
on_data_reloaded (CalFestivalData *data, GtkWidget *widget)
{
    TradModuleState *state = trad_module_get_state (widget);
    GDateTime *selected;

    (void) data;
    if (state == NULL)
        return;

    selected = (state->last_selected != NULL)
        ? g_date_time_ref (state->last_selected)
        : g_date_time_new_now_local ();
    cal_traditional_module_update (state->store, widget, selected);
    g_date_time_unref (selected);
}

static GtkWidget *
trad_module_create (CalSettingsStore *store)
{
    TradModuleState *state;
    GtkWidget *widget;

    state = g_slice_new0 (TradModuleState);
    state->store = (store != NULL) ? g_object_ref (store) : NULL;
    state->lines = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    widget = state->lines;

    g_object_set_data_full (G_OBJECT (widget), "cal-trad-state", state,
                            trad_module_state_free);

    /* 数据热重载 → 本模块即时刷新（widget 销毁自动断开） */
    g_signal_connect_object (cal_festival_data_get_default (),
                             CAL_FESTIVAL_DATA_SIGNAL_RELOADED,
                             G_CALLBACK (on_data_reloaded),
                             widget, 0);

    return widget;
}

GtkWidget *
cal_traditional_module_create_special_days (CalSettingsStore *store)
{
    return trad_module_create (store);
}

void
cal_traditional_module_update (CalSettingsStore *store,
                               GtkWidget        *widget,
                               GDateTime        *selected)
{
    TradModuleState *state;

    g_return_if_fail (widget != NULL);
    g_return_if_fail (selected != NULL);

    state = trad_module_get_state (widget);
    if (state == NULL)
        return;

    /* 记住选中日（热重载时按它重渲染） */
    if (state->last_selected != NULL)
        g_date_time_unref (state->last_selected);
    state->last_selected = g_date_time_ref (selected);

    fill_special_days (store, state->lines, selected);
}

/* ── 设置区块 UI（design.md §3.8/§3.12） ────────────────────────── */

typedef struct
{
    CalSettingsStore *store;
    GtkWidget *enabled_list;    /* 启用类别（GtkListBox） */
    GtkWidget *disabled_list;   /* 停用类别 */
    GtkWidget *btn_up;
    GtkWidget *btn_down;
    GtkWidget *btn_enable;      /* ←：停用 → 启用 */
    GtkWidget *btn_disable;     /* →：启用 → 停用 */
    gboolean   syncing;         /* 重填列表期间抑制信号 */
} TradSettingsState;

static void
trad_settings_state_free (gpointer data)
{
    TradSettingsState *state = data;

    g_clear_object (&state->store);
    g_slice_free (TradSettingsState, state);
}

/* 把当前启用顺序写回 store（逗号连接类别 id） */
static void
priority_list_commit (TradSettingsState *state)
{
    GString *out = g_string_new (NULL);
    GList *children, *iter;

    children = gtk_container_get_children (GTK_CONTAINER (state->enabled_list));
    for (iter = children; iter != NULL; iter = iter->next)
    {
        const gchar *id = g_object_get_data (G_OBJECT (iter->data),
                                             "cal-category-id");

        if (id != NULL)
        {
            if (out->len > 0)
                g_string_append_c (out, ',');
            g_string_append (out, id);
        }
    }
    g_list_free (children);
    if (state->store != NULL)
        cal_settings_store_set_day_text_priority (state->store, out->str);
    g_string_free (out, TRUE);
}

static GtkWidget *
category_row_new (const gchar *type_id, const gchar *display_name)
{
    GtkWidget *row = gtk_list_box_row_new ();
    GtkWidget *label = gtk_label_new (display_name);

    g_object_set_data_full (G_OBJECT (row), "cal-category-id",
                            g_strdup (type_id), g_free);
    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_container_add (GTK_CONTAINER (row), label);
    gtk_widget_set_margin_start (label, 6);
    gtk_widget_set_margin_top (label, 2);
    gtk_widget_set_margin_bottom (label, 2);
    return row;
}

static void priority_buttons_update (TradSettingsState *state);

static void
priority_list_refresh (TradSettingsState *state)
{
    CalFestivalData *data = cal_festival_data_get_default ();
    GPtrArray *cats = cal_festival_data_get_categories (data);
    gchar **order = enabled_order_from_store (state->store);
    GList *children, *iter;
    guint i;
    gint j;

    state->syncing = TRUE;

    children = gtk_container_get_children (GTK_CONTAINER (state->enabled_list));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (state->enabled_list),
                              GTK_WIDGET (iter->data));
    g_list_free (children);
    children = gtk_container_get_children (GTK_CONTAINER (state->disabled_list));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (state->disabled_list),
                              GTK_WIDGET (iter->data));
    g_list_free (children);

    if (order == NULL)
    {
        /* 空设置 = 全部启用、按类别发现序（与源链默认序一致） */
        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);

            gtk_list_box_insert (GTK_LIST_BOX (state->enabled_list),
                                 category_row_new (cat->type_id,
                                                   cat->display_name), -1);
        }
    }
    else
    {
        /* 非空设置：启用行按存储顺序渲染（批次 N 修复——此前按发现序
         * 插入、忽略存储序，重开设置总是回到字母序，同阶段 4 批次 G
         * 布局列表问题）；未列出的类别 = 停用（发现序追加） */
        for (j = 0; order[j] != NULL; j++)
            for (i = 0; i < cats->len; i++)
            {
                CalFestivalCategory *cat = g_ptr_array_index (cats, i);

                if (g_strcmp0 (order[j], cat->type_id) == 0)
                {
                    gtk_list_box_insert (
                        GTK_LIST_BOX (state->enabled_list),
                        category_row_new (cat->type_id, cat->display_name),
                        -1);
                    break;
                }
            }
        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);
            gboolean listed = FALSE;

            for (j = 0; order[j] != NULL && !listed; j++)
                listed = g_strcmp0 (order[j], cat->type_id) == 0;
            if (!listed)
                gtk_list_box_insert (
                    GTK_LIST_BOX (state->disabled_list),
                    category_row_new (cat->type_id, cat->display_name), -1);
        }
    }
    g_strfreev (order);
    g_ptr_array_unref (cats);
    gtk_widget_show_all (state->enabled_list);
    gtk_widget_show_all (state->disabled_list);
    state->syncing = FALSE;
    priority_buttons_update (state);
}

/* ── 列表行选中修复辅助 ────────────────────────────────────────── */
/* GtkListBox 对刚 insert、尚未 map 的行立即 select_row 只会遗留
 * "selected" 状态标志而不记录为列表选中（实测复现：视觉假选中、
 * 按钮查询 get_selected_row 为 NULL 无响应、unselect_row 也清不掉）。
 * 故：remove 前先 unselect 清标志；选中延迟到行 mapped 之后执行 */

typedef struct
{
    GtkListBox *list;
    GtkListBoxRow *row;
    gint tries;
} ListSelectIdle;

static gboolean
list_select_when_mapped (gpointer data)
{
    ListSelectIdle *s = data;

    if (gtk_widget_get_parent (GTK_WIDGET (s->row)) !=
            (GtkWidget *) s->list || s->tries++ > 200)
    {
        g_object_unref (s->row);
        g_slice_free (ListSelectIdle, s);
        return FALSE;
    }
    if (!gtk_widget_get_mapped (GTK_WIDGET (s->row)))
        return TRUE;
    gtk_list_box_select_row (s->list, s->row);
    g_object_unref (s->row);
    g_slice_free (ListSelectIdle, s);
    return FALSE;
}

/* 行移动/重插共用：from 中移除（先清选中）→ to 的 pos 处插入 →
 * 行 mapped 后恢复选中 */
static void
list_row_reinsert (GtkListBox *from, GtkListBoxRow *row,
                   GtkListBox *to, gint pos)
{
    ListSelectIdle *s;

    gtk_list_box_unselect_row (from, row);
    g_object_ref (row);
    gtk_container_remove (GTK_CONTAINER (from), GTK_WIDGET (row));
    gtk_list_box_insert (to, GTK_WIDGET (row), pos);
    s = g_slice_new (ListSelectIdle);
    s->list = to;
    s->row = g_object_ref (row);
    s->tries = 0;
    g_timeout_add (30, list_select_when_mapped, s);
    g_object_unref (row);
}

static void
priority_move_selected (TradSettingsState *state, gint delta,
                        GtkListBox *list)
{
    GtkListBoxRow *row = gtk_list_box_get_selected_row (list);
    gint pos;

    if (row == NULL)
        return;
    pos = gtk_list_box_row_get_index (row);
    if (pos + delta < 0)
        return;
    list_row_reinsert (list, row, list, pos + delta);
    priority_list_commit (state);
}

static void
priority_toggle_selected (TradSettingsState *state, gboolean to_disabled)
{
    GtkListBox *from = GTK_LIST_BOX (to_disabled ? state->enabled_list
                                                 : state->disabled_list);
    GtkListBox *to = GTK_LIST_BOX (to_disabled ? state->disabled_list
                                               : state->enabled_list);
    GtkListBoxRow *row = gtk_list_box_get_selected_row (from);
    const gchar *id;

    if (row == NULL)
        return;
    id = g_object_get_data (G_OBJECT (row), "cal-category-id");
    if (id == NULL)
        return;
    list_row_reinsert (from, row, to, -1);
    priority_list_commit (state);
}

/* ↑/↓ 作用于"有选中的那个列表"（停用列表顺序不落盘，重排无副作用） */
static GtkListBox *
priority_active_list (TradSettingsState *state)
{
    if (gtk_list_box_get_selected_row (GTK_LIST_BOX (state->enabled_list))
        != NULL)
        return GTK_LIST_BOX (state->enabled_list);
    return GTK_LIST_BOX (state->disabled_list);
}

/* 依选中位置刷新四按钮可点状态（规格同"日历布局"区块，2026-11-07）：
 * 无选中全灰；启用列表选中 → ← 灰、→ 可点；停用列表选中 → → 灰、
 * ← 可点；↑/↓ 按是否在列表端点 */
static void
priority_buttons_update (TradSettingsState *state)
{
    GtkListBoxRow *row = gtk_list_box_get_selected_row (
        GTK_LIST_BOX (state->enabled_list));
    gboolean in_enabled = row != NULL;
    gint pos, n;

    if (row == NULL)
        row = gtk_list_box_get_selected_row (
            GTK_LIST_BOX (state->disabled_list));

    if (row == NULL)
    {
        gtk_widget_set_sensitive (state->btn_enable, FALSE);
        gtk_widget_set_sensitive (state->btn_disable, FALSE);
        gtk_widget_set_sensitive (state->btn_up, FALSE);
        gtk_widget_set_sensitive (state->btn_down, FALSE);
        return;
    }

    pos = gtk_list_box_row_get_index (row);
    n = g_list_length (gtk_container_get_children (GTK_CONTAINER (
        in_enabled ? state->enabled_list : state->disabled_list)));

    gtk_widget_set_sensitive (state->btn_enable, !in_enabled);
    gtk_widget_set_sensitive (state->btn_disable, in_enabled);
    gtk_widget_set_sensitive (state->btn_up, pos > 0);
    gtk_widget_set_sensitive (state->btn_down, pos < n - 1);
}

/* 任一列表选中变化：清空另一列表的选中（跨列表最多一个选中）+ 刷按钮 */
static void
on_priority_selection_changed (GtkListBox *list, TradSettingsState *state)
{
    GtkListBox *other;

    if (state->syncing)
        return;
    if (gtk_list_box_get_selected_row (list) == NULL)
    {
        priority_buttons_update (state);
        return;
    }

    other = (list == GTK_LIST_BOX (state->enabled_list))
        ? GTK_LIST_BOX (state->disabled_list)
        : GTK_LIST_BOX (state->enabled_list);
    state->syncing = TRUE;
    gtk_list_box_unselect_all (other);
    state->syncing = FALSE;

    priority_buttons_update (state);
}

static void
on_priority_up (GtkButton *button, TradSettingsState *state)
{
    (void) button;
    priority_move_selected (state, -1, priority_active_list (state));
}

static void
on_priority_down (GtkButton *button, TradSettingsState *state)
{
    (void) button;
    priority_move_selected (state, +1, priority_active_list (state));
}

static void
on_priority_disable (GtkButton *button, TradSettingsState *state)
{
    (void) button;
    priority_toggle_selected (state, TRUE);
}

static void
on_priority_enable (GtkButton *button, TradSettingsState *state)
{
    (void) button;
    priority_toggle_selected (state, FALSE);
}

/* "月历面板"块第二行的行状态（阶段 6 U-1：启用开关 + 历法选择分离） */
typedef struct
{
    CalSettingsStore *store;    /* 引用（行销毁时解） */
    GtkWidget *check;           /* traditional-enabled */
    GtkWidget *combo;           /* traditional-calendar（无"无"选项） */
    gboolean   syncing;
} TradRowState;

static void
on_calendar_combo_changed (GtkComboBox *combo, TradRowState *state)
{
    gint active = gtk_combo_box_get_active (combo);
    const gchar *values[] = { "lunar-zh", "icu:chinese", "icu:buddhist" };

    if (state->store == NULL || state->syncing || active < 0 || active > 2)
        return;
    cal_settings_store_set_traditional_calendar (state->store,
                                                 values[active]);
}

/* 下拉渲染（阶段 6 U-1，design.md §3.22）：无"无"选项；ICU 项仅在
 * 可用时列出；**所选历法缺失 → 该项以缺失备注保留下拉**（仅此一项；
 * 用户改选其他历法后，缺失项在下一次打开设置界面时消失） */
static void
calendar_combo_refresh (TradRowState *state)
{
    const gchar *current;
    struct { const gchar *id; const gchar *msgid; } entries[] = {
        { "lunar-zh",     N_ ("Lunar (built-in)") },
        { "icu:chinese",  N_ ("Lunar (ICU)") },
        { "icu:buddhist", N_ ("Buddhist (ICU)") },
    };
    gboolean icu_ok = cal_trad_icu_available ();
    gint i, active = -1, visible = 0;

    state->syncing = TRUE;
    for (i = gtk_tree_model_iter_n_children (
             gtk_combo_box_get_model (GTK_COMBO_BOX (state->combo)),
             NULL) - 1;
         i >= 0; i--)
        gtk_combo_box_text_remove (GTK_COMBO_BOX_TEXT (state->combo), i);

    current = cal_settings_store_get_traditional_calendar (state->store);
    for (i = 0; i < 3; i++)
    {
        if (g_str_has_prefix (entries[i].id, "icu:") && !icu_ok)
            continue;                       /* 不可用：下拉不显示 ICU 项 */
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (state->combo),
                                        _ (entries[i].msgid));
        if (g_strcmp0 (entries[i].id, current) == 0)
            active = visible;
        visible++;
    }
    /* 所选历法缺失：附缺失备注保留下拉并选中（追加位 = 当前条目数） */
    if (active < 0 && current != NULL && *current != '\0')
    {
        gchar *text = g_strdup_printf ("%s (%s)", _ (current),
                                       _ ("Missing"));

        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (state->combo),
                                        text);
        active = visible;
        g_free (text);
    }
    gtk_combo_box_set_active (GTK_COMBO_BOX (state->combo), active);
    state->syncing = FALSE;
}

/* ── 设置界面"月历面板"块第二行（阶段 6 U-1，design.md §3.22）──── */

static void
trad_row_state_free (gpointer data)
{
    TradRowState *state = data;

    g_clear_object (&state->store);
    g_slice_free (TradRowState, state);
}

static void
on_traditional_check_toggled (GtkToggleButton *check, TradRowState *state)
{
    (void) check;
    if (state->syncing || state->store == NULL)
        return;
    cal_settings_store_set_traditional_enabled (
        state->store, gtk_toggle_button_get_active (check));
}

GtkWidget *
cal_traditional_create_calendar_row (CalSettingsStore *store)
{
    TradRowState *state = g_slice_new0 (TradRowState);
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *label;

    state->store = (store != NULL) ? g_object_ref (store) : NULL;
    cal_trad_icu_refresh ();        /* 设置界面打开 → 重探（探测点，§3.22） */

    state->check = gtk_check_button_new ();
    gtk_toggle_button_set_active (
        GTK_TOGGLE_BUTTON (state->check),
        store != NULL && cal_settings_store_get_traditional_enabled (store));
    g_signal_connect (G_OBJECT (state->check), "toggled",
                      G_CALLBACK (on_traditional_check_toggled), state);
    gtk_box_pack_start (GTK_BOX (row), state->check, FALSE, FALSE, 0);

    label = gtk_label_new (_ ("Traditional calendar:"));
    gtk_box_pack_start (GTK_BOX (row), label, FALSE, FALSE, 0);

    state->combo = gtk_combo_box_text_new ();
    gtk_widget_set_hexpand (state->combo, TRUE);
    gtk_box_pack_start (GTK_BOX (row), state->combo, TRUE, TRUE, 0);
    calendar_combo_refresh (state);
    g_signal_connect (G_OBJECT (state->combo), "changed",
                      G_CALLBACK (on_calendar_combo_changed), state);

    g_object_set_data_full (G_OBJECT (row), "cal-trad-row", state,
                            trad_row_state_free);
    return row;
}

/* 节日选择块：副行优先级双列表（阶段 6 U-1 拆分——传统历法行移入
 * "月历面板"块，本块仅剩优先级列表） */
static GtkWidget *
traditional_create_settings_block (CalSettingsStore *store)
{
    TradSettingsState *state = g_slice_new0 (TradSettingsState);
    GtkWidget *block = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);

    state->store = (store != NULL) ? g_object_ref (store) : NULL;

    /* 副行优先级：双列表 + 四按钮（上下排序 / 左右启停，用户确认） */
    {
        GtkWidget *lists = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *btns = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
        GtkWidget *scroll_enabled, *scroll_disabled;
        GtkWidget *enabled_frame, *disabled_frame;
        struct { const gchar *label; GCallback cb; } button_defs[] = {
            { "↑", G_CALLBACK (on_priority_up) },
            { "↓", G_CALLBACK (on_priority_down) },
            { "←", G_CALLBACK (on_priority_enable) },
            { "→", G_CALLBACK (on_priority_disable) },
        };
        guint k;

        state->enabled_list = gtk_list_box_new ();
        state->disabled_list = gtk_list_box_new ();

        scroll_enabled = gtk_scrolled_window_new (NULL, NULL);
        gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll_enabled),
                                        GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_widget_set_size_request (scroll_enabled, 150, 120);
        gtk_container_add (GTK_CONTAINER (scroll_enabled), state->enabled_list);

        scroll_disabled = gtk_scrolled_window_new (NULL, NULL);
        gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll_disabled),
                                        GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_widget_set_size_request (scroll_disabled, 150, 120);
        gtk_container_add (GTK_CONTAINER (scroll_disabled), state->disabled_list);

        for (k = 0; k < G_N_ELEMENTS (button_defs); k++)
        {
            GtkWidget *b = gtk_button_new_with_label (button_defs[k].label);

            g_signal_connect (G_OBJECT (b), "clicked",
                              button_defs[k].cb, state);
            gtk_box_pack_start (GTK_BOX (btns), b, FALSE, FALSE, 0);
            if (k == 0) state->btn_up = b;
            else if (k == 1) state->btn_down = b;
            else if (k == 2) state->btn_enable = b;
            else state->btn_disable = b;
        }
        g_signal_connect (G_OBJECT (state->enabled_list),
                          "selected-rows-changed",
                          G_CALLBACK (on_priority_selection_changed), state);
        g_signal_connect (G_OBJECT (state->disabled_list),
                          "selected-rows-changed",
                          G_CALLBACK (on_priority_selection_changed), state);
        priority_buttons_update (state);

        enabled_frame = gtk_frame_new (_ ("Enabled"));
        gtk_container_add (GTK_CONTAINER (enabled_frame), scroll_enabled);
        disabled_frame = gtk_frame_new (_ ("Disabled"));
        gtk_container_add (GTK_CONTAINER (disabled_frame), scroll_disabled);

        gtk_box_pack_start (GTK_BOX (lists), enabled_frame, TRUE, TRUE, 0);
        gtk_box_pack_start (GTK_BOX (lists), btns, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (lists), disabled_frame, TRUE, TRUE, 0);
        gtk_box_pack_start (GTK_BOX (block), lists, TRUE, TRUE, 0);
    }
    priority_list_refresh (state);

    g_object_set_data_full (G_OBJECT (block), "cal-trad-settings", state,
                            trad_settings_state_free);
    return block;
}

/* ── 模块表与 feature ─────────────────────────────────────────── */

/* 2026-11-07 用户调整：传统历法详情并入核心"日期详情"模块
 * （date-detail），本 feature 只贡献 festival-info（原 special-days，
 * 2026-11-08 id 与标题"节日信息"对齐） */
static const CalPopupModule traditional_modules[] =
{
    {
        "festival-info",
        N_ ("Festival Info"),
        "right", 2,
        cal_traditional_module_create_special_days,
        cal_traditional_module_update,
    },
};

static const CalPopupModule *
traditional_get_popup_modules (gsize *n)
{
    if (n != NULL)
        *n = G_N_ELEMENTS (traditional_modules);
    return traditional_modules;
}

static gchar *
traditional_get_day_text (CalSettingsStore *store, GDateTime *day)
{
    CalFestivalData *data = cal_festival_data_get_default ();
    gchar **enabled_order = enabled_order_from_store (store);
    gchar *text;

    text = cal_festival_data_resolve_day_text (data, day,
                                               (const gchar * const *) enabled_order,
                                               cal_traditional_backend_from_setting (store));
    g_strfreev (enabled_order);
    return text;
}

static const CalFeature traditional_feature =
{
    "traditional",
    N_ ("Traditional Calendar"),
    traditional_get_popup_modules,
    traditional_get_day_text,
    traditional_create_settings_block,
    cal_traditional_create_calendar_row,
};

const CalFeature *
cal_feature_traditional (void)
{
    return &traditional_feature;
}

gboolean
cal_traditional_settings_get_lists (GtkWidget   *settings_block,
                                    GtkWidget  **enabled_list,
                                    GtkWidget  **disabled_list)
{
    TradSettingsState *state;

    if (settings_block == NULL)
        return FALSE;
    state = g_object_get_data (G_OBJECT (settings_block), "cal-trad-settings");
    if (state == NULL)
        return FALSE;
    if (enabled_list != NULL)
        *enabled_list = state->enabled_list;
    if (disabled_list != NULL)
        *disabled_list = state->disabled_list;
    return TRUE;
}
