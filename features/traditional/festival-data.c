/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/festival-data.c - 节日数据动态加载器实现（design.md §3.15）
 *
 * 加载管线：收集 *.conf 文件（系统级 → 用户级）→ 同 id 类型用户文件覆盖
 * 系统文件（整类型替换，含该文件的隐藏节）→ enabled=false 条目剔除 →
 * 隐藏节过滤（custom 条目免疫；规则按装载顺序评估，最后命中者生效）→
 * 空类型（无生效条目）不入类别列表。
 *
 * 容错（design.md §3.17）：格式错误文件警告+跳过；非法条目警告+剔除；
 * 引用未注册历法的条目静默跳过；任何数据问题都不影响插件运行。
 */

#include "festival-data.h"
#include "chinese-lunar.h"
#include "solar-term-sx-table.h"
#include "solar-term-cas-table.h"
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <string.h>
#include <errno.h>
#include "config.h"

/* ── 内部数据结构 ─────────────────────────────────────────────── */

/* CalFestivalItem 释放（深拷贝后的 data 所有权） */
static void
free_festival_item (CalFestivalItem *item)
{
    if (item == NULL)
        return;
    g_free (item->item_id);
    g_free (item->type_id);
    g_free (item->name);
    g_free (item->sname);
    g_free (item->desc);
    g_free (item->icu_calendar);
    g_slice_free (CalFestivalItem, item);
}

static void
free_festival_item_gfunc (gpointer p, gpointer user_data)
{
    (void) user_data;
    free_festival_item (p);
}

/* 深拷贝（assemble 后 data 自有条目；FileContent 继续持有原件） */
static CalFestivalItem *
festival_item_copy (const CalFestivalItem *src)
{
    CalFestivalItem *dst = g_slice_new0 (CalFestivalItem);

    dst->item_id = g_strdup (src->item_id);
    dst->type_id = g_strdup (src->type_id);
    dst->name = g_strdup (src->name);
    dst->sname = g_strdup (src->sname);
    dst->desc = g_strdup (src->desc);
    dst->calendar = src->calendar;
    dst->icu_calendar = g_strdup (src->icu_calendar);
    dst->year = src->year;
    dst->month = src->month;
    dst->day = src->day;
    dst->has_range = src->has_range;
    dst->end_month = src->end_month;
    dst->end_day = src->end_day;
    dst->has_weekday = src->has_weekday;
    dst->weekday = src->weekday;
    dst->count = src->count;
    dst->leap = src->leap;
    dst->rest = src->rest;
    dst->has_time = src->has_time;
    dst->has_second = src->has_second;
    dst->hour = src->hour;
    dst->minute = src->minute;
    dst->second = src->second;
    dst->has_old_date = src->has_old_date;
    dst->old_month = src->old_month;
    dst->old_day = src->old_day;
    dst->is_custom = src->is_custom;
    return dst;
}

/* 隐藏规则（[<类型id>/<节日id>] 或 [<节日id>]，enable 必填） */
typedef struct
{
    gchar  *type_part;    /* 含 "/" 时为类型部分；NULL = 跨类型裸键 */
    gchar  *id_part;      /* 节日 id 部分；尾部通配时不含 '*' */
    gboolean wildcard;    /* 尾部通配（前缀匹配） */
    GArray *years;        /* 可选年份列表（gint）；空 = 全部年份 */
    gboolean enable;      /* false = 隐藏；true = 恢复显示 */
} HideRule;

/* 单文件解析结果 */
typedef struct
{
    gchar *path;
    gboolean is_user;               /* 用户级文件（系统级 = FALSE） */
    gboolean is_custom;             /* custom.conf（仅用户目录） */
    gboolean has_general;
    gchar *type_id;
    gchar *desc;               /* [general] 可选 desc 键（年度范围描述） */
    gchar *display_name;
    gint   general_year;            /* [general].year 继承默认 */
    GPtrArray *items;               /* CalFestivalItem*（未过滤，enabled 已解析） */
    GPtrArray *hides;               /* HideRule* */
    gboolean invalid;               /* 文件级错误（警告后整体跳过） */
} FileContent;

static void free_hide_rule (HideRule *rule);
static void free_file_content (FileContent *fc);

static void
free_hide_rule_gfunc (gpointer p, gpointer user_data)
{
    (void) user_data;
    free_hide_rule (p);
}

static void
free_file_content_gfunc (gpointer p, gpointer user_data)
{
    (void) user_data;
    free_file_content (p);
}

/* 内置农历的 CalFestivalCalConvert 胶水（定义在查询节，此处前向声明） */
static gboolean builtin_lunar_convert (GDateTime *day, CalTradDate *out);

struct _CalFestivalData
{
    GObject parent_instance;

    gchar *system_dir;
    gchar *user_dir;

    GPtrArray *categories;          /* CalFestivalCategory*（不含 custom） */
    GPtrArray *items;               /* 生效条目（custom 恒在最前，其余按类别序） */
    GPtrArray *available;           /* 可用历法 id（不复制，外部管理） */
    gboolean has_custom;            /* custom 源是否有生效条目 */

    GFileMonitor *sys_mon;
    GFileMonitor *user_mon;
    guint         reload_id;        /* 变更防抖定时器 */
};

static void cal_festival_data_dispose (GObject *object);
static void cal_festival_data_finalize (GObject *object);

G_DEFINE_FINAL_TYPE (CalFestivalData, cal_festival_data, G_TYPE_OBJECT)

