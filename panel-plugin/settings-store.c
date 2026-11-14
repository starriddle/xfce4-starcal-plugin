/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/settings-store.c - 设置模型实现
 */

#include "settings-store.h"

#include <xfconf/xfconf.h>

/* xfconf 属性名（相对实例 property base） */
#define XFCONF_PROP_FORMAT          "/format"
#define XFCONF_PROP_TOOLTIP_ENABLED "/tooltip-enabled"
#define XFCONF_PROP_TOOLTIP_FORMAT  "/tooltip-format"
#define XFCONF_PROP_TRADITIONAL_CALENDAR "/traditional-calendar"
#define XFCONF_PROP_WEEK_START      "/week-start"
#define XFCONF_PROP_DAY_TEXT_PRIORITY "/day-text-priority"
#define XFCONF_PROP_POPUP_LAYOUT    "/popup-layout"
#define XFCONF_PROP_PANED_POSITION  "/paned-position"
#define XFCONF_PROP_MONTH_LABEL_FORMAT "/month-label-format"
#define XFCONF_PROP_WORLDCLOCK_ENTRIES "/worldclock-entries"
#define XFCONF_PROP_WORLDCLOCK_PER_ROW "/worldclock-per-row"
#define XFCONF_PROP_TRADITIONAL_ENABLED "/traditional-enabled"
#define XFCONF_PROP_FONT               "/font"
#define XFCONF_PROP_FONT_ENABLED       "/font-enabled"

static const gchar *DEFAULT_FORMAT = "%H:%M";
static const gchar *DEFAULT_TOOLTIP_FORMAT = "%Y-%m-%d %A %H:%M:%S";

struct _CalSettingsStore
{
    GObject __parent__;

    XfconfChannel *channel;
    gchar *format;
    gboolean tooltip_enabled;
    gchar *tooltip_format;
    gchar *traditional_calendar;
    gint week_start;
    gchar *day_text_priority;
    gchar *popup_layout;
    gint paned_position;
    gchar *month_label_format;  /* 月历年月标签格式（空=locale %B %Y） */
    gchar *worldclock_entries;  /* 世界时间城市列表持久化串（批次 J 起为
                                 * 单字符串：元素"名称|时区"以 \x1f 分隔，
                                 * 空 = 未添加；字符串数组路径触发 xfconfd
                                 * "Got G_TYPE_STRV" 缺陷已弃用） */
    gint worldclock_per_row;    /* 每行城市数 1|2 */
    gboolean traditional_enabled;       /* 阶段 6 U-1：传统历法启用开关 */
    gboolean font_enabled;              /* 阶段 6 U-1 验收反馈：自定义字体启用 */
    gchar *font;                /* 自定义字体（Pango 描述串） */
};

enum
{
    PROP_0,
    PROP_FORMAT,
    PROP_TOOLTIP_ENABLED,
    PROP_TOOLTIP_FORMAT,
    PROP_TRADITIONAL_CALENDAR,
    PROP_WEEK_START,
    PROP_DAY_TEXT_PRIORITY,
    PROP_POPUP_LAYOUT,
    PROP_PANED_POSITION,
    PROP_MONTH_LABEL_FORMAT,
    PROP_WORLDCLOCK_ENTRIES,
    PROP_WORLDCLOCK_PER_ROW,
    PROP_TRADITIONAL_ENABLED,
    PROP_FONT,
    PROP_FONT_ENABLED,
    N_PROPS
};

static GParamSpec *cal_settings_store_props[N_PROPS] = { NULL, };

G_DEFINE_TYPE (CalSettingsStore, cal_settings_store, G_TYPE_OBJECT)

