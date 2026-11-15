/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/traditional.c - 传统历法 feature 实现（design.md §3.6/§3.10）
 *
 * - （2026-11-07 调整）传统历法详情并入核心 date-detail 模块；原
 *   选择后端格式化）+ 命中节日时追加"· 节日名"；未启用传统历法显示"—"。
 * - festival-info（"节日信息"）：已撤销（批次 E 并入核心 date-detail
 *   模块的节日命中行，popup-modules.c fill_festival_lines）
 *   显示"—"；custom 条目标注"自定义"。
 * - 网格副行文本：festival-data 源链解析（custom → 启用类别按优先级 →
 *   所选后端日名兜底）。
 * - 设置区块：传统历法合并下拉（ICU 项按探测可用性显示）+ 节日选择列表
 *   双列表（上/下排序、左/右启停，design.md §3.8/§3.12）。
 * - 数据热重载：GFileMonitor → "reloaded" 信号 → 各模块即时刷新。
 */

#include "traditional.h"
#include "festival-data.h"
#include "chinese-lunar.h"
#include <glib/gi18n.h>

/* ── 后端解析与可用性策略 ──────────────────────────────────────── */

/* 未知历法 id 警告去重（解析发生在每次渲染，不去重会随渲染刷屏——
 * 2026-11-14 实测 W4 后存量未知 id 刷 342 条；每进程每 id 恰一次） */
static gchar *warned_unknown_id = NULL;

static const CalTradBackend *
backend_by_id (const gchar *id)
{
    if (id == NULL || *id == '\0' || g_strcmp0 (id, "none") == 0)
        return NULL;
    if (g_strcmp0 (id, "chinese-lunar") == 0)
        return (CalTradBackend *) cal_trad_backend_chinese_lunar ();
    /* 批次 W5（2026-11-14 用户定夺）：未知 id 不回退内置——等同未启用
     * （农历行整行隐藏，与 from_setting 注释的阶段 6 U-1 语义对齐）；
     * 配置残留问题由一次性警告暴露，重选历法即归一 */
    if (g_strcmp0 (warned_unknown_id, id) != 0)
    {
        g_warning ("traditional-calendar 未知历法 id \"%s\"，忽略不显示", id);
        g_free (warned_unknown_id);
        warned_unknown_id = g_strdup (id);
    }
    return NULL;
}

const CalTradBackend *
cal_traditional_backend_from_setting (CalSettingsStore *store)
{
    g_return_val_if_fail (store == NULL || CAL_IS_SETTINGS_STORE (store), NULL);

    if (store == NULL)
        return NULL;
    /* 阶段 6 U-1：启用开关与历法选择分离——未启用或历法 id 未知
     * 均返回 NULL（详情行隐藏、无农历兜底） */
    if (!cal_settings_store_get_traditional_enabled (store))
        return NULL;
    return backend_by_id (cal_settings_store_get_traditional_calendar (store));
}

/* ── 节日选择列表：启用顺序解析 ──────────────────────────────────── */

/* 启用顺序解析（阶段 9 批次 C 语义升级）：store 为 NULL = 离屏测试/
 * 无过滤路径，返回 NULL（get_hits 视为全部放行）；真实 store **永不**
 * 返回 NULL——空串 = 显式空启用集（全部停用，禁用全选语义保留），
 * 未列出的类别 = 停用（新发现的用户目录来源类别默认停用即由此表达） */
static gchar **
enabled_order_from_store (CalSettingsStore *store)
{
    const gchar *setting;

    if (store == NULL)
        return NULL;
    setting = cal_settings_store_get_festival_categories (store);
    return g_strsplit (setting == NULL ? "" : setting, ",", -1);
}

/* ── 文本构建 ─────────────────────────────────────────────────── */