enum
{
    SIGNAL_RELOADED,
    N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
cal_festival_data_class_init (CalFestivalDataClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = cal_festival_data_dispose;
    object_class->finalize = cal_festival_data_finalize;

    signals[SIGNAL_RELOADED] =
        g_signal_new (CAL_FESTIVAL_DATA_SIGNAL_RELOADED,
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 0);
}

static void
cal_festival_data_init (CalFestivalData *data)
{
    data->categories = g_ptr_array_new ();
    data->items = g_ptr_array_new_with_free_func ((GDestroyNotify) free_festival_item);
    /* 可用历法表：{id, convert} 成对存放（convert NULL = gregorian 内置） */
    data->available = g_ptr_array_new ();
    g_ptr_array_add (data->available, (gpointer) "gregorian");
    g_ptr_array_add (data->available, NULL);
    g_ptr_array_add (data->available, (gpointer) "lunar");
    g_ptr_array_add (data->available, (gpointer) builtin_lunar_convert);
}

static void
cal_festival_data_dispose (GObject *object)
{
    CalFestivalData *data = CAL_FESTIVAL_DATA (object);

    if (data->reload_id != 0)
    {
        g_source_remove (data->reload_id);
        data->reload_id = 0;
    }
    g_clear_object (&data->sys_mon);
    g_clear_object (&data->user_mon);

    G_OBJECT_CLASS (cal_festival_data_parent_class)->dispose (object);
}

static void
cal_festival_data_finalize (GObject *object)
{
    CalFestivalData *data = CAL_FESTIVAL_DATA (object);

    g_ptr_array_unref (data->categories);
    g_ptr_array_unref (data->items);
    g_ptr_array_unref (data->available);
    g_free (data->system_dir);
    g_free (data->user_dir);

    G_OBJECT_CLASS (cal_festival_data_parent_class)->finalize (object);
}

/* ── 文件解析 ─────────────────────────────────────────────────── */

static void
free_hide_rule (HideRule *rule)
{
    g_free (rule->type_part);
    g_free (rule->id_part);
    if (rule->years != NULL)
        g_array_unref (rule->years);
    g_slice_free (HideRule, rule);
}

static void
free_file_content (FileContent *fc)
{
    g_free (fc->path);
    g_free (fc->type_id);
    g_free (fc->display_name);
    g_free (fc->desc);
    if (fc->items != NULL)
    {
        g_ptr_array_foreach (fc->items, free_festival_item_gfunc, NULL);
        g_ptr_array_unref (fc->items);
    }
    if (fc->hides != NULL)
    {
        g_ptr_array_foreach (fc->hides, free_hide_rule_gfunc, NULL);
        g_ptr_array_unref (fc->hides);
    }
    g_slice_free (FileContent, fc);
}

/* 名称/简称解析：g_key_file_get_locale_string 原生支持 name[zh_CN] 等本地化
 * 键并回退裸键（key = "name" / "sname"） */
/* ── 内置节气类别（批次 F3：中国节气/寿星节气改内置编译表） ──────
 * conf 文件归零（HKO 源同期移除）；加载管线末尾把两张编译表展开为
 * 普通条目（与 conf 条目同构，命中/排序/类别快照零特例）。残留的
 * 同 id conf（历史安装副本）在装载时跳过——内置数据取代。 */

typedef struct
{
    const gchar *slug;          /* 条目 id 前缀 */
    const gchar *zh;            /* 中文名 */
    const gchar *en;            /* 英文名 */
    gint std_month;             /* 固定公历月 */
} BuiltinTermName;

/* 节气名表：顺序 = 编译表节气序（小寒→冬至，年内时间序），两表同序 */
static const BuiltinTermName builtin_term_names[] = {
    { "xiaohan", "小寒", "Minor Cold", 1 },
    { "dahan", "大寒", "Major Cold", 1 },
    { "lichun", "立春", "Start of Spring", 2 },
    { "yushui", "雨水", "Rain Water", 2 },
    { "jingzhe", "惊蛰", "Awakening of Insects", 3 },
    { "chunfen", "春分", "Spring Equinox", 3 },
    { "qingming", "清明", "Clear and Bright", 4 },
    { "guyu", "谷雨", "Grain Rain", 4 },
    { "lixia", "立夏", "Start of Summer", 5 },
    { "xiaoman", "小满", "Grain Buds", 5 },
    { "mangzhong", "芒种", "Grain in Ear", 6 },
    { "xiazhi", "夏至", "Summer Solstice", 6 },
    { "xiaoshu", "小暑", "Minor Heat", 7 },
    { "dashu", "大暑", "Major Heat", 7 },
    { "liqiu", "立秋", "Start of Autumn", 8 },
    { "chushu", "处暑", "End of Heat", 8 },
    { "bailu", "白露", "White Dew", 9 },
    { "qiufen", "秋分", "Autumn Equinox", 9 },
    { "hanlu", "寒露", "Cold Dew", 10 },
    { "shuangjiang", "霜降", "Frost's Descent", 10 },
    { "lidong", "立冬", "Start of Winter", 11 },
    { "xiaoxue", "小雪", "Minor Snow", 11 },
    { "daxue", "大雪", "Major Snow", 12 },
    { "dongzhi", "冬至", "Winter Solstice", 12 },
};

/* 内置类别描述（年度范围；类别列/名称（描述）样式用） */
static const gchar *const BUILTIN_SX_DESC = "763-2056";
static const gchar *const BUILTIN_CAS_DESC = "1821-2027";

/* locale 择名：zh 系 locale → 中文名，否则英文名（与 conf 的
 * name/name[zh_CN] 双键 + g_key_file_get_locale_string 语义一致——
 * 语言切换经数据重载到达此处） */
static const gchar *
builtin_locale_name (const BuiltinTermName *t)
{
    const gchar *const *langs = g_get_language_names ();

    for (; *langs != NULL; langs++)
    {
        if (g_str_has_prefix (*langs, "zh"))
            return t->zh;
        if (g_strcmp0 (*langs, "C") == 0)
            break;
    }
    return t->en;
}

/* 单张编译表 → 条目追加（Gregorian 带时刻；CAS 分钟级无 second 键
 * 语义 = has_second FALSE → 显示 HH:MM） */
static void
expand_solar_term_table (GPtrArray *items, const guint32 *table,
                         const gchar *type_id, gint base_year, gint years,
                         const gchar *term_desc, gboolean with_second)
{
    gint y, k;

    for (y = 0; y < years; y++)
    {
        for (k = 0; k < 24; k++)
        {
            const BuiltinTermName *tn = &builtin_term_names[k];
            guint32 v = table[y * 24 + k];
            gint day = (v & 0x1F);
            gint hour = ((v >> 5) & 0x1F);
            gint minute = ((v >> 10) & 0x3F);
            gint second = ((v >> 16) & 0x3F);
            gint old_month = ((v >> 22) & 0xF);
            gint old_day = ((v >> 26) & 0x1F);
            CalFestivalItem *item = g_slice_new0 (CalFestivalItem);
            const gchar *disp = builtin_locale_name (tn);

            item->item_id = g_strdup_printf ("%s-%d-%02d%02d",
                                             tn->slug, base_year + y,
                                             tn->std_month, day);
            item->type_id = g_strdup (type_id);
            item->name = g_strdup (disp);
            item->sname = g_strdup (disp);
            item->calendar = CAL_FESTIVAL_CAL_GREGORIAN;
            item->year = base_year + y;
            item->month = tn->std_month;
            item->day = day;
            item->has_time = TRUE;
            item->has_second = with_second;
            item->hour = hour;
            item->minute = minute;
            item->second = second;
            if (old_month >= 1 && old_month <= 12
                && old_day >= 1 && old_day <= 31)
            {
                item->has_old_date = TRUE;
                item->old_month = old_month;
                item->old_day = old_day;
            }
            item->desc = g_strdup (term_desc);
            g_ptr_array_add (items, item);
        }
    }
}

/* 类别描述：内置节气两类挂年度范围（用户定夺"名称（描述）"样式） */
static const gchar *
builtin_category_desc (const gchar *type_id)
{
    if (g_strcmp0 (type_id, "chinese-solar-term-sx") == 0)
        return BUILTIN_SX_DESC;
    if (g_strcmp0 (type_id, "chinese-solar-term-cas") == 0)
        return BUILTIN_CAS_DESC;
    return NULL;
}

/* 内置类别描述符（快照追加用；显示名随 locale 择 zh/en） */
typedef struct
{
    const gchar *type_id;
    const gchar *zh;
    const gchar *en;
    const gchar *desc;
} BuiltinCategoryDesc;

static const BuiltinCategoryDesc builtin_categories[] = {
    { "chinese-solar-term-sx", "寿星节气", "Shouxing Solar Terms",
      BUILTIN_SX_DESC },
    { "chinese-solar-term-cas", "中国节气", "Chinese Solar Terms",
      BUILTIN_CAS_DESC },
};

static const gchar *
builtin_locale_pair (const gchar *zh, const gchar *en)
{
    const gchar *const *langs = g_get_language_names ();

    for (; *langs != NULL; langs++)
    {
        if (g_str_has_prefix (*langs, "zh"))
            return zh;
        if (g_strcmp0 (*langs, "C") == 0)
            break;
    }
    return en;
}

/* 内置节气 id 集（装载时同 id conf 跳过——内置数据取代历史副本） */
static gboolean
is_builtin_solar_term_id (const gchar *id)
{
    return g_strcmp0 (id, "chinese-solar-term-sx") == 0
        || g_strcmp0 (id, "chinese-solar-term-cas") == 0
        || g_strcmp0 (id, "chinese-solar-term-hko") == 0;
}

/* 类别快照元素释放（与 CalFestivalCategory 的分配方式配套） */
static gchar *
parse_locale_name (GKeyFile    *kf,
                   const gchar *group,
                   const gchar *key,
                   gboolean    *found)
{
    GError *error = NULL;
    gchar  *name;

    name = g_key_file_get_locale_string (kf, group, key, NULL, &error);
    if (error != NULL)
    {
        g_error_free (error);
        *found = FALSE;
        return NULL;
    }
    *found = TRUE;
    return name;
}

/* 年份列表：逗号分隔；任一记号非法 → 整节无效 */
static GArray *
parse_year_list (const gchar *value)
{
    GArray *years = g_array_new (FALSE, FALSE, sizeof (gint));
    gchar **tokens = g_strsplit (value, ",", -1);
    gboolean ok = TRUE;
    gsize i;

    for (i = 0; tokens[i] != NULL; i++)
    {
        gchar *end = NULL;
        gint64 v = g_ascii_strtoll (tokens[i], &end, 10);

        if (end == tokens[i] || *end != '\0' || v <= 0 || v > 9999)
        {
            ok = FALSE;
            break;
        }
        g_array_append_val (years, v);
    }
    g_strfreev (tokens);
    if (!ok || years->len == 0)
    {
        g_array_unref (years);
        return NULL;
    }
    return years;
}

/* 隐藏节：节名 = [类型id/]节日id，尾部 '*' = 前缀通配；enable 必填 */
static HideRule *
parse_hide_section (GKeyFile    *kf,
                    const gchar *group,
                    const gchar *path)
{
    HideRule *rule;
    GError *error = NULL;
    const gchar *rest;
    const gchar *star;
    gchar *enable_str;
    gboolean enable;
    gchar *year_str = NULL;

    enable_str = g_key_file_get_value (kf, group, "enable", NULL);
    if (enable_str == NULL)
    {
        g_warning ("节日数据 %s: 隐藏节 [%s] 缺少必填 enable 键，该节被忽略",
                   path, group);
        return NULL;
    }
    enable = g_key_file_get_boolean (kf, group, "enable", &error);
    if (error != NULL)
    {
        g_warning ("节日数据 %s: 隐藏节 [%s] 的 enable 键非法，该节被忽略",
                   path, group);
        g_error_free (error);
        g_free (enable_str);
        return NULL;
    }
    g_free (enable_str);

    /* 年份列表（可选） */
    year_str = g_key_file_get_value (kf, group, "year", NULL);
    if (year_str != NULL)
    {
        /* 有 year 键必须能解析出列表（强制显式、防误用） */
        GArray *years = parse_year_list (year_str);

        g_free (year_str);
        if (years == NULL)
        {
            g_warning ("节日数据 %s: 隐藏节 [%s] 的 year 键非法，该节被忽略",
                       path, group);
            return NULL;
        }
        rule = g_slice_new0 (HideRule);
        rule->years = years;
    }
    else
    {
        rule = g_slice_new0 (HideRule);
    }
    rule->enable = enable;

    star = strrchr (group, '*');
    if (star != NULL && star[1] == '\0')
    {
        /* 尾部通配（仅支持末尾一个 '*'）：三种形态——
         *   <type>/<base>*  → 该类型下前缀命中
         *   <type>/星       → 该类型全部条目
         *   <base>*         → 跨类型前缀命中 */
        const gchar *slash = (star > group) ? strchr (group, '/') : NULL;

        if (star == group)
        {
            g_warning ("节日数据 %s: 隐藏节 [%s] 通配符不能单独成键，该节被忽略",
                       path, group);
            free_hide_rule (rule);
            return NULL;
        }
        rule->wildcard = TRUE;
        if (slash != NULL && slash < star)
        {
            rule->type_part = g_strndup (group, slash - group);
            rule->id_part = g_strndup (slash + 1, star - slash - 1);
        }
        else
        {
            rule->id_part = g_strndup (group, star - group);
        }
    }
    else if (strchr (group, '/') != NULL)
    {
        const gchar *slash = strchr (group, '/');

        rule->type_part = g_strndup (group, slash - group);
        rest = slash + 1;
        if (*rest == '\0')
        {
            g_warning ("节日数据 %s: 隐藏节 [%s] 缺少节日 id，该节被忽略",
                       path, group);
            free_hide_rule (rule);
            return NULL;
        }
        rule->id_part = g_strdup (rest);
    }
    else
    {
        rule->id_part = g_strdup (group);
    }

    if (rule->wildcard && rule->id_part != NULL && strchr (rule->id_part, '*') != NULL)
    {
        g_warning ("节日数据 %s: 隐藏节 [%s] 仅支持尾部通配，该节被忽略",
                   path, group);
        free_hide_rule (rule);
        return NULL;
    }

    return rule;
}

/* 条目解析；返回 NULL = 条目无效（已警告，调用方跳过） */
static CalFestivalItem *
parse_item (FileContent *fc,
            GKeyFile    *kf,
            const gchar *group,     /* "item/<id>" */
            const gchar *path)
{
    CalFestivalItem *item;
    const gchar *item_id = group + strlen ("item/");
    GError *error = NULL;
    gboolean name_found;
    gchar *type_str;
    gint month, day = 0, weekday = 0, count = 0;
    gboolean has_day, has_weekday, has_leap, leap = FALSE;
    gint rest = -1;

    if (strchr (item_id, '/') != NULL || *item_id == '\0')
    {
        g_warning ("节日数据 %s: 条目节 [%s] 的 id 含 \"/\" 或为空，条目被跳过",
                   path, group);
        return NULL;
    }

    item = g_slice_new0 (CalFestivalItem);
    item->item_id = g_strdup (item_id);
    item->type_id = fc->is_custom ? g_strdup ("custom") : g_strdup (fc->type_id);
    item->is_custom = fc->is_custom;
    item->rest = -1;                /* 缺省：未指定休/班 */

    item->name = parse_locale_name (kf, group, "name", &name_found);
    if (!name_found || item->name == NULL || *item->name == '\0')
    {
        g_warning ("节日数据 %s: 条目 [%s] 缺少 name 键，条目被跳过", path, group);
        g_free (item->item_id);
        g_free (item->type_id);
        g_free (item->name);
        g_slice_free (CalFestivalItem, item);
        return NULL;
    }

    /* 简称（可选，locale 同 name；缺键/空值 → 回退 name，恒非空；
     * 副行与 tooltip 用，design.md §3.15） */
    {
        gboolean sname_found = FALSE;

        item->sname = parse_locale_name (kf, group, "sname", &sname_found);
        if (!sname_found || item->sname == NULL || *item->sname == '\0')
        {
            g_free (item->sname);
            item->sname = g_strdup (item->name);
        }
    }

    /* desc（可选，locale 键 desc/desc[zh_CN]——具体条目描述；
     * 缺键 = NULL，不占显示） */
    {
        gboolean desc_found = FALSE;

        item->desc = parse_locale_name (kf, group, "desc", &desc_found);
        if (!desc_found || item->desc == NULL || *item->desc == '\0')
        {
            g_free (item->desc);
            item->desc = NULL;
        }
    }

    /* enabled（默认 true；custom 条目无 enabled 键——删除即移除） */
    if (!fc->is_custom)
    {
        gboolean enabled = TRUE;

        if (g_key_file_has_key (kf, group, "enabled", NULL))
        {
            enabled = g_key_file_get_boolean (kf, group, "enabled", &error);
            if (error != NULL)
            {
                g_warning ("节日数据 %s: 条目 [%s] 的 enabled 键非法，条目被跳过",
                           path, group);
                g_error_free (error);
                goto fail;
            }
        }
        if (!enabled)
            goto fail;              /* 剔除，不计警告 */
    }

    type_str = g_key_file_get_string (kf, group, "type", &error);
    if (error != NULL || type_str == NULL)
    {
        g_warning ("节日数据 %s: 条目 [%s] 缺少 type 键，条目被跳过", path, group);
        g_clear_error (&error);
        goto fail;
    }
    if (g_strcmp0 (type_str, "gregorian") == 0)
    {
        item->calendar = CAL_FESTIVAL_CAL_GREGORIAN;
    }
    else if (g_strcmp0 (type_str, "lunar") == 0)
    {
        item->calendar = CAL_FESTIVAL_CAL_LUNAR;
    }
    else if (g_str_has_prefix (type_str, "icu:") && type_str[4] != '\0')
    {
        item->calendar = CAL_FESTIVAL_CAL_ICU;
        item->icu_calendar = g_strdup (type_str + 4);
    }
    else
    {
        g_warning ("节日数据 %s: 条目 [%s] 引用未知历法 \"%s\"，条目被跳过",
                   path, group, type_str);
        g_free (type_str);
        goto fail;
    }
    g_free (type_str);

    month = (gint) g_key_file_get_integer (kf, group, "month", &error);
    if (error != NULL || month < 1 || month > 12)
    {
        g_warning ("节日数据 %s: 条目 [%s] 的 month 键缺失或非法，条目被跳过",
                   path, group);
        g_clear_error (&error);
        goto fail;
    }
    item->month = month;

    has_day = g_key_file_has_key (kf, group, "day", NULL);
    has_weekday = g_key_file_has_key (kf, group, "weekday", NULL);

    if (has_day)
    {
        day = (gint) g_key_file_get_integer (kf, group, "day", &error);
        if (error != NULL || day < 1 || day > 31)
        {
            g_warning ("节日数据 %s: 条目 [%s] 的 day 键非法，条目被跳过",
                       path, group);
            g_clear_error (&error);
            goto fail;
        }
        item->day = day;
    }
    if (has_weekday)
    {
        weekday = (gint) g_key_file_get_integer (kf, group, "weekday", &error);
        if (error != NULL || weekday < 0 || weekday > 6)
        {
            g_warning ("节日数据 %s: 条目 [%s] 的 weekday 键非法，条目被跳过",
                       path, group);
            g_clear_error (&error);
            goto fail;
        }
        item->weekday = weekday;
    }

    /* 匹配模式由键组合隐含：day 存在 → 日期模式优先；weekday 存在 → 星期模式 */
    if (has_day)
    {
        /* 日期模式基准日有效性（如 2 月 30 日） */
        if (!g_date_valid_dmy ((GDateDay) day, (GDateMonth) month, 2000))
        {
            g_warning ("节日数据 %s: 条目 [%s] 基准日期 %d 月 %d 日不存在，条目被跳过",
                       path, group, month, day);
            goto fail;
        }
    }
    else if (has_weekday)
    {
        item->has_weekday = TRUE;
    }
    else
    {
        g_warning ("节日数据 %s: 条目 [%s] 既无 day 也无 weekday，条目被跳过",
                   path, group);
        goto fail;
    }

    /* 区间结束（可选） */
    if (g_key_file_has_key (kf, group, "end-month", NULL))
    {
        gint em = (gint) g_key_file_get_integer (kf, group, "end-month", &error);

        if (error != NULL || em < 1 || em > 12)
        {
            g_warning ("节日数据 %s: 条目 [%s] 的 end-month 非法，条目被跳过",
                       path, group);
            g_clear_error (&error);
            goto fail;
        }
        if (!g_key_file_has_key (kf, group, "end-day", NULL))
        {
            g_warning ("节日数据 %s: 条目 [%s] 有 end-month 无 end-day，条目被跳过",
                       path, group);
            goto fail;
        }
        {
            gint ed = (gint) g_key_file_get_integer (kf, group, "end-day", &error);

            if (error != NULL || ed < 1 || ed > 31)
            {
                g_warning ("节日数据 %s: 条目 [%s] 的 end-day 非法，条目被跳过",
                           path, group);
                g_clear_error (&error);
                goto fail;
            }
            if (em * 100 + ed < month * 100 + day)
            {
                g_warning ("节日数据 %s: 条目 [%s] 区间结束早于开始，条目被跳过",
                           path, group);
                goto fail;
            }
            item->has_range = TRUE;
            item->end_month = em;
            item->end_day = ed;
        }
    }
    else if (g_key_file_has_key (kf, group, "end-day", NULL))
    {
        g_warning ("节日数据 %s: 条目 [%s] 有 end-day 无 end-month，条目被跳过",
                   path, group);
        goto fail;
    }

    /* count（单一键，语义由模式决定） */
    if (g_key_file_has_key (kf, group, "count", NULL))
    {
        count = (gint) g_key_file_get_integer (kf, group, "count", &error);
        if (error != NULL)
        {
            g_warning ("节日数据 %s: 条目 [%s] 的 count 键非法，条目被跳过",
                       path, group);
            g_clear_error (&error);
            goto fail;
        }
    }
    item->count = count;

    /* 农历闰月（可选） */
    has_leap = g_key_file_has_key (kf, group, "leap", NULL);
    if (has_leap)
    {
        leap = g_key_file_get_boolean (kf, group, "leap", &error);
        if (error != NULL)
        {
            g_warning ("节日数据 %s: 条目 [%s] 的 leap 键非法，条目被跳过",
                       path, group);
            g_clear_error (&error);
            goto fail;
        }
        if (item->calendar != CAL_FESTIVAL_CAL_LUNAR && leap)
        {
            g_warning ("节日数据 %s: 条目 [%s] 仅农历条目可用 leap 键，条目被跳过",
                       path, group);
            goto fail;
        }
        item->leap = leap;
    }

    /* rest（true=休 / false=班；两种写法解析等价） */
    if (g_key_file_has_key (kf, group, "rest", NULL))
    {
        rest = g_key_file_get_boolean (kf, group, "rest", &error) ? 1 : 0;
        if (error != NULL)
        {
            g_warning ("节日数据 %s: 条目 [%s] 的 rest 键非法，条目被跳过",
                       path, group);
            g_clear_error (&error);
            goto fail;
        }
        item->rest = rest;
    }

    /* 生效年份：条目 year 优先，缺省继承 [general].year */
    if (g_key_file_has_key (kf, group, "year", NULL))
    {
        gint year = (gint) g_key_file_get_integer (kf, group, "year", &error);

        if (error != NULL || year <= 0)
        {
            g_warning ("节日数据 %s: 条目 [%s] 的 year 键非法，条目被跳过",
                       path, group);
            g_clear_error (&error);
            goto fail;
        }
        item->year = year;
    }
    else
    {
        item->year = fc->general_year;
    }

    /* 带时刻键（2026-11-09 用户定稿：hour/minute/second 可选——key 存在
     * 即"带时刻"条目，日期匹配仍按整天，时刻仅用于 festival-info 显示；
     * minute/second 须与 hour 同现、缺省补 0；非法组合/越界 → 条目警告
     * +剔除，design.md §3.15） */
    {
        gboolean has_hour = g_key_file_has_key (kf, group, "hour", NULL);
        gboolean has_minute = g_key_file_has_key (kf, group, "minute", NULL);
        gboolean has_second = g_key_file_has_key (kf, group, "second", NULL);

        if (has_hour || has_minute || has_second)
        {
            gint v_h = 0, v_m = 0, v_s = 0;

            if (!has_hour)
            {
                g_warning ("节日数据 %s: 条目 [%s] 的 minute/second 键必须"
                           "与 hour 同现，条目被跳过", path, group);
                goto fail;
            }
            v_h = g_key_file_get_integer (kf, group, "hour", &error);
            if (error != NULL || v_h < 0 || v_h > 23)
            {
                g_warning ("节日数据 %s: 条目 [%s] 的 hour 键非法（0–23），"
                           "条目被跳过", path, group);
                g_clear_error (&error);
                goto fail;
            }
            if (has_minute)
            {
                v_m = g_key_file_get_integer (kf, group, "minute", &error);
                if (error != NULL || v_m < 0 || v_m > 59)
                {
                    g_warning ("节日数据 %s: 条目 [%s] 的 minute 键非法"
                               "（0–59），条目被跳过", path, group);
                    g_clear_error (&error);
                    goto fail;
                }
            }
            if (has_second)
            {
                v_s = g_key_file_get_integer (kf, group, "second", &error);
                if (error != NULL || v_s < 0 || v_s > 59)
                {
                    g_warning ("节日数据 %s: 条目 [%s] 的 second 键非法"
                               "（0–59），条目被跳过", path, group);
                    g_clear_error (&error);
                    goto fail;
                }
            }
            item->has_time = TRUE;
            item->has_second = has_second;
            item->hour = v_h;
            item->minute = v_m;
            item->second = v_s;
        }
    }

    return item;

fail:
    g_free (item->item_id);
    g_free (item->type_id);
    g_free (item->name);
    g_free (item->sname);
    g_free (item->desc);
    g_free (item->icu_calendar);
    g_slice_free (CalFestivalItem, item);
    return NULL;
}

/* 单文件解析；返回 FileContent（invalid=TRUE 表示整体跳过） */
static FileContent *
parse_file (const gchar *path,
            gboolean     is_custom,
            gboolean     is_user)
{
    FileContent *fc;
    GKeyFile *kf;
    GError *error = NULL;
    gchar **groups;
    gsize n_groups, i;

    fc = g_slice_new0 (FileContent);
    fc->path = g_strdup (path);
    fc->is_custom = is_custom;
    fc->is_user = is_user;
    fc->items = g_ptr_array_new ();
    fc->hides = g_ptr_array_new ();

    kf = g_key_file_new ();
    if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, &error))
    {
        g_warning ("节日数据 %s 读取失败: %s（文件被跳过）", path, error->message);
        g_error_free (error);
        fc->invalid = TRUE;
        g_key_file_free (kf);
        return fc;
    }

    if (is_custom)
    {
        /* custom.conf：无 [general]（类型恒为 custom），全部组按 item/ 或隐藏节解析 */
        fc->type_id = g_strdup ("custom");
        fc->display_name = g_strdup ("Custom");
        fc->has_general = TRUE;
    }
    else
    {
        if (g_key_file_has_group (kf, "general"))
        {
            gchar *id = g_key_file_get_string (kf, "general", "id", NULL);
            gboolean name_found;

            if (id == NULL || *id == '\0' || strchr (id, '/') != NULL)
            {
                g_warning ("节日数据 %s: [general] 缺少合法 id（不得含 \"/\"），文件被跳过",
                           path);
                g_free (id);
                fc->invalid = TRUE;
                g_key_file_free (kf);
                return fc;
            }
            if (is_builtin_solar_term_id (id))
            {
                /* 批次 F3：中国/寿星节气改内置编译表——历史安装副本
                 * 跳过不警告（内置数据取代，文件可自行删除） */
                fc->invalid = TRUE;
                g_key_file_free (kf);
                return fc;
            }
            fc->type_id = id;
            fc->display_name = parse_locale_name (kf, "general", "name", &name_found);
            if (!name_found)
            {
                g_warning ("节日数据 %s: [general] 缺少 name 键，文件被跳过", path);
                fc->invalid = TRUE;
                g_key_file_free (kf);
                return fc;
            }
            /* desc（可选，locale 键 desc/desc[zh_CN]——类别描述） */
            fc->desc = parse_locale_name (kf, "general", "desc", &name_found);
            if (!name_found)
                fc->desc = NULL;
            fc->has_general = TRUE;
            fc->general_year = (gint) g_key_file_get_integer (kf, "general", "year", NULL);
            if (fc->general_year < 0)
                fc->general_year = 0;
        }
        /* 无 [general] 的文件：仅隐藏节有效（作为隐藏规则来源） */
    }

    groups = g_key_file_get_groups (kf, &n_groups);
    for (i = 0; i < n_groups; i++)
    {
        const gchar *group = groups[i];

        if (g_strcmp0 (group, "general") == 0)
            continue;

        if (g_str_has_prefix (group, "item/"))
        {
            CalFestivalItem *item = parse_item (fc, kf, group, path);

            if (item != NULL)
                g_ptr_array_add (fc->items, item);
        }
        else
        {
            HideRule *rule = parse_hide_section (kf, group, path);

            if (rule != NULL)
                g_ptr_array_add (fc->hides, rule);
        }
    }
    g_strfreev (groups);
    g_key_file_free (kf);
    return fc;
}