static void
cal_settings_store_finalize (GObject *object)
{
    CalSettingsStore *store = CAL_SETTINGS_STORE (object);

    g_clear_pointer (&store->month_label_format, g_free);
    g_clear_pointer (&store->format, g_free);
    g_clear_pointer (&store->tooltip_format, g_free);
    g_clear_pointer (&store->traditional_calendar, g_free);
    g_clear_pointer (&store->day_text_priority, g_free);
    g_clear_pointer (&store->popup_layout, g_free);
    g_clear_pointer (&store->worldclock_entries, g_free);
    g_clear_pointer (&store->font, g_free);
    g_clear_object (&store->channel);

    G_OBJECT_CLASS (cal_settings_store_parent_class)->finalize (object);
}

static void
cal_settings_store_get_property (GObject *object,
                                 guint prop_id,
                                 GValue *value,
                                 GParamSpec *pspec)
{
    CalSettingsStore *store = CAL_SETTINGS_STORE (object);

    switch (prop_id)
    {
        case PROP_FORMAT:
            g_value_set_string (value, store->format);
            break;

        case PROP_TOOLTIP_ENABLED:
            g_value_set_boolean (value, store->tooltip_enabled);
            break;

        case PROP_TOOLTIP_FORMAT:
            g_value_set_string (value, store->tooltip_format);
            break;

        case PROP_TRADITIONAL_CALENDAR:
            g_value_set_string (value, store->traditional_calendar);
            break;

        case PROP_WEEK_START:
            g_value_set_int (value, store->week_start);
            break;

        case PROP_DAY_TEXT_PRIORITY:
            g_value_set_string (value, store->day_text_priority);
            break;

        case PROP_POPUP_LAYOUT:
            g_value_set_string (value, store->popup_layout);
            break;

        case PROP_PANED_POSITION:
            g_value_set_int (value, store->paned_position);
            break;

        case PROP_MONTH_LABEL_FORMAT:
            g_value_set_string (value, store->month_label_format);
            break;

        case PROP_WORLDCLOCK_ENTRIES:
            g_value_set_string (value, store->worldclock_entries);
            break;

        case PROP_WORLDCLOCK_PER_ROW:
            g_value_set_int (value, store->worldclock_per_row);
            break;

        case PROP_TRADITIONAL_ENABLED:
            g_value_set_boolean (value, store->traditional_enabled);
            break;

        case PROP_FONT:
            g_value_set_string (value, store->font);
            break;

        case PROP_FONT_ENABLED:
            g_value_set_boolean (value, store->font_enabled);
            break;

        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
            break;
    }
}

static void
cal_settings_store_set_property (GObject *object,
                                 guint prop_id,
                                 const GValue *value,
                                 GParamSpec *pspec)
{
    CalSettingsStore *store = CAL_SETTINGS_STORE (object);

    switch (prop_id)
    {
        case PROP_FORMAT:
            g_free (store->format);
            store->format = g_value_dup_string (value);
            break;

        case PROP_TOOLTIP_ENABLED:
            store->tooltip_enabled = g_value_get_boolean (value);
            break;

        case PROP_TOOLTIP_FORMAT:
            g_free (store->tooltip_format);
            store->tooltip_format = g_value_dup_string (value);
            break;

        case PROP_TRADITIONAL_CALENDAR:
            g_free (store->traditional_calendar);
            store->traditional_calendar = g_value_dup_string (value);
            break;

        case PROP_WEEK_START:
            store->week_start = g_value_get_int (value);
            break;

        case PROP_DAY_TEXT_PRIORITY:
            g_free (store->day_text_priority);
            store->day_text_priority = g_value_dup_string (value);
            break;

        case PROP_POPUP_LAYOUT:
            g_free (store->popup_layout);
            store->popup_layout = g_value_dup_string (value);
            break;

        case PROP_PANED_POSITION:
            store->paned_position = g_value_get_int (value);
            break;

        case PROP_MONTH_LABEL_FORMAT:
            g_clear_pointer (&store->month_label_format, g_free);
            store->month_label_format = g_value_dup_string (value);
            break;

        case PROP_WORLDCLOCK_ENTRIES:
            g_clear_pointer (&store->worldclock_entries, g_free);
            store->worldclock_entries = g_value_dup_string (value);
            if (store->worldclock_entries == NULL)
                store->worldclock_entries = g_strdup ("");
            break;

        case PROP_WORLDCLOCK_PER_ROW:
            store->worldclock_per_row = g_value_get_int (value);
            break;

        case PROP_TRADITIONAL_ENABLED:
            store->traditional_enabled = g_value_get_boolean (value);
            break;

        case PROP_FONT:
            g_clear_pointer (&store->font, g_free);
            store->font = g_value_dup_string (value);
            break;

        case PROP_FONT_ENABLED:
            store->font_enabled = g_value_get_boolean (value);
            break;

        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
            break;
    }
}

