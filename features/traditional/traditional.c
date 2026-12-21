/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/traditional.c - 传统历法 feature 实现（design.md §3.6/§3.10）
 *
 * - （2026-11-07 调整）传统历法详情并入核心 date-detail 模块；原
 *   选择后端格式化）+ 命中节日时追加"・节日名"；未启用传统历法显示"—"。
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
    if (g_strcmp0 (id, "shouxing-lunar") == 0)
        return (CalTradBackend *) cal_trad_backend_shouxing_lunar ();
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
    if (store == NULL)
        return NULL;
    /* 统一编码解析（标志==1 行过滤）由 store 提供；语义不变：真实
     * store 永不返回 NULL——空串 = 显式空启用集（全部停用，禁用全选
     * 语义保留），未列出的类别 = 停用 */
    return cal_settings_store_get_festival_enabled_order (store);
}

/* ── 文本构建 ─────────────────────────────────────────────────── */

/* 农历类（chinese-lunar / shouxing-lunar）详情组合（阶段 6 U-4 +
 * 阶段 7 批次 E，design.md §3.22）：2026-12-21 起改为按"历法格式"
 * （设置界面-日期详情-历法格式，/calendar-format）展开，默认
 * `%C・%Y(%y)年 %M月(%m) %d(%D)` =
 * `{历法显示名}・{干支年}({生肖})年 {月名}({大/小}) {日名}({日干支})`
 * ——前缀 %C = 历法显示名，语言相关：gettext msgid "Chinese Lunar"——
 * msgid 即英文显示名，C locale 兜底（en 走 C.UTF-8，gettext 不生效）
 * 直接显示英文，zh=中国农历；历法内容按中文显示，语言无关。
 * 标签：%C 历法名 / %Y 干支年 / %y 生肖 / %M 月名（不含"月"，含闰前缀
 * 如 闰六）/ %m 月大小（大/小）/ %d 日名（十三）/ %D 日干支；"%%" =
 * 字面百分号。该格式仅农历类历法适用（非农历历法走各自 format_detail）。
 * ——干支日 = (JDN+49) mod 60（1949-10-01 甲子日等 4 锚点校准）；
 * 月大小 = CalTradDate.month_days；年段 = 农历年干支（正月初一界，
 * 与生肖一致）。
 * 建{月建}段移除（2026-11-30 用户定夺，批次 F2——月建显示整体退役，
 * 地支建月代码删除，考据存档 design.md §3.22）。 */

static const gchar *const GZ_STEMS[] =
{
    "甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸",
};

static const gchar *const GZ_BRANCHES[] =
{
    "子", "丑", "寅", "卯", "辰", "巳", "午", "未", "申", "酉", "戌", "亥",
};

static gchar *
compose_lunar_detail (const gchar *display_msgid, const gchar *format,
                      const CalTradDate *ld, GDateTime *day)
{
    GString *out = g_string_new (NULL);
    gchar zodiac[16], gy[16], gday[16];
    gint didx;
    const gchar *p = format;

    cal_lunar_zodiac (ld->year, zodiac, sizeof zodiac);
    cal_lunar_ganzhi_year (ld->year, gy, sizeof gy);

    /* JDN = unix 天数 + 2440588（1970-01-01 的整数 JDN），(JDN+49)%60
     * 为日干支序（甲子=0；1949-10-01 甲子日与 lunar_python 多锚点校准） */
    didx = ((gint) (g_date_time_to_unix (day) / 86400) + 2440588 + 49) % 60;
    g_snprintf (gday, sizeof gday, "%s%s",
                GZ_STEMS[didx % 10], GZ_BRANCHES[didx % 12]);

    for (; *p != '\0'; p++)
    {
        if (*p != '%')
        {
            g_string_append_c (out, *p);
            continue;
        }
        if (p[1] == '\0')
        {
            g_string_append_c (out, '%');   /* 尾部孤立 %：字面量 */
            break;
        }
        if (p[1] == '%')
        {
            g_string_append_c (out, '%');   /* "%%" = 字面百分号 */
            p++;
            continue;
        }
        switch (p[1])
        {
        case 'C':
            g_string_append (out, _ (display_msgid));
            break;
        case 'Y':
            g_string_append (out, gy);
            break;
        case 'y':
            g_string_append (out, zodiac);
            break;
        case 'M':
            g_string_append (out, cal_lunar_month_short_name (ld->month,
                                                              ld->leap_month));
            break;
        case 'm':
            g_string_append (out, ld->month_days == 30 ? "大" : "小");
            break;
        case 'd':
            g_string_append (out, cal_lunar_day_name (ld->day));
            break;
        case 'D':
            g_string_append (out, gday);
            break;
        default:
            /* 未知标签防御性原样保留（设置界面校验报错 + 生效 getter
             * 回退默认格式，正常路径不会到达） */
            g_string_append_c (out, '%');
            g_string_append_c (out, p[1]);
            break;
        }
        p++;                                /* 消费标签字符 */
    }
    return g_string_free (out, FALSE);
}