/* ── 数据集装配 ───────────────────────────────────────────────── */

static gint
strcmp_ptr (gconstpointer a, gconstpointer b)
{
    return g_strcmp0 (*(const gchar *const *) a, *(const gchar *const *) b);
}

static GPtrArray *
list_conf_files (const gchar *dir)
{
    GPtrArray *files = g_ptr_array_new_with_free_func (g_free);
    GDir *gdir;
    const gchar *name;

    gdir = g_dir_open (dir, 0, NULL);
    if (gdir == NULL)
        return files;

    while ((name = g_dir_read_name (gdir)) != NULL)
    {
        if (g_str_has_suffix (name, ".conf"))       /* .template 永不解析 */
            g_ptr_array_add (files, g_build_filename (dir, name, NULL));
    }
    g_dir_close (gdir);

    g_ptr_array_sort (files, strcmp_ptr);           /* 文件名序，确定性装载 */
    return files;
}

/* 条目是否命中隐藏规则集（custom 条目免疫；规则按序评估，最后命中者生效） */
static gboolean
item_is_hidden (GPtrArray *rules, const CalFestivalItem *item)
{
    gboolean hidden = FALSE;
    guint i;

    if (item->is_custom)
        return FALSE;

    for (i = 0; i < rules->len; i++)
    {
        HideRule *rule = g_ptr_array_index (rules, i);
        gboolean match;

        /* 类型部分匹配 */
        if (rule->type_part != NULL)
        {
            if (g_strcmp0 (rule->type_part, item->type_id) != 0)
                continue;
        }

        /* id 部分匹配 */
        if (rule->wildcard)
            match = g_str_has_prefix (item->item_id, rule->id_part);
        else
            match = g_strcmp0 (item->item_id, rule->id_part) == 0;
        if (!match)
            continue;

        /* 年份粒度：带年份列表的规则只作用于有生效年份的条目 */
        if (rule->years != NULL && rule->years->len > 0)
        {
            gboolean year_match = FALSE;
            guint j;

            if (item->year <= 0)
                continue;
            for (j = 0; j < rule->years->len; j++)
            {
                if (g_array_index (rule->years, gint, j) == item->year)
                {
                    year_match = TRUE;
                    break;
                }
            }
            if (!year_match)
                continue;
        }

        hidden = !rule->enable;
    }

    return hidden;
}