/* 农历类（chinese-lunar）详情组合（阶段 6 U-4 + 阶段 7 批次 E
 * 格式改版，design.md §3.22）：
 * `{历法显示名}·{干支年}（{生肖}）年，{月名}（大/小）建{月建}，{日名}（{日干支}）`
 * （前缀 = 历法显示名，语言相关：gettext 键 "chinese-lunar"，zh=中国农历、
 * en=Chinese Lunar；历法内容按中文显示，语言无关）
 * ——干支日 = (JDN+49) mod 60（1949-10-01 甲子日等 4 锚点校准）；
 * 月建 = 地支建月（月支按农历月序、闰月沿用所闰月；无月干月柱）；
 * 月大小 = CalTradDate.month_days；年段 = 农历年干支（正月初一界，
 * 与生肖一致）。 */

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
    gchar zodiac[16], gy[16], gm[8];
    gint didx;

    cal_lunar_zodiac (ld->year, zodiac, sizeof zodiac);
    cal_lunar_ganzhi_year (ld->year, gy, sizeof gy);

    /* 地支建月（批次 D/E，2026-11-14 用户定稿）：月支按农历月序固定
     * 对应（正月建寅……十一月建子、十二月建丑），闰月沿用所闰月；
     * 显示只有月建（建X）无月干月柱——五虎遁计算随之废止。月支与
     * 干支纪年/纪日同为贯穿各代、不因改朝换代而中断的连续传统 */
    g_snprintf (gm, sizeof gm, "%s", GZ_BRANCHES[(ld->month + 1) % 12]);

    /* JDN = unix 天数 + 2440588（1970-01-01 的整数 JDN），(JDN+49)%60
     * 为日干支序（甲子=0；1949-10-01 甲子日与 lunar_python 多锚点校准） */
    didx = ((gint) (g_date_time_to_unix (day) / 86400) + 2440588 + 49) % 60;

    /* 新格式（批次 H/I 调整，2026-11-14 用户定稿）：
     * {历法显示名}·{干支年}（{生肖}）年，{月名}（大/小）建{月建}，{日名}（{日干支}）
     * 例（zh）：中国农历·丙午（马）年，十月（大）建亥，初六（壬辰）。
     * 前缀 = 历法显示名（语言相关，gettext 键 = 历法键 "chinese-lunar"，
     * 与设置下拉一致）；历法内容按中文显示（语言无关）。月大小与建月
     * 之间无逗号。月大小来自 CalTradDate.month_days；农历月数序以冬至
     * 所在月为冬月（十一月）确定 */
    return g_strdup_printf ("%s·%s（%s）年，%s（%s）建%s，%s（%s%s）", _ ("chinese-lunar"),
                            gy, zodiac,
                            cal_lunar_month_name (ld->month,
                                                  ld->leap_month),
                            ld->month_days == 30 ? "大" : "小",
                            gm,
                            cal_lunar_day_name (ld->day),
                            GZ_STEMS[didx % 10], GZ_BRANCHES[didx % 12]);
}