/* 农历类后端判定（详情组合适用面：中国农历/寿星农历——批次 F3 双
 * 实例经 lunar_kind 字段标注，非农历历法走各自 format_detail） */
static gboolean
backend_is_lunar_type (const CalTradBackend *backend)
{
    return backend != NULL && backend->lunar_kind;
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
        {
            const gchar *fmt = (store != NULL)
                ? cal_settings_store_get_effective_calendar_format (store)
                : cal_settings_store_get_default_calendar_format ();

            detail = compose_lunar_detail (backend->display_msgid, fmt, &ld,
                                           selected);
        }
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

/* ── 设置区块 UI（design.md §3.8/§3.12；阶段 10 单树勾选化） ────── */

typedef struct
{
    CalSettingsStore *store;
    GtkWidget *treeview;        /* 单列表（启用|类别；custom 不入列表） */
    GtkListStore *model;        /* 列：0 启用 / 1 类别名 / 2 类别 id（不渲染） */
    GtkWidget *btn_up;
    GtkWidget *btn_down;
} TradSettingsState;

static void
trad_settings_state_free (gpointer data)
{
    TradSettingsState *state = data;

    g_clear_object (&state->store);
    g_slice_free (TradSettingsState, state);
}

/* 读一行启用标志 */
static gboolean
priority_row_enabled (TradSettingsState *state, GtkTreeIter *iter)
{
    gboolean enabled = TRUE;

    gtk_tree_model_get (GTK_TREE_MODEL (state->model), iter, 0, &enabled, -1);
    return enabled;
}

/* 把当前列表写回 store（统一编码：元素 "类别id|1/0"、\n 分隔；列表恒
 * 为规范段序（启用组在前），行序直写即可。custom 恒不入串——恒参与
 * 恒最前由 get_hits 直通契约保证，不经列表表达） */
static void
priority_list_commit (TradSettingsState *state)
{
    GtkTreeIter iter;
    gboolean valid;
    GString *out = g_string_new (NULL);

    valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (state->model),
                                           &iter);
    while (valid)
    {
        gchar *id;
        gboolean enabled;

        gtk_tree_model_get (GTK_TREE_MODEL (state->model), &iter,
                            0, &enabled, 2, &id, -1);
        if (out->len > 0)
            g_string_append_c (out, '\n');
        g_string_append_printf (out, "%s|%d", id, enabled ? 1 : 0);
        g_free (id);
        valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (state->model),
                                          &iter);
    }
    if (state->store != NULL)
        cal_settings_store_set_festival_categories (state->store, out->str);
    g_string_free (out, TRUE);
}

/* 存储串 → 启用序/停用序 id 数组（严格末段标志；非法/空 id/旧数据残留
 * 的 "custom" 条目跳过）。数组挂 g_free，调用方 g_ptr_array_unref */
static void
priority_parse_categories (const gchar *setting,
                           GPtrArray *enabled, GPtrArray *disabled)
{
    gchar **elems;
    gsize i;

    if (setting == NULL || *setting == '\0')
        return;
    elems = g_strsplit (setting, "\n", -1);
    for (i = 0; elems[i] != NULL; i++)
    {
        const gchar *elem = elems[i];
        const gchar *sep = strrchr (elem, '|');
        gchar *id;
        gboolean on;

        if (sep == NULL
            || (g_strcmp0 (sep + 1, "0") != 0
                && g_strcmp0 (sep + 1, "1") != 0))
        {
            g_warning ("节日类别条目缺标志段或标志非法，已忽略: \"%s\"", elem);
            continue;
        }
        id = g_strndup (elem, sep - elem);
        if (*id == '\0' || g_strcmp0 (id, "custom") == 0)
        {
            g_free (id);
            continue;
        }
        on = sep[1] == '1';
        g_ptr_array_add (on ? enabled : disabled, id);
    }
    g_strfreev (elems);
}