static void
assemble (CalFestivalData *data,
          GPtrArray       *file_contents)   /* FileContent*，装载序 */
{
    GPtrArray *rules;         /* HideRule*：装载序 */
    GPtrArray *type_order;    /* gchar*：类型 id 首现序 */
    GPtrArray *type_files;    /* GPtrArray*(FileContent*)，与 type_order 平行 */
    guint i, j;
    gboolean has_custom_items = FALSE;
    GPtrArray *custom_items;

    rules = g_ptr_array_new ();
    type_order = g_ptr_array_new_with_free_func (g_free);
    type_files = g_ptr_array_new_with_free_func ((GDestroyNotify) g_ptr_array_unref);
    custom_items = g_ptr_array_new ();

    /* 分组：同 id 类型的文件集（保持装载序；同层级同 id 合并，
     * 用户级同 id 覆盖系统级——年度文件 <类型id>-<年份>.conf 依赖合并语义） */
    for (i = 0; i < file_contents->len; i++)
    {
        FileContent *fc = g_ptr_array_index (file_contents, i);

        if (fc->invalid)
            continue;

        if (fc->is_custom)
        {
            for (j = 0; j < fc->items->len; j++)
                g_ptr_array_add (custom_items, g_ptr_array_index (fc->items, j));
            for (j = 0; j < fc->hides->len; j++)
                g_ptr_array_add (rules, g_ptr_array_index (fc->hides, j));
        }
        else if (fc->has_general)
        {
            GPtrArray *group = NULL;

            for (j = 0; j < type_order->len; j++)
            {
                const gchar *tid = g_ptr_array_index (type_order, j);

                if (g_strcmp0 (tid, fc->type_id) == 0)
                {
                    group = g_ptr_array_index (type_files, j);
                    break;
                }
            }
            if (group == NULL)
            {
                group = g_ptr_array_new ();
                g_ptr_array_add (type_order, g_strdup (fc->type_id));
                g_ptr_array_add (type_files, group);
            }
            g_ptr_array_add (group, fc);
        }
        else
        {
            /* 无 [general] 的文件：仅隐藏规则来源 */
            for (j = 0; j < fc->hides->len; j++)
                g_ptr_array_add (rules, g_ptr_array_index (fc->hides, j));
        }
    }

    /* 隐藏规则：类型文件的规则按装载序收集；某类型存在用户级文件时，
     * 其系统级文件（含隐藏节）整体失效 */
    for (i = 0; i < type_order->len; i++)
    {
        GPtrArray *group = g_ptr_array_index (type_files, i);
        gboolean has_user = FALSE;

        for (j = 0; j < group->len; j++)
        {
            FileContent *fc = g_ptr_array_index (group, j);

            if (fc->is_user)
            {
                has_user = TRUE;
                break;
            }
        }
        for (j = 0; j < group->len; j++)
        {
            FileContent *fc = g_ptr_array_index (group, j);
            guint k;

            if (has_user && !fc->is_user)
                continue;
            for (k = 0; k < fc->hides->len; k++)
                g_ptr_array_add (rules, g_ptr_array_index (fc->hides, k));
        }
    }

    /* 类别列表：合并后无生效条目的类型不入列表；custom 豁免（不入列表） */
    g_ptr_array_set_size (data->categories, 0);
    for (i = 0; i < type_order->len; i++)
    {
        GPtrArray *group = g_ptr_array_index (type_files, i);
        const gchar *tid = g_ptr_array_index (type_order, i);
        gboolean has_user = FALSE;
        gboolean has_active = FALSE;
        const gchar *display_name = NULL;
        guint k;

        for (j = 0; j < group->len; j++)
        {
            FileContent *fc = g_ptr_array_index (group, j);

            if (fc->is_user)
            {
                has_user = TRUE;
                break;
            }
        }
        /* 显示名/desc 取参与合并的首个定义（用户级优先于系统级） */
        const gchar *fc_desc_first = NULL;
        for (j = 0; j < group->len; j++)
        {
            FileContent *fc = g_ptr_array_index (group, j);

            if (has_user && !fc->is_user)
                continue;
            if (display_name == NULL)
                display_name = fc->display_name;
            if (fc_desc_first == NULL && fc->desc != NULL)
                fc_desc_first = fc->desc;
        }
        for (j = 0; j < group->len; j++)
        {
            FileContent *fc = g_ptr_array_index (group, j);

            for (k = 0; k < fc->items->len; k++)
            {
                const CalFestivalItem *item = g_ptr_array_index (fc->items, k);

                if (!item_is_hidden (rules, item))
                {
                    has_active = TRUE;
                    break;
                }
            }
            if (has_active)
                break;
        }
        if (has_active)
        {
            CalFestivalCategory *cat = g_slice_new0 (CalFestivalCategory);

            cat->type_id = g_strdup (tid);
            cat->display_name = g_strdup (display_name);
            cat->desc = g_strdup (fc_desc_first);
            g_ptr_array_add (data->categories, cat);
        }
    }

    /* 内置节气类别（批次 F3）：恒有数据，追加于 conf 类别之后 */
    for (i = 0; i < (gint) G_N_ELEMENTS (builtin_categories); i++)
    {
        const BuiltinCategoryDesc *bc = &builtin_categories[i];
        CalFestivalCategory *cat = g_slice_new0 (CalFestivalCategory);

        cat->type_id = g_strdup (bc->type_id);
        cat->display_name = g_strdup (builtin_locale_pair (bc->zh, bc->en));
        cat->desc = g_strdup (bc->desc);
        g_ptr_array_add (data->categories, cat);
    }

    /* 生效条目：custom 恒在最前，其余按类别首现序（类型内按文件序合并）。
     * 深拷贝进 data（FileContent 仍持有原件，由 free_file_content 统一释放）。 */
    g_ptr_array_set_size (data->items, 0);
    if (custom_items->len > 0)
    {
        for (i = 0; i < custom_items->len; i++)
        {
            const CalFestivalItem *item = g_ptr_array_index (custom_items, i);

            g_ptr_array_add (data->items, festival_item_copy (item));
        }
        has_custom_items = TRUE;
    }
    for (i = 0; i < type_order->len; i++)
    {
        GPtrArray *group = g_ptr_array_index (type_files, i);
        gboolean has_user = FALSE;

        for (j = 0; j < group->len; j++)
        {
            FileContent *fc = g_ptr_array_index (group, j);

            if (fc->is_user)
            {
                has_user = TRUE;
                break;
            }
        }
        for (j = 0; j < group->len; j++)
        {
            FileContent *fc = g_ptr_array_index (group, j);
            guint m;

            if (has_user && !fc->is_user)
                continue;       /* 用户级覆盖：系统级文件整体失效 */
            for (m = 0; m < fc->items->len; m++)
            {
                const CalFestivalItem *item = g_ptr_array_index (fc->items, m);

                if (!item_is_hidden (rules, item))
                    g_ptr_array_add (data->items, festival_item_copy (item));
            }
        }
    }

    data->has_custom = has_custom_items;

    /* 内置节气（批次 F3）：两张编译表展开为普通条目（数组尾部追加，
     * 命中/排序经 category 启用序与 conf 条目同构） */
    expand_solar_term_table (data->items, cal_solar_term_sx,
                             "chinese-solar-term-sx", SX_TERM_BASE_YEAR,
                             SX_TERM_YEARS, BUILTIN_SX_DESC, TRUE);
    expand_solar_term_table (data->items, cal_solar_term_cas,
                             "chinese-solar-term-cas", CAS_TERM_BASE_YEAR,
                             CAS_TERM_YEARS, BUILTIN_CAS_DESC, FALSE);

    g_ptr_array_unref (rules);
    g_ptr_array_unref (type_order);
    g_ptr_array_unref (type_files);
    g_ptr_array_unref (custom_items);
}