static void
cal_settings_store_class_init (CalSettingsStoreClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->finalize = cal_settings_store_finalize;
    object_class->get_property = cal_settings_store_get_property;
    object_class->set_property = cal_settings_store_set_property;

    cal_settings_store_props[PROP_FORMAT] =
        g_param_spec_string ("format", NULL, NULL, DEFAULT_FORMAT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TOOLTIP_ENABLED] =
        g_param_spec_boolean ("tooltip-enabled", NULL, NULL, TRUE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TOOLTIP_FORMAT] =
        g_param_spec_string ("tooltip-format", NULL, NULL, DEFAULT_TOOLTIP_FORMAT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TRADITIONAL_CALENDAR] =
        g_param_spec_string ("traditional-calendar", NULL, NULL, "none",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WEEK_START] =
        g_param_spec_int ("week-start", NULL, NULL, 0, 6, 0,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_DAY_TEXT_PRIORITY] =
        g_param_spec_string ("day-text-priority", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_POPUP_LAYOUT] =
        g_param_spec_string ("popup-layout", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_PANED_POSITION] =
        g_param_spec_int ("paned-position", NULL, NULL, -1, G_MAXINT, -1,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_MONTH_LABEL_FORMAT] =
        g_param_spec_string ("month-label-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WORLDCLOCK_ENTRIES] =
        g_param_spec_string ("worldclock-entries", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WORLDCLOCK_PER_ROW] =
        g_param_spec_int ("worldclock-per-row", NULL, NULL, 1, 2, 1,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TRADITIONAL_ENABLED] =
        g_param_spec_boolean ("traditional-enabled", NULL, NULL, FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_FONT] =
        g_param_spec_string ("font", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_FONT_ENABLED] =
        g_param_spec_boolean ("font-enabled", NULL, NULL, FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties (object_class, N_PROPS, cal_settings_store_props);
}

static void
cal_settings_store_init (CalSettingsStore *store)
{
    /* g_object_new 不会自动应用参数默认值，字段须在此初始化；
     * xfconf_g_property_bind 随后用 xfconf 现值覆盖（若有） */
    store->format = g_strdup (DEFAULT_FORMAT);
    store->tooltip_format = g_strdup (DEFAULT_TOOLTIP_FORMAT);
    store->tooltip_enabled = TRUE;
    store->traditional_calendar = g_strdup ("none");
    store->week_start = 0;
    store->day_text_priority = g_strdup ("");
    store->popup_layout = g_strdup ("");
    store->paned_position = -1;
    store->month_label_format = g_strdup ("");
    store->worldclock_entries = g_strdup ("");
    store->worldclock_per_row = 1;
    store->traditional_enabled = FALSE;
    store->font_enabled = FALSE;
    store->font = g_strdup ("");
}

CalSettingsStore *
cal_settings_store_new (XfcePanelPlugin *plugin)
{
    CalSettingsStore *store;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);

    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);

    /* 2026-11-08 迁移（design.md §3.7）：面板标准频道 xfce4-panel + property
     * base——面板移除插件时递归 reset 该子树（含字符串数组）并删 rc 文件，
     * 实例配置自动清除、重新添加即默认设置 */
    store->channel = xfconf_channel_new_with_property_base ("xfce4-panel",
                                                            xfce_panel_plugin_get_property_base (plugin));

    /* 旧专属频道一次性清空（批次 F 验收反馈"旧频道数据还在"）：该频道
     * 仅本插件使用、设计为不迁移（重新自定义），残留键属垃圾——递归
     * reset 全部清除；此后每次构造均为无键 no-op */
    {
        XfconfChannel *legacy = xfconf_channel_get ("xfce4-calendar-plugin");
        GHashTable *props = xfconf_channel_get_properties (legacy, "/");

        if (props != NULL && g_hash_table_size (props) > 0)
        {
            g_message ("清理旧频道 xfce4-calendar-plugin 的全部残留配置");
            xfconf_channel_reset_property (legacy, "/", TRUE);
        }
        if (props != NULL)
            g_hash_table_unref (props);
    }

    /* 双向绑定：bind 时将 xfconf 现值写入 GObject 属性（无现值则保持默认），
     * 此后任一侧变化实时同步 */
    xfconf_g_property_bind (store->channel, XFCONF_PROP_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TOOLTIP_ENABLED,
                            G_TYPE_BOOLEAN, G_OBJECT (store), "tooltip-enabled");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TOOLTIP_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "tooltip-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TRADITIONAL_CALENDAR,
                            G_TYPE_STRING, G_OBJECT (store), "traditional-calendar");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WEEK_START,
                            G_TYPE_INT, G_OBJECT (store), "week-start");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_DAY_TEXT_PRIORITY,
                            G_TYPE_STRING, G_OBJECT (store), "day-text-priority");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_POPUP_LAYOUT,
                            G_TYPE_STRING, G_OBJECT (store), "popup-layout");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_PANED_POSITION,
                            G_TYPE_INT, G_OBJECT (store), "paned-position");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_MONTH_LABEL_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "month-label-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WORLDCLOCK_ENTRIES,
                            G_TYPE_STRING, G_OBJECT (store), "worldclock-entries");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WORLDCLOCK_PER_ROW,
                            G_TYPE_INT, G_OBJECT (store), "worldclock-per-row");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TRADITIONAL_ENABLED,
                            G_TYPE_BOOLEAN, G_OBJECT (store),
                            "traditional-enabled");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_FONT,
                            G_TYPE_STRING, G_OBJECT (store), "font");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_FONT_ENABLED,
                            G_TYPE_BOOLEAN, G_OBJECT (store),
                            "font-enabled");

    /* 字体 schema 迁移（阶段 6 验收批 O）：既有自定义字体 → 启用 */
    {
        gchar *stored_font = xfconf_channel_get_string (
            store->channel, XFCONF_PROP_FONT, NULL);

        if (stored_font != NULL && *stored_font != '\0')
            xfconf_channel_set_bool (store->channel,
                                     XFCONF_PROP_FONT_ENABLED, TRUE);
        g_free (stored_font);
    }

    /* 传统历法 schema 迁移（阶段 6 U-1，design.md §3.22）：旧编码
     * traditional-calendar="none"（=关闭且丢选择）拆分为
     * traditional-enabled + 无 "none" 的 traditional-calendar。
     * 迁移规则：旧 "none" → enabled=FALSE + calendar=chinese-lunar；
     * 其他既有值 → enabled=TRUE + calendar=原值 */
    {
        gchar *legacy = xfconf_channel_get_string (
            store->channel, XFCONF_PROP_TRADITIONAL_CALENDAR, NULL);

        if (legacy != NULL && g_strcmp0 (legacy, "none") == 0)
        {
            xfconf_channel_set_string (store->channel,
                                       XFCONF_PROP_TRADITIONAL_CALENDAR,
                                       "chinese-lunar");
            xfconf_channel_set_bool (store->channel,
                                     XFCONF_PROP_TRADITIONAL_ENABLED, FALSE);
        }
        else if (legacy != NULL && *legacy != '\0')
        {
            xfconf_channel_set_bool (store->channel,
                                     XFCONF_PROP_TRADITIONAL_ENABLED, TRUE);
        }
        g_free (legacy);
    }

    return store;
}