/* 农历类后端判定（详情新格式适用面：内置农历） */
static gboolean
backend_is_lunar_type (const CalTradBackend *backend)
{
    return backend != NULL
        && g_strcmp0 (backend->id, "chinese-lunar") == 0;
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
     * festival-info 模块与 tooltip 单独成行。批次 I（2026-11-14 用户
     * 定稿）：未启用或超出支持范围 → 返回 NULL（date-detail 隐藏农历
     * 行，不显示"—"/"超出支持范围"/空行） */
    if (backend == NULL)
        return NULL;                        /* 未启用传统历法 */
    else if (backend->convert (backend, selected, &ld))
    {
        if (backend_is_lunar_type (backend))
            detail = compose_lunar_detail (&ld, selected);
        else
            detail = backend->format_detail (backend, &ld);
    }
    else
        return NULL;                        /* 超出支持范围（表外日期） */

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

        /* custom 钉顶行不落盘（恒参与恒最前由 get_hits 直通契约保证） */
        if (id != NULL &&
            g_object_get_data (G_OBJECT (iter->data),
                               "cal-category-pinned") == NULL)
        {
            if (out->len > 0)
                g_string_append_c (out, ',');
            g_string_append (out, id);
        }
    }
    g_list_free (children);
    if (state->store != NULL)
        cal_settings_store_set_festival_categories (state->store, out->str);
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

    /* 阶段 9 批次 C：custom 类别恒启用恒最前（不受列表启停约束，
     * 与 get_hits 的 custom 直通契约一致）——钉在启用帧顶部渲染、
     * 不可选中、不参与 commit 与移动；其余类别 = 未列出即停用 */
    for (i = 0; i < cats->len; i++)
    {
        CalFestivalCategory *cat = g_ptr_array_index (cats, i);
        GtkWidget *row;

        if (g_strcmp0 (cat->type_id, "custom") != 0)
            continue;
        row = category_row_new (cat->type_id, cat->display_name);
        gtk_list_box_row_set_selectable (GTK_LIST_BOX_ROW (row), FALSE);
        g_object_set_data (G_OBJECT (row), "cal-category-pinned",
                           GINT_TO_POINTER (TRUE));
        gtk_list_box_insert (GTK_LIST_BOX (state->enabled_list), row, -1);
        break;
    }

    if (order == NULL)
    {
        /* 无 store（离屏测试/展示路径）= 全部启用、按类别发现序 */
        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);

            if (g_strcmp0 (cat->type_id, "custom") == 0)
                continue;           /* custom 已钉顶 */
            gtk_list_box_insert (GTK_LIST_BOX (state->enabled_list),
                                 category_row_new (cat->type_id,
                                                   cat->display_name), -1);
        }
    }
    else
    {
        /* 非空设置：启用行按存储顺序渲染（批次 N 修复——此前按发现序
         * 插入、忽略存储序，重开设置总是回到字母序，同阶段 4 批次 G
         * 布局列表问题）；未列出的类别 = 停用（发现序追加）。
         * 旧串中的 "custom" 条目跳过（custom 已钉顶、不落盘） */
        for (j = 0; order[j] != NULL; j++)
        {
            if (g_strcmp0 (order[j], "custom") == 0)
                continue;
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
        }
        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);
            gboolean listed = FALSE;

            if (g_strcmp0 (cat->type_id, "custom") == 0)
                continue;           /* custom 钉顶，不进停用列表 */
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
    GtkListBoxRow *first;
    gint pos, min_pos = 0;

    if (row == NULL)
        return;
    /* 启用列表顶部若钉有 custom 行（恒最前），其余行不得越过它 */
    first = gtk_list_box_get_row_at_index (list, 0);
    if (first != NULL && g_object_get_data (G_OBJECT (first),
                                            "cal-category-pinned") != NULL)
        min_pos = 1;
    pos = gtk_list_box_row_get_index (row);
    if (pos + delta < min_pos)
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
    const gchar *values[] = { "chinese-lunar" };

    if (state->store == NULL || state->syncing || active < 0 || active > 0)
        return;
    cal_settings_store_set_traditional_calendar (state->store,
                                                 values[active]);
}

/* 下拉渲染（阶段 6 U-1，design.md §3.22；批次 G 简化）：无"无"选项；
 * 历法仅"内置农历"一项（ICU 后端已移除，多历法扩展位保留）；旧配置
 * 残留的历法 id（如 icu:*、W4 前的 lunar-zh）被 backend_by_id 拒绝——
 * 不显示历法（批次 W5 用户定夺，不回退） */
static void
calendar_combo_refresh (TradRowState *state)
{
    struct { const gchar *id; const gchar *msgid; } entries[] = {
        { "chinese-lunar", N_ ("chinese-lunar") },   /* msgid = 历法键，各语言给显示名 */
    };
    gint i, active = -1;

    state->syncing = TRUE;
    for (i = gtk_tree_model_iter_n_children (
             gtk_combo_box_get_model (GTK_COMBO_BOX (state->combo)),
             NULL) - 1;
         i >= 0; i--)
        gtk_combo_box_text_remove (GTK_COMBO_BOX_TEXT (state->combo), i);

    for (i = 0; i < (gint) G_N_ELEMENTS (entries); i++)
    {
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (state->combo),
                                        _ (entries[i].msgid));
        if (g_strcmp0 (entries[i].id,
                       cal_settings_store_get_traditional_calendar (
                           state->store)) == 0)
            active = i;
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

/* 节日选择块：节日选择双列表（阶段 6 U-1 拆分——传统历法行移入
 * "月历面板"块，本块仅剩优先级列表） */
static GtkWidget *
traditional_create_settings_block (CalSettingsStore *store)
{
    TradSettingsState *state = g_slice_new0 (TradSettingsState);
    GtkWidget *block = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);

    state->store = (store != NULL) ? g_object_ref (store) : NULL;

    /* 节日选择列表：双列表 + 四按钮（上下排序 / 左右启停，用户确认） */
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

/* 批次 E（2026-11-14）：festival-info 模块撤销——节日信息并入核心
 * "日期详情"模块（date-detail，popup-modules.c fill_festival_lines），
 * 本 feature 不再贡献弹窗模块（框架保留多历法/多模块扩展位） */
static const CalPopupModule *
traditional_get_popup_modules (gsize *n)
{
    if (n != NULL)
        *n = 0;
    return NULL;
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