/* ── 装载与重载 ───────────────────────────────────────────────── */

static void
load_all (CalFestivalData *data)
{
    GPtrArray *file_contents = g_ptr_array_new ();
    GPtrArray *files;
    guint i;

    files = list_conf_files (data->system_dir);
    for (i = 0; i < files->len; i++)
    {
        const gchar *path = g_ptr_array_index (files, i);
        const gchar *name = strrchr (path, G_DIR_SEPARATOR) + 1;

        /* custom.conf 仅用户目录识别 */
        if (g_strcmp0 (name, "custom.conf") == 0)
            continue;
        g_ptr_array_add (file_contents, parse_file (path, FALSE, FALSE));
    }
    g_ptr_array_unref (files);

    files = list_conf_files (data->user_dir);
    for (i = 0; i < files->len; i++)
    {
        const gchar *path = g_ptr_array_index (files, i);
        const gchar *name = strrchr (path, G_DIR_SEPARATOR) + 1;

        g_ptr_array_add (file_contents,
                         parse_file (path, g_strcmp0 (name, "custom.conf") == 0, TRUE));
    }
    g_ptr_array_unref (files);

    assemble (data, file_contents);

    g_ptr_array_foreach (file_contents, free_file_content_gfunc, NULL);
    g_ptr_array_unref (file_contents);
}