const gchar *
cal_settings_store_get_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->format;
}

gboolean
cal_settings_store_get_tooltip_enabled (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), FALSE);
    return store->tooltip_enabled;
}

const gchar *
cal_settings_store_get_tooltip_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->tooltip_format;
}

const gchar *
cal_settings_store_get_traditional_calendar (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->traditional_calendar;
}

void
cal_settings_store_set_traditional_calendar (CalSettingsStore *store,
                                             const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "traditional-calendar", value, NULL);
}

gint
cal_settings_store_get_week_start (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), 0);
    return store->week_start;
}

void
cal_settings_store_set_week_start (CalSettingsStore *store, gint value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "week-start", value, NULL);
}

const gchar *
cal_settings_store_get_day_text_priority (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->day_text_priority;
}

void
cal_settings_store_set_day_text_priority (CalSettingsStore *store,
                                          const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "day-text-priority", value, NULL);
}

gboolean
cal_settings_store_ensure_day_text_priority (CalSettingsStore *store,
                                             const gchar      *initial)
{
    gchar *current;

    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), FALSE);
    g_return_val_if_fail (initial != NULL && *initial != '\0', FALSE);

    /* 键缺失（用户从未配置）与空串（显式全部停用）语义不同，必须以
     * xfconf 键存在性区分——bind 默认值下两者都表现为属性空串 */
    current = xfconf_channel_get_string (store->channel,
                                         XFCONF_PROP_DAY_TEXT_PRIORITY, NULL);
    if (current != NULL)
    {
        g_free (current);
        return FALSE;           /* 键已存在：尊重用户状态，不写入 */
    }
    xfconf_channel_set_string (store->channel,
                               XFCONF_PROP_DAY_TEXT_PRIORITY, initial);
    return TRUE;
}