static CalFestivalCategory *
priority_find_category (GPtrArray *cats, const gchar *id)
{
    guint i;

    for (i = 0; i < cats->len; i++)
    {
        CalFestivalCategory *cat = g_ptr_array_index (cats, i);

        if (g_strcmp0 (cat->type_id, id) == 0)
            return cat;
    }
    return NULL;
}

static gboolean
priority_id_listed (GPtrArray *ids, const gchar *id)
{
    guint i;

    for (i = 0; i < ids->len; i++)
    {
        if (g_strcmp0 (g_ptr_array_index (ids, i), id) == 0)
            return TRUE;
    }
    return FALSE;
}

/* 行 = 启用勾选 + 类别显示名（id 存隐藏列 2） */
static void
priority_append_row (TradSettingsState *state,
                     CalFestivalCategory *cat, gboolean enabled)
{
    GtkTreeIter iter;
    const gchar *const *langs = g_get_language_names ();
    gboolean zh_locale = FALSE;

    for (; langs != NULL && *langs != NULL; langs++)
    {
        if (g_str_has_prefix (*langs, "zh"))
        {
            zh_locale = TRUE;
            break;
        }
        if (g_strcmp0 (*langs, "C") == 0)
            break;
    }

    gchar *label = cat->desc != NULL
        ? (zh_locale ? g_strdup_printf ("%s（%s）", cat->display_name,
                                        cat->desc)
                     : g_strdup_printf ("%s (%s)", cat->display_name,
                                        cat->desc))
        : g_strdup (cat->display_name);

    gtk_list_store_append (state->model, &iter);
    gtk_list_store_set (state->model, &iter,
                        0, enabled, 1, label, 2, cat->type_id,
                        -1);
    g_free (label);
}

static void priority_buttons_update (TradSettingsState *state);

/* store → 列表模型（仅区块构建时填充；批次 N 存储序语义保留）。
 * 渲染顺序 = 启用序 → 停用序 → 未列出类别（发现序，未勾选）——即统一
 * 编码的规范段序；无 store（离屏测试/展示路径）= 全部启用、按类别
 * 发现序。custom 不渲染（恒启用恒最前，由 get_hits 直通契约保证） */
static void
priority_list_refresh (TradSettingsState *state)
{
    CalFestivalData *data = cal_festival_data_get_default ();
    GPtrArray *cats = cal_festival_data_get_categories (data);
    GPtrArray *enabled = g_ptr_array_new_with_free_func (g_free);
    GPtrArray *disabled = g_ptr_array_new_with_free_func (g_free);
    const gchar *setting = NULL;
    guint i;
    gint j;

    gtk_list_store_clear (state->model);

    if (state->store != NULL)
    {
        setting = cal_settings_store_get_festival_categories (state->store);
        priority_parse_categories (setting, enabled, disabled);

        for (j = 0; j < (gint) enabled->len; j++)
        {
            CalFestivalCategory *cat = priority_find_category (
                cats, g_ptr_array_index (enabled, j));

            if (cat != NULL)
                priority_append_row (state, cat, TRUE);
        }
        for (j = 0; j < (gint) disabled->len; j++)
        {
            CalFestivalCategory *cat = priority_find_category (
                cats, g_ptr_array_index (disabled, j));

            if (cat != NULL)
                priority_append_row (state, cat, FALSE);
        }
        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);

            if (!priority_id_listed (enabled, cat->type_id)
                && !priority_id_listed (disabled, cat->type_id))
                priority_append_row (state, cat, FALSE);
        }
    }
    else
    {
        /* 无 store（离屏测试/展示路径）= 全部启用、按类别发现序 */
        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);

            priority_append_row (state, cat, TRUE);
        }
    }
    g_ptr_array_unref (enabled);
    g_ptr_array_unref (disabled);
    g_ptr_array_unref (cats);
    priority_buttons_update (state);
}