static gboolean
reload_idle (gpointer user_data)
{
    CalFestivalData *data = CAL_FESTIVAL_DATA (user_data);

    data->reload_id = 0;
    cal_festival_data_reload (data);
    return G_SOURCE_REMOVE;
}

static void
on_dir_changed (GFileMonitor     *monitor,
                GFile            *file,
                GFile            *other_file,
                GFileMonitorEvent event_type,
                gpointer          user_data)
{
    CalFestivalData *data = CAL_FESTIVAL_DATA (user_data);
    const gchar *name = (file != NULL) ? g_file_get_basename (file) : NULL;

    (void) monitor;
    (void) other_file;

    /* 仅关注 .conf 文件事件；防抖 300ms 合并保存产生的多次事件 */
    if (name == NULL || !g_str_has_suffix (name, ".conf"))
        return;
    if (event_type != G_FILE_MONITOR_EVENT_CHANGED
        && event_type != G_FILE_MONITOR_EVENT_CREATED
        && event_type != G_FILE_MONITOR_EVENT_DELETED
        && event_type != G_FILE_MONITOR_EVENT_RENAMED)
        return;

    if (data->reload_id != 0)
        g_source_remove (data->reload_id);
    data->reload_id = g_timeout_add (300, reload_idle, data);
}

/* 首次运行：创建用户目录 + 复制 .template 模板（已有文件永不覆盖） */
static void
ensure_user_dir (CalFestivalData *data)
{
    const gchar *templates[] = { "custom.conf.template", "new-festivals.conf.template" };
    gsize i;

    if (g_mkdir_with_parents (data->user_dir, 0755) != 0)
    {
        g_warning ("用户节日数据目录创建失败: %s", data->user_dir);
        return;
    }

    for (i = 0; i < G_N_ELEMENTS (templates); i++)
    {
        gchar *src = g_build_filename (data->system_dir, templates[i], NULL);
        gchar *dst = g_build_filename (data->user_dir, templates[i], NULL);
        GFile *src_file = g_file_new_for_path (src);
        GFile *dst_file = g_file_new_for_path (dst);
        GError *error = NULL;

        if (!g_file_query_exists (dst_file, NULL)
            && g_file_query_exists (src_file, NULL))
        {
            if (!g_file_copy (src_file, dst_file, G_FILE_COPY_NONE, NULL,
                              NULL, NULL, &error))
            {
                g_warning ("模板 %s 复制失败: %s", templates[i], error->message);
                g_error_free (error);
            }
        }

        g_object_unref (src_file);
        g_object_unref (dst_file);
        g_free (src);
        g_free (dst);
    }
}

static void
start_monitor (CalFestivalData *data, const gchar *dir, GFileMonitor **mon)
{
    GFile *file = g_file_new_for_path (dir);
    GError *error = NULL;

    *mon = g_file_monitor_directory (file, G_FILE_MONITOR_NONE, NULL, &error);
    if (error != NULL)
    {
        g_warning ("监视目录失败 %s: %s", dir, error->message);
        g_error_free (error);
    }
    else
    {
        g_signal_connect (*mon, "changed", G_CALLBACK (on_dir_changed), data);
    }
    g_object_unref (file);
}

static void
init_common (CalFestivalData *data, const gchar *system_dir, const gchar *user_dir)
{
    data->system_dir = g_strdup (system_dir);
    data->user_dir = g_strdup (user_dir);

    ensure_user_dir (data);
    load_all (data);
    start_monitor (data, data->system_dir, &data->sys_mon);
    start_monitor (data, data->user_dir, &data->user_mon);
}

static gchar *
default_system_dir (void)
{
    /* 编译期安装前缀下的 festivals 目录（meson 注入 FESTIVAL_DATADIR）；
     * CAL_FESTIVAL_SYSTEM_DIR 为测试接缝（阶段 9）：离屏测试把数据目录
     * 指向源码树，不依赖 meson install */
    const gchar *override = g_getenv ("CAL_FESTIVAL_SYSTEM_DIR");

    if (override != NULL && *override != '\0')
        return g_strdup (override);
    return g_strdup (FESTIVAL_DATADIR);
}

static gchar *
default_user_dir (void)
{
    /* 手工编辑的节日数据属配置，归 XDG 配置目录；末层 festivals 与
     * 内置数据目录同名。目录名随 2026-11-20 改名（xfce4-starcal-plugin）；
     * 零旧目录兼容（用户定夺）：改名前目录不自动迁移，用户手动移动。
     * CAL_FESTIVAL_USER_DIR 为测试接缝（阶段 9）：离屏测试用它指向
     * 预填了扩展数据的临时目录，模拟"用户已安装扩展节日数据" */
    const gchar *override = g_getenv ("CAL_FESTIVAL_USER_DIR");

    if (override != NULL && *override != '\0')
        return g_strdup (override);
    return g_build_filename (g_get_user_config_dir (),
                             "xfce4-starcal-plugin", "festivals", NULL);
}

CalFestivalData *
cal_festival_data_new (void)
{
    CalFestivalData *data = g_object_new (CAL_TYPE_FESTIVAL_DATA, NULL);
    gchar *sys_dir = default_system_dir ();
    gchar *usr_dir = default_user_dir ();

    init_common (data, sys_dir, usr_dir);
    g_free (sys_dir);
    g_free (usr_dir);
    return data;
}

CalFestivalData *
cal_festival_data_new_for_dir (const gchar *system_dir,
                               const gchar *user_dir)
{
    CalFestivalData *data = g_object_new (CAL_TYPE_FESTIVAL_DATA, NULL);

    init_common (data, system_dir, user_dir);
    return data;
}

void
cal_festival_data_reload (CalFestivalData *data)
{
    g_return_if_fail (CAL_IS_FESTIVAL_DATA (data));

    load_all (data);
    g_signal_emit (data, signals[SIGNAL_RELOADED], 0);
}

CalFestivalData *
cal_festival_data_get_default (void)
{
    static CalFestivalData *instance = NULL;

    if (instance == NULL)
        instance = cal_festival_data_new ();
    return instance;
}

/* ── 查询 API ─────────────────────────────────────────────────── */

void
cal_festival_category_free (CalFestivalCategory *cat)
{
    if (cat == NULL)
        return;
    g_free (cat->type_id);
    g_free (cat->display_name);
    g_slice_free (CalFestivalCategory, cat);
}

gboolean
cal_festival_data_has_custom (CalFestivalData *data)
{
    g_return_val_if_fail (CAL_IS_FESTIVAL_DATA (data), FALSE);
    return data->has_custom;
}

