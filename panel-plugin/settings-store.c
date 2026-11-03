/*
 * panel-plugin/settings-store.c - 设置模型实现
 */

#include "settings-store.h"

#include <xfconf/xfconf.h>

/* xfconf 属性名（相对实例 property base） */
#define XFCONF_PROP_FORMAT          "/format"
#define XFCONF_PROP_TOOLTIP_ENABLED "/tooltip-enabled"
#define XFCONF_PROP_TOOLTIP_FORMAT  "/tooltip-format"

static const gchar *DEFAULT_FORMAT = "%H:%M";
static const gchar *DEFAULT_TOOLTIP_FORMAT = "%Y-%m-%d %A %H:%M:%S";

struct _CalSettingsStore
{
    GObject __parent__;

    XfconfChannel *channel;
    gchar *format;
    gboolean tooltip_enabled;
    gchar *tooltip_format;
};

enum
{
    PROP_0,
    PROP_FORMAT,
    PROP_TOOLTIP_ENABLED,
    PROP_TOOLTIP_FORMAT,
    N_PROPS
};

static GParamSpec *cal_settings_store_props[N_PROPS] = { NULL, };

G_DEFINE_TYPE (CalSettingsStore, cal_settings_store, G_TYPE_OBJECT)

static void
cal_settings_store_finalize (GObject *object)
{
    CalSettingsStore *store = CAL_SETTINGS_STORE (object);

    g_clear_pointer (&store->format, g_free);
    g_clear_pointer (&store->tooltip_format, g_free);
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