/* ── 组移动与勾选（阶段 10；TreeView 选中随行引用跟随，无需 ListBox
 * 时代的"映射前选中"修复 hack） ───────────────────────────────── */

/* 移到所属新组末尾：启用 = 首个停用行之前；停用 = 列表末尾 */
static void
priority_move_to_group_end (TradSettingsState *state,
                            GtkTreeIter *iter, gboolean enabled)
{
    GtkTreeIter scan, target;
    gboolean valid, have_target = FALSE;

    if (!enabled)
    {
        gtk_list_store_move_before (state->model, iter, NULL);
        return;
    }
    valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (state->model),
                                           &scan);
    while (valid)
    {
        if (!priority_row_enabled (state, &scan))
        {
            target = scan;
            have_target = TRUE;
            break;
        }
        valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (state->model),
                                          &scan);
    }
    gtk_list_store_move_before (state->model, iter,
                                have_target ? &target : NULL);
}

/* 依选中位置刷新 ↑/↓ 可点状态（组内边界：相邻行启用标志不同 = 边界）；
 * 无选中全灰 */
static void
priority_buttons_update (TradSettingsState *state)
{
    GtkTreeIter iter;
    GtkTreeModel *model;
    gboolean have, my_flag, first_in_group = TRUE, last_in_group = TRUE;

    have = gtk_tree_selection_get_selected (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        &model, &iter);
    if (have)
    {
        GtkTreePath *path = gtk_tree_model_get_path (model, &iter);
        GtkTreePath *probe;
        GtkTreeIter other;

        my_flag = priority_row_enabled (state, &iter);

        probe = gtk_tree_path_copy (path);
        if (gtk_tree_path_prev (probe)
            && gtk_tree_model_get_iter (model, &other, probe))
        {
            first_in_group = priority_row_enabled (state, &other) != my_flag;
        }
        gtk_tree_path_free (probe);

        probe = gtk_tree_path_copy (path);
        gtk_tree_path_next (probe);
        if (gtk_tree_model_get_iter (model, &other, probe))
        {
            last_in_group = priority_row_enabled (state, &other) != my_flag;
        }
        gtk_tree_path_free (probe);
        gtk_tree_path_free (path);
    }
    gtk_widget_set_sensitive (state->btn_up, have && !first_in_group);
    gtk_widget_set_sensitive (state->btn_down, have && !last_in_group);
}

/* 选中变化 → 刷按钮态 */
static void
on_priority_selection_changed (GtkTreeSelection *sel, TradSettingsState *state)
{
    (void) sel;
    priority_buttons_update (state);
}

/* 勾选切换：翻标志 → 移到所属新组末尾 → 提交（get_hits 启用序经 store
 * notify 即时生效） */
static void
on_category_toggled (GtkCellRendererToggle *cell, gchar *path_str,
                     TradSettingsState *state)
{
    GtkTreeIter iter, moved;
    GtkTreePath *path;
    gboolean enabled;

    (void) cell;
    path = gtk_tree_path_new_from_string (path_str);
    if (!gtk_tree_model_get_iter (GTK_TREE_MODEL (state->model), &iter, path))
    {
        gtk_tree_path_free (path);
        return;
    }
    gtk_tree_path_free (path);

    enabled = priority_row_enabled (state, &iter);
    gtk_list_store_set (state->model, &iter, 0, !enabled, -1);
    moved = iter;
    priority_move_to_group_end (state, &moved, !enabled);
    priority_buttons_update (state);
    priority_list_commit (state);
}