void
cal_festival_data_add_calendar (CalFestivalData       *data,
                                const gchar           *calendar_id,
                                CalFestivalCalConvert  convert)
{
    guint i;

    g_return_if_fail (CAL_IS_FESTIVAL_DATA (data));
    g_return_if_fail (calendar_id != NULL);

    /* 同 id 重复注册：更新换算函数（幂等）。convert = NULL 表示注册但
     * 当前不可用（如 ICU 探测降级）——条目静默跳过 */
    for (i = 0; i < data->available->len; i += 2)
    {
        const gchar *id = g_ptr_array_index (data->available, i);

        if (g_strcmp0 (id, calendar_id) == 0)
        {
            g_ptr_array_index (data->available, i + 1) = (gpointer) convert;
            return;
        }
    }
    g_ptr_array_add (data->available, (gpointer) calendar_id);
    g_ptr_array_add (data->available, (gpointer) convert);
}

static CalFestivalCalConvert
calendar_lookup_converter (CalFestivalData *data, const gchar *calendar_id)
{
    guint i;

    for (i = 0; i + 1 < data->available->len; i += 2)
    {
        const gchar *id = g_ptr_array_index (data->available, i);

        if (g_strcmp0 (id, calendar_id) == 0)
            return g_ptr_array_index (data->available, i + 1);
    }
    return NULL;
}

/* gregorian/lunar 内置注册（convert 字段即内置换算） */
static gboolean
builtin_lunar_convert (GDateTime *day, CalTradDate *out)
{
    CalTradBackend *lunar = (CalTradBackend *) cal_trad_backend_chinese_lunar ();

    return lunar->convert (lunar, day, out);
}

/* 日期模式：基准日（可含区间）按 count 偏移后与被测日比较 */
static gboolean
match_gregorian (const CalFestivalItem *item, GDateTime *day)
{
    gint y, m, d;
    gint base_year;
    gint32 day_jd, base_jd, end_jd;
    GDate *tmp;

    g_date_time_get_ymd (day, &y, &m, &d);
    if (item->year > 0 && item->year != y)
        return FALSE;

    tmp = g_date_new_dmy ((GDateDay) d, (GDateMonth) m, (GDateYear) y);
    day_jd = g_date_get_julian (tmp);
    g_date_free (tmp);

    base_year = (item->year > 0) ? item->year : y;
    tmp = g_date_new_dmy ((GDateDay) item->day, (GDateMonth) item->month,
                          (GDateYear) base_year);
    base_jd = g_date_get_julian (tmp) + item->count;
    g_date_free (tmp);

    if (item->has_range)
    {
        tmp = g_date_new_dmy ((GDateDay) item->end_day,
                              (GDateMonth) item->end_month,
                              (GDateYear) base_year);
        end_jd = g_date_get_julian (tmp) + item->count;
        g_date_free (tmp);
        return day_jd >= base_jd && day_jd <= end_jd;
    }
    return day_jd == base_jd;
}

/* 历法换算模式（lunar 与已注册的 icu:* 等通用）：被测日按 count 公历偏移
 * 后换算再比较（除夕 = 正月初一 count=-1，对闰腊月/大小月天然正确） */
static gboolean
match_by_converter (const CalFestivalItem *item, GDateTime *day,
                    CalFestivalCalConvert convert)
{
    GDateTime *shifted;
    CalTradDate ld = { 0, };
    gboolean ok;

    if (item->year > 0)
    {
        gint y = g_date_time_get_year (day);

        if (item->year != y)
            return FALSE;
    }

    /* 生效日 = 基准日 + count → 被测日命中 ⟺ 换算(被测日 − count) 等于基准 */
    shifted = g_date_time_add_days (day, -item->count);
    ok = convert (shifted, &ld);
    g_date_time_unref (shifted);
    if (!ok)
        return FALSE;                       /* 换算失败/超范围：静默不命中 */

    if (ld.leap_month != item->leap)
        return FALSE;

    if (item->has_range)
    {
        gint base = item->month * 100 + item->day;
        gint end = item->end_month * 100 + item->end_day;
        gint cur = ld.month * 100 + ld.day;

        return cur >= base && cur <= end;   /* 同历年内的月日序列比较 */
    }
    return ld.month == item->month && ld.day == item->day;
}

/* 星期模式：某月第 N 个星期几（count 缺省 0 = 每次；负 = 倒数第 N 个） */
static gboolean
match_weekday (const CalFestivalItem *item, GDateTime *day)
{
    gint y, m, d;
    gint dow;
    gint k = 0, total = 0, i;

    g_date_time_get_ymd (day, &y, &m, &d);
    if (item->year > 0 && item->year != y)
        return FALSE;
    if (m != item->month)
        return FALSE;

    dow = g_date_time_get_day_of_week (day) % 7;    /* 1..7(周一..周日) → 0=周日..6=周六 */
    if (dow != item->weekday)
        return FALSE;

    for (i = 1; i <= 31; i++)
    {
        GDate *tmp = g_date_new_dmy ((GDateDay) i, (GDateMonth) m, (GDateYear) y);

        if (!g_date_valid (tmp))
        {
            g_date_free (tmp);
            break;
        }
        if ((gint) g_date_get_weekday (tmp) % 7 == item->weekday)
        {
            total++;
            if (i <= d)
                k++;
        }
        g_date_free (tmp);
    }

    if (item->count == 0)
        return TRUE;
    if (item->count > 0)
        return k == item->count;
    return k == total + item->count + 1;            /* 倒数第 N 个 */
}

static gboolean
item_matches_day (CalFestivalData      *data,
                  const CalFestivalItem *item,
                  GDateTime            *day)
{
    CalFestivalCalConvert convert = NULL;

    switch (item->calendar)
    {
        case CAL_FESTIVAL_CAL_GREGORIAN:
            return item->has_weekday ? match_weekday (item, day)
                                     : match_gregorian (item, day);
        case CAL_FESTIVAL_CAL_LUNAR:
            convert = calendar_lookup_converter (data, "lunar");
            break;
        case CAL_FESTIVAL_CAL_ICU:
            {
                gchar *id = g_strconcat ("icu:", item->icu_calendar, NULL);

                convert = calendar_lookup_converter (data, id);
                g_free (id);
            }
            break;
        default:
            return FALSE;
    }

    if (convert == NULL)
        return FALSE;                       /* 未注册历法条目静默跳过 */
    return match_by_converter (item, day, convert);
}

static gboolean
category_enabled (const gchar *const *enabled_order, const gchar *type_id)
{
    gsize i;

    if (enabled_order == NULL)
        return FALSE;                       /* 由调用方决定缺省行为 */
    for (i = 0; enabled_order[i] != NULL; i++)
    {
        if (g_strcmp0 (enabled_order[i], type_id) == 0)
            return TRUE;
    }
    return FALSE;
}

GPtrArray *
cal_festival_data_get_hits (CalFestivalData    *data,
                            GDateTime          *day,
                            const gchar *const *enabled_order)
{
    GPtrArray *hits = g_ptr_array_new ();
    guint i;

    g_return_val_if_fail (CAL_IS_FESTIVAL_DATA (data), hits);
    g_return_val_if_fail (day != NULL, hits);

    for (i = 0; i < data->items->len; i++)
    {
        CalFestivalItem *item = g_ptr_array_index (data->items, i);

        /* custom 条目恒参与不受列表约束（既有契约：个人数据始终显示，
         * 测试锚定 test_priority_and_resolve）；列表启停仅约束类别。
         * NULL = 无 store（离屏测试/无过滤路径）→ 全部放行 */
        if (item->is_custom)
        {
            if (item_matches_day (data, item, day))
                g_ptr_array_add (hits, item);
            continue;
        }

        /* 阶段 9 批次 C：非 NULL 启用集（含空集 = 显式全部停用）严格
         * 过滤——未列出的类别 = 停用（新发现的用户目录来源类别默认
         * 停用即由此表达） */
        if (enabled_order != NULL &&
            !category_enabled (enabled_order, item->type_id))
            continue;

        if (item_matches_day (data, item, day))
            g_ptr_array_add (hits, item);
    }

    /* 按启用顺序排序（稳定：custom 源链优先，其余按 enabled_order 类别序、
     * 同类别保持注册序）——festival-info 的展示序与详情"最优命中"都依赖它；
     * NULL/空顺序 = 注册默认序（custom 已在收集时居前） */
    if (enabled_order != NULL && enabled_order[0] != NULL && hits->len > 1)
    {
        GPtrArray *ordered = g_ptr_array_sized_new (hits->len);
        guint j;

        for (i = 0; i < hits->len; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);

            if (item->is_custom)
                g_ptr_array_add (ordered, item);
        }
        for (j = 0; enabled_order[j] != NULL; j++)
            for (i = 0; i < hits->len; i++)
            {
                CalFestivalItem *item = g_ptr_array_index (hits, i);

                if (!item->is_custom &&
                    g_strcmp0 (item->type_id, enabled_order[j]) == 0)
                    g_ptr_array_add (ordered, item);
            }
        g_ptr_array_unref (hits);
        hits = ordered;
    }
    return hits;
}