const gchar *
cal_settings_store_get_popup_layout (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->popup_layout;
}

void
cal_settings_store_set_popup_layout (CalSettingsStore *store,
                                     const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "popup-layout", value, NULL);
}

gint
cal_settings_store_get_paned_position (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), -1);
    return store->paned_position;
}

void
cal_settings_store_set_paned_position (CalSettingsStore *store, gint value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "paned-position", value, NULL);
}

/* 月历年月标签格式（空 = locale 默认 %B %Y；批次 K） */
void
cal_settings_store_set_month_label_format (CalSettingsStore *store,
                                           const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "month-label-format", value != NULL ? value : "", NULL);
}

const gchar *
cal_settings_store_get_month_label_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->month_label_format;
}

/* ── 阶段 4：世界时间（design.md §3.20） ───────────────────────── */

const gchar *
cal_settings_store_get_worldclock_entries (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->worldclock_entries;
}

void
cal_settings_store_set_worldclock_entries (CalSettingsStore *store,
                                           const gchar      *encoded)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "worldclock-entries",
                  encoded != NULL ? encoded : "", NULL);
}

gint
cal_settings_store_get_worldclock_per_row (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), 1);
    return store->worldclock_per_row;
}

void
cal_settings_store_set_worldclock_per_row (CalSettingsStore *store, gint value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "worldclock-per-row", CLAMP (value, 1, 2), NULL);
}

gboolean
cal_settings_store_get_traditional_enabled (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), FALSE);
    return store->traditional_enabled;
}

void
cal_settings_store_set_traditional_enabled (CalSettingsStore *store,
                                            gboolean          value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "traditional-enabled", value, NULL);
}

gboolean
cal_settings_store_get_font_enabled (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), FALSE);
    return store->font_enabled;
}

void
cal_settings_store_set_font_enabled (CalSettingsStore *store, gboolean value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "font-enabled", value, NULL);
}

const gchar *
cal_settings_store_get_font (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->font;
}

void
cal_settings_store_set_font (CalSettingsStore *store, const gchar *font)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "font", font != NULL ? font : "", NULL);
}
