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
#define XFCONF_PROP_POPUP_RADIUS    "/popup-radius"
#define XFCONF_PROP_MONTH_LABEL_FORMAT "/month-label-format"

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
    gint popup_radius;          /* 弹窗圆角内径 px（0=直角，批次 K） */
    gchar *month_label_format;  /* 月历年月标签格式（空=locale %B %Y） */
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
    PROP_POPUP_RADIUS,
    PROP_MONTH_LABEL_FORMAT,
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

        case PROP_POPUP_RADIUS:
            g_value_set_int (value, store->popup_radius);
            break;

        case PROP_MONTH_LABEL_FORMAT:
            g_value_set_string (value, store->month_label_format);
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

        case PROP_POPUP_RADIUS:
            store->popup_radius = g_value_get_int (value);
            break;

        case PROP_MONTH_LABEL_FORMAT:
            g_clear_pointer (&store->month_label_format, g_free);
            store->month_label_format = g_value_dup_string (value);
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
    cal_settings_store_props[PROP_POPUP_RADIUS] =
        g_param_spec_int ("popup-radius", NULL, NULL, 0, 48, 0,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_MONTH_LABEL_FORMAT] =
        g_param_spec_string ("month-label-format", NULL, NULL, "",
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
    store->popup_radius = 0;
    store->month_label_format = g_strdup ("");
}

CalSettingsStore *
cal_settings_store_new (XfcePanelPlugin *plugin)
{
    CalSettingsStore *store;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);

    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);

    store->channel = xfconf_channel_new_with_property_base ("xfce4-calendar-plugin",
                                                            xfce_panel_plugin_get_property_base (plugin));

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
    xfconf_g_property_bind (store->channel, XFCONF_PROP_POPUP_RADIUS,
                            G_TYPE_INT, G_OBJECT (store), "popup-radius");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_MONTH_LABEL_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "month-label-format");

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

/* 弹窗圆角内径（px，0 = 直角；批次 K） */
void
cal_settings_store_set_popup_radius (CalSettingsStore *store, gint value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "popup-radius", value, NULL);
}

gint
cal_settings_store_get_popup_radius (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), 0);
    return store->popup_radius;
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