gchar *
cal_festival_data_resolve_day_text (CalFestivalData      *data,
                                    GDateTime            *day,
                                    const gchar *const   *enabled_order,
                                    const CalTradBackend *fallback_backend)
{
    GPtrArray *hits;
    gchar *text = NULL;

    g_return_val_if_fail (CAL_IS_FESTIVAL_DATA (data), NULL);
    g_return_val_if_fail (day != NULL, NULL);

    hits = cal_festival_data_get_hits (data, day, enabled_order);
    if (hits->len > 0)
    {
        CalFestivalItem *first = g_ptr_array_index (hits, 0);

        /* 副行 = 条目简称（无 sname 键已在加载期回退 name，§3.15） */
        text = g_strdup (first->sname);
    }
    g_ptr_array_unref (hits);

    /* 农历日名兜底（未启用传统历法时 fallback_backend 为 NULL） */
    if (text == NULL && fallback_backend != NULL)
    {
        CalTradDate ld = { 0, };

        if (fallback_backend->convert (fallback_backend, day, &ld))
            text = fallback_backend->format_day (fallback_backend, &ld);
    }
    return text;
}

/* 条件组链标记查找：自 from 起找首个 "%<kind>" token（"%%" 转义跳过），
 * 返回 token 起点或 NULL */
static const gchar *
festival_format_find_token (const gchar *from, gchar kind)
{
    const gchar *p;

    for (p = from; p[0] != '\0'; p++)
    {
        if (p[0] == '%' && p[1] == '%')
        {
            p++;                        /* "%%" = 字面百分号，跳过 */
            continue;
        }
        if (p[0] == '%' && p[1] == kind)
            return p;
    }
    return NULL;
}

/* 平面标签展开（[start, end) 区间）：%F = 类别显示名（locale 已解析）、
 * %N = 节日名称（locale 已解析，文件无对应语言键时解析层回退默认值）、
 * %S = 节日简称（加载期缺省回退 name，恒非空——2026-11-21 用户定夺：
 * 简称/名称拆为两标签）、%T = 节日时间（无时刻 = 空；有时刻固定
 * HH:MM[:SS]，"如没有秒则不显示"——本体无括号无前导空格，显隐由
 * %l/%r 条件组控制）、%O = 旧历书日期 MM-DD（如 05-21；无注记 =
 * 空）；
 * 未知标签原样保留（含 %L/%l/%r——不支持嵌套条件组），%% = 字面百分号 */
static void
festival_format_expand_flat (GString                *out,
                             const gchar            *start,
                             const gchar            *end,
                             const gchar            *category,
                             const CalFestivalItem *item)
{
    const gchar *p;

    for (p = start; p < end; p++)
    {
        gchar tag;

        if (*p != '%')
        {
            g_string_append_c (out, *p);
            continue;
        }
        if (p + 1 >= end)
        {
            g_string_append_c (out, '%');   /* 区间尾部孤立 % */
            break;
        }
        tag = *(p + 1);
        if (tag == '%')
        {
            g_string_append_c (out, '%');   /* "%%" = 字面百分号 */
            p++;
            continue;
        }
        switch (tag)
        {
        case 'F':
            g_string_append (out, category);
            break;
        case 'N':
            g_string_append (out, item->name);
            break;
        case 'S':
            g_string_append (out, item->sname);
            break;
        case 'T':
            if (item->has_time)
            {
                if (item->has_second)
                    g_string_append_printf (out, "%02d:%02d:%02d",
                                            item->hour, item->minute,
                                            item->second);
                else
                    g_string_append_printf (out, "%02d:%02d",
                                            item->hour, item->minute);
            }
            break;
        case 'O':
            if (item->has_old_date)
                g_string_append_printf (out, "%02d-%02d",
                                        item->old_month, item->old_day);
            break;
        default:
            g_string_append_c (out, '%');
            g_string_append_c (out, tag);
            break;
        }
        p++;                                /* 消费标签字符 */
    }
}

/* 节日信息单行格式化（2026-11-21 节日格式实装 + 裸标记条件组改版，
 * design.md §3.21）：条件组 = 四标记链 %l→%l→%r→%r（顺序配对：自 %l
 * 起找其后首个 %l，再找其后首个 %r，再找其后首个 %r，四者齐备才是
 * 完整一组，其后重新配对）——%l①与%l②之间 = 段1（原样展示不解析）、
 * %l②与%r①之间 = 段2（标签展开：放 %T/%O 等）、
 * %r①与%r②之间 = 段3（原样展示不解析）；段2 展开非空 → 段1+段2+
 * 段3 按位全显（标记本身不显示），空 → 整组不显示。裸标记使段1/段3
 * 可含任意字符（含括号）。配对失败/未知标签由设置界面校验报错
 * （红框+tooltip）并经 store 生效 getter 回退默认格式；渲染防御性
 * 原样保留。默认格式 = "%F・%N%l [%l%T%r]%r%l（旧历书 %l%O%r）%r"
 * （原固定形态 + 旧历书日期条件附注）。返回值调用方 g_free。 */
gchar *
cal_festival_data_format_line (const gchar           *category,
                               const CalFestivalItem *item,
                               const gchar           *fmt)
{
    GString *out = g_string_new (NULL);
    const gchar *p = fmt;

    g_return_val_if_fail (category != NULL, NULL);
    g_return_val_if_fail (item != NULL, NULL);
    g_return_val_if_fail (fmt != NULL, NULL);

    while (*p != '\0')
    {
        if (p[0] == '%' && p[1] == 'l')
        {
            /* 条件组链 %l→%l→%r→%r：段1 原样 / 段2 展开 / 段3 原样 */
            const gchar *l2 = festival_format_find_token (p + 2, 'l');
            const gchar *r1, *r2;
            GString *seg2;

            if (l2 == NULL ||
                (r1 = festival_format_find_token (l2 + 2, 'r')) == NULL ||
                (r2 = festival_format_find_token (r1 + 2, 'r')) == NULL)
            {
                g_string_append (out, p);   /* 配对失败：防御性原样保留 */
                break;
            }
            /* 段2 展开非空 → 段1+段2+段3 按位全显；空 → 整组不显示 */
            seg2 = g_string_new (NULL);
            festival_format_expand_flat (seg2, l2 + 2, r1, category, item);
            if (seg2->len > 0)
            {
                g_string_append_len (out, p + 2, l2 - (p + 2));
                g_string_append_len (out, seg2->str, seg2->len);
                g_string_append_len (out, r1 + 2, r2 - (r1 + 2));
            }
            g_string_free (seg2, TRUE);
            p = r2 + 2;
            continue;
        }
        if (p[0] == '%' && p[1] == 'r')
        {
            g_string_append (out, p);       /* 未配对 %r：防御性原样保留 */
            break;
        }
        {
            gchar tag;

            if (*p != '%')
            {
                g_string_append_c (out, *p);
                p++;
                continue;
            }
            tag = *(p + 1);
            if (tag == '\0')
            {
                g_string_append_c (out, '%');   /* 尾部孤立 % */
                break;
            }
            if (tag == '%')
            {
                g_string_append_c (out, '%');   /* "%%" = 字面百分号 */
                p += 2;
                continue;
            }
            switch (tag)
            {
            case 'F':
                g_string_append (out, category);
                break;
            case 'N':
                g_string_append (out, item->name);
                break;
            case 'S':
                g_string_append (out, item->sname);
                break;
            case 'T':
                if (item->has_time)
                {
                    if (item->has_second)
                        g_string_append_printf (out, "%02d:%02d:%02d",
                                                item->hour, item->minute,
                                                item->second);
                    else
                        g_string_append_printf (out, "%02d:%02d",
                                                item->hour, item->minute);
                }
                break;
            case 'O':
                if (item->has_old_date)
                    g_string_append_printf (out, "%02d-%02d",
                                            item->old_month, item->old_day);
                break;
            default:
                g_string_append_c (out, '%');
                g_string_append_c (out, tag);
                break;
            }
            p += 2;
        }
    }
    return g_string_free (out, FALSE);
}
GPtrArray *
cal_festival_data_get_categories (CalFestivalData *data)
{
    GPtrArray *out;
    guint i;

    g_return_val_if_fail (CAL_IS_FESTIVAL_DATA (data), NULL);

    out = g_ptr_array_new_with_free_func ((GDestroyNotify) cal_festival_category_free);
    for (i = 0; i < data->categories->len; i++)
    {
        CalFestivalCategory *cat = g_ptr_array_index (data->categories, i);
        CalFestivalCategory *copy = g_slice_new0 (CalFestivalCategory);

        copy->type_id = g_strdup (cat->type_id);
        copy->display_name = g_strdup (cat->display_name);
        copy->desc = g_strdup (cat->desc);
        g_ptr_array_add (out, copy);
    }
    return out;
}