/* ↑/↓ 组内移动（跨组边界拒绝——按钮已按边界置灰，双保险） */
static void
priority_move_selected (TradSettingsState *state, gint delta)
{
    GtkTreeIter iter, other;
    GtkTreeModel *model;
    GtkTreePath *path;

    if (!gtk_tree_selection_get_selected (
            gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
            &model, &iter))
        return;
    path = gtk_tree_model_get_path (model, &iter);
    if (delta < 0)
        gtk_tree_path_prev (path);
    else
        gtk_tree_path_next (path);
    if (!gtk_tree_model_get_iter (model, &other, path))
    {
        gtk_tree_path_free (path);
        return;                     /* 已在端点（按钮本应置灰，双保险） */
    }
    gtk_tree_path_free (path);
    if (priority_row_enabled (state, &iter)
        != priority_row_enabled (state, &other))
        return;
    gtk_list_store_swap (state->model, &iter, &other);
    /* 交换后 iter 仍指向被移动行——恢复选中并刷新按钮态（批次 G/K 同源） */
    gtk_tree_selection_select_iter (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        &iter);
    priority_buttons_update (state);
    priority_list_commit (state);
}

static void
on_priority_up (GtkButton *button, TradSettingsState *state)
{
    (void) button;
    priority_move_selected (state, -1);
}

static void
on_priority_down (GtkButton *button, TradSettingsState *state)
{
    (void) button;
    priority_move_selected (state, +1);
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
    const gchar *values[] = { "chinese-lunar", "shouxing-lunar" };

    if (state->store == NULL || state->syncing || active < 0
        || active >= (gint) G_N_ELEMENTS (values))
        return;
    cal_settings_store_set_traditional_calendar (state->store,
                                                 values[active]);
}

/* 下拉渲染（阶段 6 U-1，design.md §3.22；批次 F3 扩容）：无"无"选项；
 * 历法两项 = 中国农历（chinese-lunar，CAS 官方数据，出厂默认）+
 * 寿星农历（shouxing-lunar，tyme4py 内核，763–2056 更宽窗口）；
 * 旧配置残留的历法 id（如 icu:*、W4 前的 lunar-zh）被 backend_by_id
 * 拒绝——不显示历法（批次 W5 用户定夺，不回退） */
