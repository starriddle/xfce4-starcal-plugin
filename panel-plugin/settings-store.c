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
    gchar **worldclock_entries; /* 世界时间城市列表（STRV，元素"名称|时区"；
                                 * 恒非 NULL——空列表 = {NULL}） */
    gint worldclock_per_row;    /* 每行城市数 1|2 */
    guint in_xfconf_sync;       /* xfconf→GObject 回填中（抑制 notify 回写） */
    gulong wc_entries_channel_handler;  /* channel property-changed（外部变化） */
    gulong wc_entries_notify_handler;   /* 本对象 notify（写回 xfconf） */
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
    N_PROPS
};

static GParamSpec *cal_settings_store_props[N_PROPS] = { NULL, };

G_DEFINE_TYPE (CalSettingsStore, cal_settings_store, G_TYPE_OBJECT)

/* ── 世界时间条目手动同步（批次 H） ──────────────────────────────
 * xfconf_g_property_bind 对 G_TYPE_STRV 的 GObject→xfconf 方向静默失败
 * （写入变成空数组、重载即丢，批次 H 实测）——标量属性仍走 bind，
 * STRV 改 get/set_string_list + 双向信号手动同步，防回写环用计数器 */

/* xfconf 现值 → GObject 属性（in_xfconf_sync 抑制 notify 回写） */
static void
wc_store_apply_from_xfconf (CalSettingsStore *store)
{
    gchar **list = xfconf_channel_get_string_list (
        store->channel, XFCONF_PROP_WORLDCLOCK_ENTRIES);

    store->in_xfconf_sync++;
    g_object_set (store, "worldclock-entries",
                  (const gchar * const *) list, NULL);
    store->in_xfconf_sync--;
    g_strfreev (list);
}

/* xfconf 外部变化（xfconf-query/其他进程）→ 回填 */
static void
wc_on_channel_entries_changed (XfconfChannel *channel,
                               const gchar *property,
                               const GValue *value,
                               CalSettingsStore *store)
{
    (void) channel;
    (void) property;
    (void) value;
    wc_store_apply_from_xfconf (store);
}

/* 本对象属性变化（UI 写入）→ 写回 xfconf */
static void
wc_on_entries_notify (GObject *object, GParamSpec *pspec,
                      CalSettingsStore *store)
{
    (void) object;
    (void) pspec;
    if (store->in_xfconf_sync > 0)
        return;
    xfconf_channel_set_string_list (store->channel,
                                    XFCONF_PROP_WORLDCLOCK_ENTRIES,
                                    (const gchar * const *)
                                        store->worldclock_entries);
}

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
    if (store->wc_entries_channel_handler != 0)
        g_signal_handler_disconnect (store->channel,
                                     store->wc_entries_channel_handler);
    if (store->wc_entries_notify_handler != 0)
        g_signal_handler_disconnect (store,
                                     store->wc_entries_notify_handler);
    g_clear_pointer (&store->worldclock_entries, g_strfreev);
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
            g_value_set_boxed (value, store->worldclock_entries);
            break;

        case PROP_WORLDCLOCK_PER_ROW:
            g_value_set_int (value, store->worldclock_per_row);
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
            /* NULL 归一为空列表：保证 getter 非 NULL，且 xfconf 侧始终
             * 写入合法的空字符串数组而非空值 */
            g_strfreev (store->worldclock_entries);
            if (g_value_get_boxed (value) != NULL)
                store->worldclock_entries = g_value_dup_boxed (value);
            else
                store->worldclock_entries = g_new0 (gchar *, 1);
            break;

        case PROP_WORLDCLOCK_PER_ROW:
            store->worldclock_per_row = g_value_get_int (value);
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
        g_param_spec_boxed ("worldclock-entries", NULL, NULL, G_TYPE_STRV,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WORLDCLOCK_PER_ROW] =
        g_param_spec_int ("worldclock-per-row", NULL, NULL, 1, 2, 1,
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
    store->worldclock_entries = g_new0 (gchar *, 1);
    store->worldclock_per_row = 1;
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
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WORLDCLOCK_PER_ROW,
                            G_TYPE_INT, G_OBJECT (store), "worldclock-per-row");

    /* 世界时间条目：手动同步（不走 bind，见文件头批次 H 注记）。
     * 构造期先直接回填字段（不经 notify，避免空默认写回覆盖现值） */
    if (xfconf_channel_has_property (store->channel,
                                     XFCONF_PROP_WORLDCLOCK_ENTRIES))
    {
        gchar **list = xfconf_channel_get_string_list (
            store->channel, XFCONF_PROP_WORLDCLOCK_ENTRIES);

        g_strfreev (store->worldclock_entries);
        store->worldclock_entries =
            (list != NULL) ? list : g_new0 (gchar *, 1);
    }
    store->wc_entries_channel_handler =
        g_signal_connect (store->channel,
                          "property-changed::" XFCONF_PROP_WORLDCLOCK_ENTRIES,
                          G_CALLBACK (wc_on_channel_entries_changed), store);
    store->wc_entries_notify_handler =
        g_signal_connect (store, "notify::worldclock-entries",
                          G_CALLBACK (wc_on_entries_notify), store);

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

const gchar * const *
cal_settings_store_get_worldclock_entries (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return (const gchar * const *) store->worldclock_entries;
}

void
cal_settings_store_set_worldclock_entries (CalSettingsStore    *store,
                                           const gchar * const *entries)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "worldclock-entries", entries, NULL);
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