static void
calendar_combo_refresh (TradRowState *state)
{
    struct { const gchar *id; const gchar *msgid; const gchar *desc; } entries[] = {
        /* msgid = 英文显示名（i18n.h 约定 msgid 即英文——en 的 C.UTF-8
         * 兜底下 gettext 不生效，msgid 直接显示；历法键只作 id/存储值），
         * 各语言给母语显示名；与详情前缀同串。desc = 描述（年度范围），
         * 下拉按"名称（描述）"样式显示（批次 F3 用户定夺） */
        { "chinese-lunar", N_ ("Chinese Lunar"), "1821-2027" },
        { "shouxing-lunar", N_ ("Shouxing Lunar"), "763-2056" },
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
        gchar *label = g_strdup_printf ("%s（%s）", _ (entries[i].msgid),
                                        entries[i].desc);

        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (state->combo),
                                        label);
        g_free (label);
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

void
cal_traditional_create_calendar_row (CalSettingsStore *store, GtkGrid *grid,
                                     gint row)
{
    TradRowState *state = g_slice_new0 (TradRowState);
    GtkWidget *label;

    state->store = (store != NULL) ? g_object_ref (store) : NULL;
    state->check = gtk_check_button_new ();
    gtk_toggle_button_set_active (
        GTK_TOGGLE_BUTTON (state->check),
        store != NULL && cal_settings_store_get_traditional_enabled (store));
    g_signal_connect (G_OBJECT (state->check), "toggled",
                      G_CALLBACK (on_traditional_check_toggled), state);
    gtk_grid_attach (grid, state->check, 0, row, 1, 1);

    label = gtk_label_new (_ ("Traditional calendar:"));
    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_grid_attach (grid, label, 1, row, 1, 1);

    state->combo = gtk_combo_box_text_new ();
    gtk_widget_set_hexpand (state->combo, TRUE);
    gtk_grid_attach (grid, state->combo, 2, row, 2, 1);
    calendar_combo_refresh (state);
    g_signal_connect (G_OBJECT (state->combo), "changed",
                      G_CALLBACK (on_calendar_combo_changed), state);

    /* 状态挂勾选框数据键（勾选框随对话框销毁即释放） */
    g_object_set_data_full (G_OBJECT (state->check), "cal-trad-row", state,
                            trad_row_state_free);
}

/* 节日选择块（阶段 10 单树勾选化）：启用|类别 双列 TreeView + ↑/↓
 * （组内移动）；勾选切换 = 启停 + 行移到所属新组末尾；custom 不入列表
 * （阶段 6 U-1 拆分——传统历法行移入"月历面板"块，本块仅剩选择列表） */
static GtkWidget *
traditional_create_settings_block (CalSettingsStore *store)
{
    TradSettingsState *state = g_slice_new0 (TradSettingsState);
    GtkWidget *block = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *listrow = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *btns = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
    GtkTreeViewColumn *col;
    GtkCellRenderer *cell;
    struct { const gchar *label; GCallback cb; } button_defs[] = {
        { "↑", G_CALLBACK (on_priority_up) },
        { "↓", G_CALLBACK (on_priority_down) },
    };
    guint k;

    state->store = (store != NULL) ? g_object_ref (store) : NULL;
    state->model = gtk_list_store_new (3, G_TYPE_BOOLEAN, G_TYPE_STRING,
                                       G_TYPE_STRING);
    state->treeview = gtk_tree_view_new_with_model (
        GTK_TREE_MODEL (state->model));

    /* 启用勾选列（阶段 10）：勾选切换 = 启停 + 移到所属新组末尾 */
    cell = gtk_cell_renderer_toggle_new ();
    g_signal_connect (G_OBJECT (cell), "toggled",
                      G_CALLBACK (on_category_toggled), state);
    col = gtk_tree_view_column_new_with_attributes (_ ("Enabled"), cell,
                                                    "active", 0, NULL);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);

    cell = gtk_cell_renderer_text_new ();
    col = gtk_tree_view_column_new_with_attributes (_ ("Category"), cell,
                                                    "text", 1, NULL);
    gtk_tree_view_column_set_expand (col, TRUE);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);

    /* 列表直装（验收调整批次 F10）：无内层滚动容器——TreeView 自然高 =
     * 全部行，内容全展示；溢出由对话框外层整体滚动条承担 */
    gtk_box_pack_start (GTK_BOX (listrow), state->treeview, TRUE, TRUE, 0);

    for (k = 0; k < G_N_ELEMENTS (button_defs); k++)
    {
        GtkWidget *b = gtk_button_new_with_label (button_defs[k].label);

        g_signal_connect (G_OBJECT (b), "clicked",
                          button_defs[k].cb, state);
        gtk_box_pack_start (GTK_BOX (btns), b, FALSE, FALSE, 0);
        if (k == 0) state->btn_up = b;
        else state->btn_down = b;
    }
    gtk_box_pack_start (GTK_BOX (listrow), btns, FALSE, FALSE, 0);
    /* TreeView 最小高 = 对应右侧按钮堆叠高（验收调整批次 F10：各按钮
     * 自然高之和 + 间距；按钮未 show 时 GtkBox 量高跳过子件——批次 H
     * 教训，故逐按钮量算。自然高仍 = 全部行，随条目数量/内容自适应） */
    {
        GList *cb;
        gint sum = 0;
        guint n = 0;

        for (cb = gtk_container_get_children (GTK_CONTAINER (btns));
             cb != NULL; cb = cb->next)
        {
            gint b1;

            gtk_widget_get_preferred_height (GTK_WIDGET (cb->data), NULL, &b1);
            sum += b1;
            n++;
        }
        g_list_free (cb);
        if (n > 0)
            gtk_widget_set_size_request (state->treeview, -1,
                                         sum + 4 * (gint) (n - 1));
    }
    gtk_box_pack_start (GTK_BOX (block), listrow, FALSE, FALSE, 0);

    g_signal_connect (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        "changed", G_CALLBACK (on_priority_selection_changed), state);
    /* 不监听 store：本区块是该值唯一写入者（批次 L，同世界时钟列表；
     * 外部编辑兜底 = 重开对话框/重载面板） */

    priority_list_refresh (state);
    priority_buttons_update (state);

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
cal_traditional_settings_get_list (GtkWidget   *settings_block,
                                   GtkWidget  **treeview)
{
    TradSettingsState *state;

    if (settings_block == NULL)
        return FALSE;
    state = g_object_get_data (G_OBJECT (settings_block), "cal-trad-settings");
    if (state == NULL)
        return FALSE;
    if (treeview != NULL)
        *treeview = state->treeview;
    return TRUE;
}
