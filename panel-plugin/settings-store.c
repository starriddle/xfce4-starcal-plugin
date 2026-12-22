/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/settings-store.c - 设置模型实现
 */

#include "settings-store.h"

#include "features/weather/weather.h"

#include <string.h>

#include <glib/gi18n.h>
#include <xfconf/xfconf.h>

/* xfconf 属性名（相对实例 property base；阶段 10 键名精修，见 .h 总表） */
#define XFCONF_PROP_LABEL_FORMAT      "/label-format"
#define XFCONF_PROP_LABEL_FORMAT_MODE "/label-format-mode"
#define XFCONF_PROP_TOOLTIP_ENABLED   "/tooltip-enabled"
#define XFCONF_PROP_TOOLTIP_FORMAT    "/tooltip-format"
#define XFCONF_PROP_TOOLTIP_FORMAT_MODE "/tooltip-format-mode"
#define XFCONF_PROP_TRADITIONAL_CALENDAR "/traditional-calendar"
#define XFCONF_PROP_TRADITIONAL_ENABLED "/traditional-enabled"
#define XFCONF_PROP_WEEK_START        "/week-start"
#define XFCONF_PROP_WEEK_NUMBER       "/week-number"
#define XFCONF_PROP_FESTIVAL_CATEGORIES "/festival-categories"
#define XFCONF_PROP_POPUP_MODULES     "/popup-modules"
#define XFCONF_PROP_MONTH_LABEL_FORMAT "/month-label-format"
#define XFCONF_PROP_MONTH_LABEL_FORMAT_MODE "/month-label-format-mode"
#define XFCONF_PROP_WORLDCLOCK_CITIES "/worldclock-cities"
#define XFCONF_PROP_WORLDCLOCK_PER_ROW "/worldclock-per-row"
#define XFCONF_PROP_WORLDCLOCK_TIME_FORMAT "/worldclock-time-format"
#define XFCONF_PROP_WORLDCLOCK_TIME_FORMAT_MODE "/worldclock-time-format-mode"
#define XFCONF_PROP_DATE_FORMAT      "/date-format"
#define XFCONF_PROP_DATE_FORMAT_MODE "/date-format-mode"
#define XFCONF_PROP_CALENDAR_FORMAT  "/calendar-format"
#define XFCONF_PROP_CALENDAR_FORMAT_MODE "/calendar-format-mode"
#define XFCONF_PROP_FESTIVAL_FORMAT  "/festival-format"
#define XFCONF_PROP_FESTIVAL_FORMAT_MODE "/festival-format-mode"
#define XFCONF_PROP_WEATHER_SOURCE   "/weather-source"
#define XFCONF_PROP_WEATHER_CITY     "/weather-city"
#define XFCONF_PROP_WEATHER_CITY_ID  "/weather-city-id"
#define XFCONF_PROP_PANEL_FONT        "/panel-font"
#define XFCONF_PROP_PANEL_FONT_ENABLED "/panel-font-enabled"
#define XFCONF_PROP_POPUP_FONT        "/popup-font"
#define XFCONF_PROP_POPUP_FONT_ENABLED "/popup-font-enabled"
#define XFCONF_PROP_LANGUAGE          "/language"
#define XFCONF_PROP_SETTINGS_DIALOG_HEIGHT "/settings-dialog-height"

#define MODE_DEFAULT "default"
#define MODE_CUSTOM  "custom"

/* 内置默认格式（阶段 10 用户定稿；验收调整批次 F3：标签默认改 %R、
 * 月历默认 %Y %B；F10 再调整：世界时钟默认改 %R）：仅 mode=default /
 * 自定义值为空时生效 */
static const gchar *DEFAULT_FORMAT = "%R";
static const gchar *DEFAULT_TOOLTIP_FORMAT = "%c";
static const gchar *DEFAULT_MONTH_LABEL_FORMAT = "%Y %B";
/* 日期详情公历行默认 = 批次 I 终稿 "%x %A"（2026-11-21 日期详情板块） */
static const gchar *DEFAULT_DATE_FORMAT = "%x %A";
/* 节日行默认 = 原固定形态 + 旧历书日期条件附注（2026-11-21 节日格式
 * 实装 + 条件组改版；2026-12-18 新增 %O 旧历书日期 MM-DD 标签；旧历书
 * 条件组仅 CAS 节气有注记时显示） */
static const gchar *DEFAULT_FESTIVAL_FORMAT =
    "%F・%N%l [%l%T%r]%r%l（旧历书 %l%O%r）%r";
/* 传统历法行默认（2026-12-21 用户定稿，仅农历类历法适用）：%C 历法名/
 * %Y 干支年/%y 生肖/%M 月名（不含"月"）/%m 月大小/%d 日名/%D 日干支；
 * 2026-12-21 调整：段间逗号改空格、全角括号改英文半角括号 */
static const gchar *DEFAULT_CALENDAR_FORMAT =
    "%C・%Y(%y)年 %M月(%m) %d(%D)";
static const gchar *DEFAULT_WORLDCLOCK_TIME_FORMAT = "%R";

struct _CalSettingsStore
{
    GObject __parent__;

    XfconfChannel *channel;
    gchar *label_format;        /* 标签格式自定义值（仅 mode=custom 生效） */
    gchar *label_format_mode;   /* "default" | "custom" */
    gboolean tooltip_enabled;
    gchar *tooltip_format;      /* 提示格式自定义值（仅 mode=custom 生效） */
    gchar *tooltip_format_mode; /* "default" | "custom" */
    gchar *traditional_calendar;
    gboolean traditional_enabled;
    gint week_start;
    gboolean week_number;       /* 月历是否显示周次列（验收调整批次 F4） */
    gchar *festival_categories; /* 节日类别选择串（统一编码，见 .h 总表） */
    gchar *popup_modules;       /* 弹窗模块布局串（统一编码，见 .h 总表） */
    gchar *month_label_format;  /* 月历年月标签自定义值（仅 mode=custom 生效） */
    gchar *month_label_format_mode;     /* "default" | "custom" */
    gchar *date_format;         /* 日期详情公历行格式自定义值（仅 mode=custom 生效） */
    gchar *date_format_mode;    /* "default" | "custom" */
    gchar *calendar_format;     /* 日期详情传统历法格式自定义值（占位——格式
                                 * 标签待设计，渲染暂不消费） */
    gchar *calendar_format_mode;        /* "default" | "custom" */
    gchar *festival_format;     /* 日期详情节日格式自定义值（占位同上） */
    gchar *festival_format_mode;        /* "default" | "custom" */
    gchar *weather_source;      /* 天气源 id（weather-com-cn|open-meteo|wttr-in） */
    gchar *weather_city;        /* 天气城市文本（候选显示串或自由输入） */
    gchar *weather_city_id;     /* 已选/解析出的 9/12 位位置 ID（空 = 待解析） */
    gchar *worldclock_cities;   /* 世界时钟城市串（统一编码，见 .h 总表；
                                 * 单字符串模式：字符串数组路径触发 xfconfd
                                 * "Got G_TYPE_STRV" 缺陷已弃用） */
    gint worldclock_per_row;    /* 每行城市数 1|2 */
    gchar *worldclock_time_format;      /* 世界时钟时间格式自定义值 */
    gchar *worldclock_time_format_mode; /* "default" | "custom" */
    gboolean panel_font_enabled;        /* 面板字体启用开关 */
    gchar *panel_font;          /* 面板字体（Pango 描述串） */
    gboolean popup_font_enabled;        /* 弹窗字体启用开关 */
    gchar *popup_font;          /* 弹窗字体（Pango 描述串） */
    gchar *language;            /* 展示语言："" = 默认（系统语言）；
                                 * 否则语言码（core/i18n 语言表） */
    gint settings_dialog_height;        /* 设置界面窗口记忆高度（px；
                                         * -1 = 未调节，按内容自适应） */
};

enum
{
    PROP_0,
    PROP_LABEL_FORMAT,
    PROP_LABEL_FORMAT_MODE,
    PROP_TOOLTIP_ENABLED,
    PROP_TOOLTIP_FORMAT,
    PROP_TOOLTIP_FORMAT_MODE,
    PROP_TRADITIONAL_CALENDAR,
    PROP_TRADITIONAL_ENABLED,
    PROP_WEEK_START,
    PROP_WEEK_NUMBER,
    PROP_FESTIVAL_CATEGORIES,
    PROP_POPUP_MODULES,
    PROP_MONTH_LABEL_FORMAT,
    PROP_MONTH_LABEL_FORMAT_MODE,
    PROP_WORLDCLOCK_CITIES,
    PROP_WORLDCLOCK_PER_ROW,
    PROP_WORLDCLOCK_TIME_FORMAT,
    PROP_WORLDCLOCK_TIME_FORMAT_MODE,
    PROP_PANEL_FONT,
    PROP_PANEL_FONT_ENABLED,
    PROP_POPUP_FONT,
    PROP_POPUP_FONT_ENABLED,
    PROP_LANGUAGE,
    PROP_SETTINGS_DIALOG_HEIGHT,
    PROP_DATE_FORMAT,
    PROP_DATE_FORMAT_MODE,
    PROP_CALENDAR_FORMAT,
    PROP_CALENDAR_FORMAT_MODE,
    PROP_FESTIVAL_FORMAT,
    PROP_FESTIVAL_FORMAT_MODE,
    PROP_WEATHER_SOURCE,
    PROP_WEATHER_CITY,
    PROP_WEATHER_CITY_ID,
    N_PROPS
};

static GParamSpec *cal_settings_store_props[N_PROPS] = { NULL, };

G_DEFINE_TYPE (CalSettingsStore, cal_settings_store, G_TYPE_OBJECT)

static void
cal_settings_store_finalize (GObject *object)
{
    CalSettingsStore *store = CAL_SETTINGS_STORE (object);

    g_clear_pointer (&store->label_format, g_free);
    g_clear_pointer (&store->label_format_mode, g_free);
    g_clear_pointer (&store->tooltip_format, g_free);
    g_clear_pointer (&store->tooltip_format_mode, g_free);
    g_clear_pointer (&store->traditional_calendar, g_free);
    g_clear_pointer (&store->festival_categories, g_free);
    g_clear_pointer (&store->popup_modules, g_free);
    g_clear_pointer (&store->month_label_format, g_free);
    g_clear_pointer (&store->worldclock_cities, g_free);
    g_clear_pointer (&store->panel_font, g_free);
    g_clear_pointer (&store->popup_font, g_free);
    g_clear_pointer (&store->weather_source, g_free);
    g_clear_pointer (&store->weather_city, g_free);
    g_clear_pointer (&store->weather_city_id, g_free);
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
        case PROP_LABEL_FORMAT:
            g_value_set_string (value, store->label_format);
            break;

        case PROP_LABEL_FORMAT_MODE:
            g_value_set_string (value, store->label_format_mode);
            break;

        case PROP_TOOLTIP_ENABLED:
            g_value_set_boolean (value, store->tooltip_enabled);
            break;

        case PROP_TOOLTIP_FORMAT:
            g_value_set_string (value, store->tooltip_format);
            break;

        case PROP_TOOLTIP_FORMAT_MODE:
            g_value_set_string (value, store->tooltip_format_mode);
            break;

        case PROP_TRADITIONAL_CALENDAR:
            g_value_set_string (value, store->traditional_calendar);
            break;

        case PROP_TRADITIONAL_ENABLED:
            g_value_set_boolean (value, store->traditional_enabled);
            break;

        case PROP_WEEK_START:
            g_value_set_int (value, store->week_start);
            break;

        case PROP_WEEK_NUMBER:
            g_value_set_boolean (value, store->week_number);
            break;

        case PROP_FESTIVAL_CATEGORIES:
            g_value_set_string (value, store->festival_categories);
            break;

        case PROP_POPUP_MODULES:
            g_value_set_string (value, store->popup_modules);
            break;

        case PROP_MONTH_LABEL_FORMAT:
            g_value_set_string (value, store->month_label_format);
            break;

        case PROP_MONTH_LABEL_FORMAT_MODE:
            g_value_set_string (value, store->month_label_format_mode);
            break;

        case PROP_WORLDCLOCK_CITIES:
            g_value_set_string (value, store->worldclock_cities);
            break;

        case PROP_WORLDCLOCK_PER_ROW:
            g_value_set_int (value, store->worldclock_per_row);
            break;

        case PROP_WORLDCLOCK_TIME_FORMAT:
            g_value_set_string (value, store->worldclock_time_format);
            break;

        case PROP_WORLDCLOCK_TIME_FORMAT_MODE:
            g_value_set_string (value, store->worldclock_time_format_mode);
            break;

        case PROP_DATE_FORMAT:
            g_value_set_string (value, store->date_format);
            break;

        case PROP_DATE_FORMAT_MODE:
            g_value_set_string (value, store->date_format_mode);
            break;

        case PROP_CALENDAR_FORMAT:
            g_value_set_string (value, store->calendar_format);
            break;

        case PROP_CALENDAR_FORMAT_MODE:
            g_value_set_string (value, store->calendar_format_mode);
            break;

        case PROP_FESTIVAL_FORMAT:
            g_value_set_string (value, store->festival_format);
            break;

        case PROP_FESTIVAL_FORMAT_MODE:
            g_value_set_string (value, store->festival_format_mode);
            break;

        case PROP_WEATHER_SOURCE:
            g_value_set_string (value, store->weather_source);
            break;

        case PROP_WEATHER_CITY:
            g_value_set_string (value, store->weather_city);
            break;

        case PROP_WEATHER_CITY_ID:
            g_value_set_string (value, store->weather_city_id);
            break;

        case PROP_PANEL_FONT:
            g_value_set_string (value, store->panel_font);
            break;

        case PROP_PANEL_FONT_ENABLED:
            g_value_set_boolean (value, store->panel_font_enabled);
            break;

        case PROP_POPUP_FONT:
            g_value_set_string (value, store->popup_font);
            break;

        case PROP_POPUP_FONT_ENABLED:
            g_value_set_boolean (value, store->popup_font_enabled);
            break;

        case PROP_LANGUAGE:
            g_value_set_string (value, store->language);
            break;

        case PROP_SETTINGS_DIALOG_HEIGHT:
            g_value_set_int (value, store->settings_dialog_height);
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
        case PROP_LABEL_FORMAT:
            g_clear_pointer (&store->label_format, g_free);
            store->label_format = g_value_dup_string (value);
            break;

        case PROP_LABEL_FORMAT_MODE:
            g_clear_pointer (&store->label_format_mode, g_free);
            store->label_format_mode = g_value_dup_string (value);
            break;

        case PROP_TOOLTIP_ENABLED:
            store->tooltip_enabled = g_value_get_boolean (value);
            break;

        case PROP_TOOLTIP_FORMAT:
            g_clear_pointer (&store->tooltip_format, g_free);
            store->tooltip_format = g_value_dup_string (value);
            break;

        case PROP_TOOLTIP_FORMAT_MODE:
            g_clear_pointer (&store->tooltip_format_mode, g_free);
            store->tooltip_format_mode = g_value_dup_string (value);
            break;

        case PROP_TRADITIONAL_CALENDAR:
            g_clear_pointer (&store->traditional_calendar, g_free);
            store->traditional_calendar = g_value_dup_string (value);
            break;

        case PROP_TRADITIONAL_ENABLED:
            store->traditional_enabled = g_value_get_boolean (value);
            break;

        case PROP_WEEK_START:
            store->week_start = g_value_get_int (value);
            break;

        case PROP_WEEK_NUMBER:
            store->week_number = g_value_get_boolean (value);
            break;

        case PROP_FESTIVAL_CATEGORIES:
            g_clear_pointer (&store->festival_categories, g_free);
            store->festival_categories = g_value_dup_string (value);
            if (store->festival_categories == NULL)
                store->festival_categories = g_strdup ("");
            break;

        case PROP_POPUP_MODULES:
            g_clear_pointer (&store->popup_modules, g_free);
            store->popup_modules = g_value_dup_string (value);
            if (store->popup_modules == NULL)
                store->popup_modules = g_strdup ("");
            break;

        case PROP_MONTH_LABEL_FORMAT:
            g_clear_pointer (&store->month_label_format, g_free);
            store->month_label_format = g_value_dup_string (value);
            break;

        case PROP_MONTH_LABEL_FORMAT_MODE:
            g_clear_pointer (&store->month_label_format_mode, g_free);
            store->month_label_format_mode = g_value_dup_string (value);
            break;

        case PROP_WORLDCLOCK_CITIES:
            g_clear_pointer (&store->worldclock_cities, g_free);
            store->worldclock_cities = g_value_dup_string (value);
            if (store->worldclock_cities == NULL)
                store->worldclock_cities = g_strdup ("");
            break;

        case PROP_WORLDCLOCK_PER_ROW:
            store->worldclock_per_row = g_value_get_int (value);
            break;

        case PROP_WORLDCLOCK_TIME_FORMAT:
            g_clear_pointer (&store->worldclock_time_format, g_free);
            store->worldclock_time_format = g_value_dup_string (value);
            break;

        case PROP_WORLDCLOCK_TIME_FORMAT_MODE:
            g_clear_pointer (&store->worldclock_time_format_mode, g_free);
            store->worldclock_time_format_mode = g_value_dup_string (value);
            break;

        case PROP_DATE_FORMAT:
            g_clear_pointer (&store->date_format, g_free);
            store->date_format = g_value_dup_string (value);
            break;

        case PROP_DATE_FORMAT_MODE:
            g_clear_pointer (&store->date_format_mode, g_free);
            store->date_format_mode = g_value_dup_string (value);
            break;

        case PROP_CALENDAR_FORMAT:
            g_clear_pointer (&store->calendar_format, g_free);
            store->calendar_format = g_value_dup_string (value);
            break;

        case PROP_CALENDAR_FORMAT_MODE:
            g_clear_pointer (&store->calendar_format_mode, g_free);
            store->calendar_format_mode = g_value_dup_string (value);
            break;

        case PROP_FESTIVAL_FORMAT:
            g_clear_pointer (&store->festival_format, g_free);
            store->festival_format = g_value_dup_string (value);
            break;

        case PROP_FESTIVAL_FORMAT_MODE:
            g_clear_pointer (&store->festival_format_mode, g_free);
            store->festival_format_mode = g_value_dup_string (value);
            break;

        case PROP_WEATHER_SOURCE:
            g_clear_pointer (&store->weather_source, g_free);
            store->weather_source = g_value_dup_string (value);
            break;

        case PROP_WEATHER_CITY:
            g_clear_pointer (&store->weather_city, g_free);
            store->weather_city = g_value_dup_string (value);
            break;

        case PROP_WEATHER_CITY_ID:
            g_clear_pointer (&store->weather_city_id, g_free);
            store->weather_city_id = g_value_dup_string (value);
            break;

        case PROP_PANEL_FONT:
            g_clear_pointer (&store->panel_font, g_free);
            store->panel_font = g_value_dup_string (value);
            break;

        case PROP_PANEL_FONT_ENABLED:
            store->panel_font_enabled = g_value_get_boolean (value);
            break;

        case PROP_POPUP_FONT:
            g_clear_pointer (&store->popup_font, g_free);
            store->popup_font = g_value_dup_string (value);
            break;

        case PROP_POPUP_FONT_ENABLED:
            store->popup_font_enabled = g_value_get_boolean (value);
            break;

        case PROP_LANGUAGE:
            g_clear_pointer (&store->language, g_free);
            store->language = g_value_dup_string (value);
            if (store->language == NULL)
                store->language = g_strdup ("");
            break;

        case PROP_SETTINGS_DIALOG_HEIGHT:
            store->settings_dialog_height = g_value_get_int (value);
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

    cal_settings_store_props[PROP_LABEL_FORMAT] =
        g_param_spec_string ("label-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_LABEL_FORMAT_MODE] =
        g_param_spec_string ("label-format-mode", NULL, NULL, MODE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TOOLTIP_ENABLED] =
        g_param_spec_boolean ("tooltip-enabled", NULL, NULL, TRUE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TOOLTIP_FORMAT] =
        g_param_spec_string ("tooltip-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TOOLTIP_FORMAT_MODE] =
        g_param_spec_string ("tooltip-format-mode", NULL, NULL, MODE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TRADITIONAL_CALENDAR] =
        g_param_spec_string ("traditional-calendar", NULL, NULL, "chinese-lunar",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_TRADITIONAL_ENABLED] =
        g_param_spec_boolean ("traditional-enabled", NULL, NULL, FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WEEK_START] =
        g_param_spec_int ("week-start", NULL, NULL, 0, 6, 0,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WEEK_NUMBER] =
        g_param_spec_boolean ("week-number", NULL, NULL, FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_FESTIVAL_CATEGORIES] =
        g_param_spec_string ("festival-categories", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_POPUP_MODULES] =
        g_param_spec_string ("popup-modules", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_MONTH_LABEL_FORMAT] =
        g_param_spec_string ("month-label-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_MONTH_LABEL_FORMAT_MODE] =
        g_param_spec_string ("month-label-format-mode", NULL, NULL, MODE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WORLDCLOCK_CITIES] =
        g_param_spec_string ("worldclock-cities", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WORLDCLOCK_PER_ROW] =
        g_param_spec_int ("worldclock-per-row", NULL, NULL, 1, 2, 1,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WORLDCLOCK_TIME_FORMAT] =
        g_param_spec_string ("worldclock-time-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WORLDCLOCK_TIME_FORMAT_MODE] =
        g_param_spec_string ("worldclock-time-format-mode", NULL, NULL, MODE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_DATE_FORMAT] =
        g_param_spec_string ("date-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_DATE_FORMAT_MODE] =
        g_param_spec_string ("date-format-mode", NULL, NULL, MODE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_CALENDAR_FORMAT] =
        g_param_spec_string ("calendar-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_CALENDAR_FORMAT_MODE] =
        g_param_spec_string ("calendar-format-mode", NULL, NULL, MODE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_FESTIVAL_FORMAT] =
        g_param_spec_string ("festival-format", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_FESTIVAL_FORMAT_MODE] =
        g_param_spec_string ("festival-format-mode", NULL, NULL, MODE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WEATHER_SOURCE] =
        g_param_spec_string ("weather-source", NULL, NULL,
                             CAL_WEATHER_SOURCE_DEFAULT,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WEATHER_CITY] =
        g_param_spec_string ("weather-city", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_WEATHER_CITY_ID] =
        g_param_spec_string ("weather-city-id", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_PANEL_FONT] =
        g_param_spec_string ("panel-font", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_PANEL_FONT_ENABLED] =
        g_param_spec_boolean ("panel-font-enabled", NULL, NULL, FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_POPUP_FONT] =
        g_param_spec_string ("popup-font", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_POPUP_FONT_ENABLED] =
        g_param_spec_boolean ("popup-font-enabled", NULL, NULL, FALSE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_LANGUAGE] =
        g_param_spec_string ("language", NULL, NULL, "",
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    cal_settings_store_props[PROP_SETTINGS_DIALOG_HEIGHT] =
        g_param_spec_int ("settings-dialog-height", NULL, NULL, -1, G_MAXINT,
                          -1, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties (object_class, N_PROPS, cal_settings_store_props);
}

static void
cal_settings_store_init (CalSettingsStore *store)
{
    /* g_object_new 不会自动应用参数默认值，字段须在此初始化；
     * xfconf_g_property_bind 随后用 xfconf 现值覆盖（若有） */
    store->label_format = g_strdup ("");
    store->label_format_mode = g_strdup (MODE_DEFAULT);
    store->tooltip_format = g_strdup ("");
    store->tooltip_format_mode = g_strdup (MODE_DEFAULT);
    store->tooltip_enabled = TRUE;
    store->traditional_calendar = g_strdup ("chinese-lunar");
    store->traditional_enabled = FALSE;
    store->week_start = 0;
    store->week_number = FALSE;
    store->festival_categories = g_strdup ("");
    store->popup_modules = g_strdup ("");
    store->month_label_format = g_strdup ("");
    store->month_label_format_mode = g_strdup (MODE_DEFAULT);
    store->date_format = g_strdup ("");
    store->date_format_mode = g_strdup (MODE_DEFAULT);
    store->calendar_format = g_strdup ("");
    store->calendar_format_mode = g_strdup (MODE_DEFAULT);
    store->festival_format = g_strdup ("");
    store->festival_format_mode = g_strdup (MODE_DEFAULT);
    store->weather_source = g_strdup (CAL_WEATHER_SOURCE_DEFAULT);
    store->weather_city = g_strdup ("");
    store->weather_city_id = g_strdup ("");
    store->worldclock_cities = g_strdup ("");
    store->worldclock_per_row = 1;
    store->worldclock_time_format = g_strdup ("");
    store->worldclock_time_format_mode = g_strdup (MODE_DEFAULT);
    store->panel_font_enabled = FALSE;
    store->panel_font = g_strdup ("");
    store->popup_font_enabled = FALSE;
    store->popup_font = g_strdup ("");
    store->language = g_strdup ("");
    store->settings_dialog_height = -1;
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
     * 此后任一侧变化实时同步。不做任何旧键迁移（阶段 10 用户定夺：改版后
     * 以"移除插件重加"重置，一切按新配置逻辑来） */
    xfconf_g_property_bind (store->channel, XFCONF_PROP_LABEL_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "label-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_LABEL_FORMAT_MODE,
                            G_TYPE_STRING, G_OBJECT (store), "label-format-mode");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TOOLTIP_ENABLED,
                            G_TYPE_BOOLEAN, G_OBJECT (store), "tooltip-enabled");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TOOLTIP_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "tooltip-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TOOLTIP_FORMAT_MODE,
                            G_TYPE_STRING, G_OBJECT (store), "tooltip-format-mode");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TRADITIONAL_CALENDAR,
                            G_TYPE_STRING, G_OBJECT (store), "traditional-calendar");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_TRADITIONAL_ENABLED,
                            G_TYPE_BOOLEAN, G_OBJECT (store),
                            "traditional-enabled");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WEEK_START,
                            G_TYPE_INT, G_OBJECT (store), "week-start");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WEEK_NUMBER,
                            G_TYPE_BOOLEAN, G_OBJECT (store), "week-number");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_FESTIVAL_CATEGORIES,
                            G_TYPE_STRING, G_OBJECT (store), "festival-categories");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_POPUP_MODULES,
                            G_TYPE_STRING, G_OBJECT (store), "popup-modules");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_MONTH_LABEL_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "month-label-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_MONTH_LABEL_FORMAT_MODE,
                            G_TYPE_STRING, G_OBJECT (store),
                            "month-label-format-mode");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WORLDCLOCK_CITIES,
                            G_TYPE_STRING, G_OBJECT (store), "worldclock-cities");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WORLDCLOCK_PER_ROW,
                            G_TYPE_INT, G_OBJECT (store), "worldclock-per-row");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WORLDCLOCK_TIME_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store),
                            "worldclock-time-format");
    xfconf_g_property_bind (store->channel,
                            XFCONF_PROP_WORLDCLOCK_TIME_FORMAT_MODE,
                            G_TYPE_STRING, G_OBJECT (store),
                            "worldclock-time-format-mode");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_DATE_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "date-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_DATE_FORMAT_MODE,
                            G_TYPE_STRING, G_OBJECT (store), "date-format-mode");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_CALENDAR_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "calendar-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_CALENDAR_FORMAT_MODE,
                            G_TYPE_STRING, G_OBJECT (store), "calendar-format-mode");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_FESTIVAL_FORMAT,
                            G_TYPE_STRING, G_OBJECT (store), "festival-format");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_FESTIVAL_FORMAT_MODE,
                            G_TYPE_STRING, G_OBJECT (store), "festival-format-mode");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WEATHER_SOURCE,
                            G_TYPE_STRING, G_OBJECT (store), "weather-source");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WEATHER_CITY,
                            G_TYPE_STRING, G_OBJECT (store), "weather-city");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_WEATHER_CITY_ID,
                            G_TYPE_STRING, G_OBJECT (store), "weather-city-id");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_PANEL_FONT,
                            G_TYPE_STRING, G_OBJECT (store), "panel-font");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_PANEL_FONT_ENABLED,
                            G_TYPE_BOOLEAN, G_OBJECT (store),
                            "panel-font-enabled");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_POPUP_FONT,
                            G_TYPE_STRING, G_OBJECT (store), "popup-font");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_POPUP_FONT_ENABLED,
                            G_TYPE_BOOLEAN, G_OBJECT (store),
                            "popup-font-enabled");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_LANGUAGE,
                            G_TYPE_STRING, G_OBJECT (store), "language");
    xfconf_g_property_bind (store->channel, XFCONF_PROP_SETTINGS_DIALOG_HEIGHT,
                            G_TYPE_INT, G_OBJECT (store),
                            "settings-dialog-height");

    return store;
}

/* ── 面板标签：格式（默认/自定义 双态） ───────────────────────── */

const gchar *
cal_settings_store_get_label_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->label_format;
}

void
cal_settings_store_set_label_format (CalSettingsStore *store,
                                     const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "label-format", value != NULL ? value : "", NULL);
}

const gchar *
cal_settings_store_get_label_format_mode (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), MODE_DEFAULT);
    return store->label_format_mode;
}

void
cal_settings_store_set_label_format_mode (CalSettingsStore *store,
                                          const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "label-format-mode",
                  g_strcmp0 (value, MODE_CUSTOM) == 0 ? MODE_CUSTOM : MODE_DEFAULT,
                  NULL);
}

/* 有效格式：mode=custom 且自定义值非空 → 自定义值；否则内置默认 */
static const gchar *
effective_of (const gchar *mode, const gchar *value, const gchar *default_format)
{
    return (g_strcmp0 (mode, MODE_CUSTOM) == 0
            && value != NULL && *value != '\0') ? value : default_format;
}

const gchar *
cal_settings_store_get_effective_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), DEFAULT_FORMAT);
    return effective_of (store->label_format_mode, store->label_format,
                         DEFAULT_FORMAT);
}

const gchar *
cal_settings_store_get_default_format (void)
{
    return DEFAULT_FORMAT;
}

/* ── 面板标签：悬浮提示 ───────────────────────────────────────── */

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

void
cal_settings_store_set_tooltip_format (CalSettingsStore *store,
                                       const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "tooltip-format", value != NULL ? value : "", NULL);
}

const gchar *
cal_settings_store_get_tooltip_format_mode (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), MODE_DEFAULT);
    return store->tooltip_format_mode;
}

void
cal_settings_store_set_tooltip_format_mode (CalSettingsStore *store,
                                            const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "tooltip-format-mode",
                  g_strcmp0 (value, MODE_CUSTOM) == 0 ? MODE_CUSTOM : MODE_DEFAULT,
                  NULL);
}

const gchar *
cal_settings_store_get_effective_tooltip_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), DEFAULT_TOOLTIP_FORMAT);
    return effective_of (store->tooltip_format_mode, store->tooltip_format,
                         DEFAULT_TOOLTIP_FORMAT);
}

const gchar *
cal_settings_store_get_default_tooltip_format (void)
{
    return DEFAULT_TOOLTIP_FORMAT;
}

/* ── 月历面板 ─────────────────────────────────────────────────── */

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

/* 月历周次列开关（验收调整批次 F4；缺省 FALSE） */
gboolean
cal_settings_store_get_week_number (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), FALSE);
    return store->week_number;
}

void
cal_settings_store_set_week_number (CalSettingsStore *store, gboolean value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "week-number", value, NULL);
}

/* 月历年月标签格式（自定义值；仅 mode=custom 生效） */
const gchar *
cal_settings_store_get_month_label_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->month_label_format;
}

void
cal_settings_store_set_month_label_format (CalSettingsStore *store,
                                           const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "month-label-format", value != NULL ? value : "", NULL);
}

const gchar *
cal_settings_store_get_month_label_format_mode (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), MODE_DEFAULT);
    return store->month_label_format_mode;
}

void
cal_settings_store_set_month_label_format_mode (CalSettingsStore *store,
                                                const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "month-label-format-mode",
                  g_strcmp0 (value, MODE_CUSTOM) == 0 ? MODE_CUSTOM : MODE_DEFAULT,
                  NULL);
}

/* 有效月历标签格式（验收调整批次 F3：默认改 "%Y %B"） */
/* 月历标签允许的标签集（年月信息 + 无信息排版标签）：其余视为不可用
 * （2026-11-21 用户需求："仅限年月标签"） */
static const gchar *const month_label_tags[] = {
    "%Y", "%y", "%C", "%G", "%g", "%m", "%b", "%h", "%B",
    "%n", "%t", "%%", NULL,
};

/* 扫描格式串中的非年月标签：返回首个非法标签文本（如 "%H"，静态缓冲
 * 单线程——同 find_time_tag 模式），无则 NULL */
const gchar *
cal_settings_store_find_month_label_invalid_tag (const gchar *format)
{
    static gchar tagbuf[3];     /* GTK 主线程单线程使用 */
    const gchar *p;

    if (format == NULL)
        return NULL;
    for (p = format; *p != '\0'; p++)
    {
        gchar tag[3];
        gint i;

        if (*p != '%')
            continue;
        if (*(p + 1) == '%')
        {
            p++;                /* "%%" = 字面百分号 */
            continue;
        }
        if (*(p + 1) == '\0')
            break;              /* 尾部孤立 %：字面量不报错（同日期格式） */
        tag[0] = '%';
        tag[1] = *(p + 1);
        tag[2] = '\0';
        for (i = 0; month_label_tags[i] != NULL; i++)
            if (g_strcmp0 (tag, month_label_tags[i]) == 0)
                break;
        if (month_label_tags[i] == NULL)
        {
            tagbuf[0] = '%';
            tagbuf[1] = *(p + 1);
            tagbuf[2] = '\0';
            return tagbuf;      /* 首个非年月标签 */
        }
        p++;                    /* 消费标签字符 */
    }
    return NULL;
}

const gchar *
cal_settings_store_get_effective_month_label_format (CalSettingsStore *store)
{
    const gchar *fmt;

    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store),
                          DEFAULT_MONTH_LABEL_FORMAT);
    fmt = effective_of (store->month_label_format_mode,
                        store->month_label_format,
                        DEFAULT_MONTH_LABEL_FORMAT);
    /* 非年月标签不可用（2026-11-21 用户需求）：含非年月标签的自定义
     * 格式回退默认——设置界面同步红框+tooltip 提示首个非法标签 */
    return cal_settings_store_find_month_label_invalid_tag (fmt) != NULL
        ? DEFAULT_MONTH_LABEL_FORMAT : fmt;
}

const gchar *
cal_settings_store_get_default_month_label_format (void)
{
    return DEFAULT_MONTH_LABEL_FORMAT;
}

/* ── 日期详情板块（2026-11-21）：日期格式生效；历法/节日格式为占位
 *    （格式标签待设计，渲染暂不消费） ───────────────────────────── */

const gchar *
cal_settings_store_find_time_tag (const gchar *format)
{
    /* 时间类转换标签（g_date_time_format 支持集）：含任一即"不可用"，
     * 渲染回退默认、设置界面红框+tooltip 提示（2026-11-21 用户定夺）。
     * 全部为 % + 单字符，逐字符比对即可；%% 为转义字面量跳过 */
    static const gchar *time_tags[] = {
        "%H", "%I", "%k", "%l", "%M", "%S", "%p", "%P",
        "%r", "%R", "%T", "%X", "%c", "%s", NULL,
    };
    const gchar *p;
    gint i;

    if (format == NULL)
        return NULL;
    for (p = format; *p != '\0'; p++)
    {
        if (*p != '%')
            continue;
        if (*(p + 1) == '%')
        {
            p++;                    /* "%%" = 字面百分号 */
            continue;
        }
        for (i = 0; time_tags[i] != NULL; i++)
            if (p[1] == time_tags[i][1])
                return time_tags[i];
    }
    return NULL;
}

const gchar *
cal_settings_store_get_effective_date_format (CalSettingsStore *store)
{
    const gchar *fmt;

    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store),
                          DEFAULT_DATE_FORMAT);
    fmt = effective_of (store->date_format_mode, store->date_format,
                        DEFAULT_DATE_FORMAT);
    /* 时间类标签不可用：含时间标签的自定义格式回退默认渲染（设置界面
     * 同步红框+tooltip 提示首个非法标签） */
    return cal_settings_store_find_time_tag (fmt) != NULL
        ? DEFAULT_DATE_FORMAT : fmt;
}

const gchar *
cal_settings_store_get_default_date_format (void)
{
    return DEFAULT_DATE_FORMAT;
}

/* 条件组链标记查找：自 from 起找首个 "%<kind>" token（"%%" 转义跳过） */
static const gchar *
festival_format_find_token (const gchar *from, gchar kind)
{
    const gchar *p;

    for (p = from; p[0] != '\0'; p++)
    {
        if (p[0] == '%' && p[1] == '%')
        {
            p++;
            continue;
        }
        if (p[0] == '%' && p[1] == kind)
            return p;
    }
    return NULL;
}

/* 段2 白名单校验（渲染展开标签集 = %F/%N/%S/%T/%O，"%%" 字面量）：
 * 返回首个不可识别标签的报错文案（已翻译），无错 NULL */
static gchar *
festival_format_flat_error (const gchar *seg)
{
    const gchar *p = seg;

    while (*p != '\0')
    {
        if (*p != '%')
        {
            p++;
            continue;
        }
        if (p[1] == '\0')
            break;
        if (p[1] == '%')
        {
            p += 2;
            continue;
        }
        if (p[1] == 'F' || p[1] == 'N' || p[1] == 'S' || p[1] == 'T'
            || p[1] == 'O')
        {
            p += 2;
            continue;
        }
        {
            gchar tagbuf[3] = { '%', p[1], '\0' };

            return g_strdup_printf (_ ("%s is not a recognized tag"), tagbuf);
        }
    }
    return NULL;
}

/* 节日格式校验（2026-11-21 用户需求）：返回首个错误的已翻译提示文案
 * （设置界面红框+tooltip）或 NULL（无错）。规则 = 四标记链 %l→%l→%r→
 * %r 顺序配对（段1/段3 原样不校验、段2 白名单校验）；链不完整 =
 * "%l 配对失败"；组外 %r = "%r 配对失败"；不可识别标签 = "%s 无法
 * 识别"。渲染端经 get_effective_festival_format 同步回退默认格式 */
gchar *
cal_settings_store_festival_format_error (const gchar *fmt)
{
    const gchar *p = fmt;

    if (fmt == NULL)
        return NULL;
    while (*p != '\0')
    {
        if (*p != '%')
        {
            p++;
            continue;
        }
        if (p[1] == '\0')
            break;                          /* 尾部孤立 %：字面量不报错 */
        if (p[1] == '%')
        {
            p += 2;
            continue;
        }
        switch (p[1])
        {
        case 'F':
        case 'N':
        case 'S':
        case 'T':
        case 'O':
            p += 2;
            continue;
        case 'l':
            {
                const gchar *l2 = festival_format_find_token (p + 2, 'l');
                const gchar *r1, *r2;
                gchar *seg, *seg_err;

                if (l2 == NULL ||
                    (r1 = festival_format_find_token (l2 + 2, 'r')) == NULL ||
                    (r2 = festival_format_find_token (r1 + 2, 'r')) == NULL)
                    return g_strdup (_ ("%l pairing failed"));
                seg = g_strndup (l2 + 2, r1 - (l2 + 2));
                seg_err = festival_format_flat_error (seg);
                g_free (seg);
                if (seg_err != NULL)
                    return seg_err;
                p = r2 + 2;
                continue;
            }
        case 'r':
            return g_strdup (_ ("%r pairing failed"));
        default:
            {
                gchar tagbuf[3] = { '%', p[1], '\0' };

                return g_strdup_printf (_ ("%s is not a recognized tag"),
                                        tagbuf);
            }
        }
    }
    return NULL;
}

const gchar *
cal_settings_store_get_effective_festival_format (CalSettingsStore *store)
{
    const gchar *fmt;
    gchar *err;

    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store),
                          DEFAULT_FESTIVAL_FORMAT);
    fmt = effective_of (store->festival_format_mode,
                        store->festival_format,
                        DEFAULT_FESTIVAL_FORMAT);
    err = cal_settings_store_festival_format_error (fmt);
    if (err != NULL)
    {
        g_free (err);
        return DEFAULT_FESTIVAL_FORMAT;     /* 配对失败/无法识别：回退默认渲染 */
    }
    return fmt;
}

const gchar *
cal_settings_store_get_default_festival_format (void)
{
    return DEFAULT_FESTIVAL_FORMAT;
}

/* 历法格式校验（2026-12-21 用户需求，形态同节日格式行）：农历类标签
 * 白名单 = %C 历法名/%Y 干支年/%y 生肖/%M 月名/%m 月大小/%d 日名/%D
 * 日干支（"%%" 转义）；返回首个错误的已翻译提示文案或 NULL（无错）。
 * 渲染端经 get_effective_calendar_format 同步回退默认格式 */
gchar *
cal_settings_store_calendar_format_error (const gchar *fmt)
{
    const gchar *p = fmt;

    if (fmt == NULL)
        return NULL;
    while (*p != '\0')
    {
        if (*p != '%')
        {
            p++;
            continue;
        }
        if (p[1] == '\0')
            break;                          /* 尾部孤立 %：字面量不报错 */
        if (p[1] == '%')
        {
            p += 2;
            continue;
        }
        switch (p[1])
        {
        case 'C':
        case 'Y':
        case 'y':
        case 'M':
        case 'm':
        case 'd':
        case 'D':
            p += 2;
            continue;
        default:
            {
                gchar tagbuf[3] = { '%', p[1], '\0' };

                return g_strdup_printf (_ ("%s is not a recognized tag"),
                                        tagbuf);
            }
        }
    }
    return NULL;
}

const gchar *
cal_settings_store_get_effective_calendar_format (CalSettingsStore *store)
{
    const gchar *fmt;
    gchar *err;

    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store),
                          DEFAULT_CALENDAR_FORMAT);
    fmt = effective_of (store->calendar_format_mode,
                        store->calendar_format,
                        DEFAULT_CALENDAR_FORMAT);
    err = cal_settings_store_calendar_format_error (fmt);
    if (err != NULL)
    {
        g_free (err);
        return DEFAULT_CALENDAR_FORMAT;     /* 无法识别标签：回退默认渲染 */
    }
    return fmt;
}

const gchar *
cal_settings_store_get_default_calendar_format (void)
{
    return DEFAULT_CALENDAR_FORMAT;
}

/* ── 天气板块（weather.com.cn 实装，2026-12-22） ───────────────── */

const gchar *
cal_settings_store_get_weather_source (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store),
                          CAL_WEATHER_SOURCE_DEFAULT);
    return store->weather_source;
}

const gchar *
cal_settings_store_get_weather_city (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), "");
    return store->weather_city;
}

const gchar *
cal_settings_store_get_weather_city_id (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), "");
    return store->weather_city_id;
}

/* ── 节日选择（统一编码） ─────────────────────────────────────── */

const gchar *
cal_settings_store_get_festival_categories (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->festival_categories;
}

void
cal_settings_store_set_festival_categories (CalSettingsStore *store,
                                            const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "festival-categories",
                  value != NULL ? value : "", NULL);
}

/* 启用类别 id 向量：解析统一编码串、过滤标志==1 的行（按存储序 = 启用
 * 优先序；停用行/非法元素静默跳过——本 getter 供每次渲染的 get_hits
 * 消费，警告会刷屏，严格警告归设置界面的解析）。返回 g_strfreev 释放；
 * 空串 = 显式空启用集（全部停用）。custom 恒不入串（get_hits 直通） */
gchar **
cal_settings_store_get_festival_enabled_order (CalSettingsStore *store)
{
    const gchar *setting;
    gchar **elems;
    GPtrArray *out;
    gsize i;

    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);

    setting = cal_settings_store_get_festival_categories (store);
    out = g_ptr_array_new ();
    elems = g_strsplit (setting == NULL ? "" : setting, "\n", -1);
    for (i = 0; elems[i] != NULL; i++)
    {
        const gchar *elem = elems[i];
        const gchar *sep = strrchr (elem, '|');

        if (sep == NULL || g_strcmp0 (sep + 1, "1") != 0)
            continue;
        g_ptr_array_add (out, g_strndup (elem, sep - elem));
    }
    g_strfreev (elems);
    g_ptr_array_add (out, NULL);
    return (gchar **) g_ptr_array_free (out, FALSE);
}

/* ── 弹窗布局（统一编码） ─────────────────────────────────────── */

const gchar *
cal_settings_store_get_popup_modules (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->popup_modules;
}

void
cal_settings_store_set_popup_modules (CalSettingsStore *store,
                                      const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "popup-modules", value != NULL ? value : "", NULL);
}

/* ── 世界时钟（统一编码） ─────────────────────────────────────── */

const gchar *
cal_settings_store_get_worldclock_cities (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->worldclock_cities;
}

void
cal_settings_store_set_worldclock_cities (CalSettingsStore *store,
                                          const gchar      *encoded)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "worldclock-cities",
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

/* 世界时钟时间格式（验收调整批次 F5：自定义 + 默认/自定义 双态；
 * 默认 "%R"（F10 再调整，原 %m-%d %H:%M），tick 间隔随含秒与否动态判定） */
const gchar *
cal_settings_store_get_worldclock_time_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->worldclock_time_format;
}

void
cal_settings_store_set_worldclock_time_format (CalSettingsStore *store,
                                               const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "worldclock-time-format",
                  value != NULL ? value : "", NULL);
}

const gchar *
cal_settings_store_get_worldclock_time_format_mode (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), MODE_DEFAULT);
    return store->worldclock_time_format_mode;
}

void
cal_settings_store_set_worldclock_time_format_mode (CalSettingsStore *store,
                                                    const gchar      *value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "worldclock-time-format-mode",
                  g_strcmp0 (value, MODE_CUSTOM) == 0 ? MODE_CUSTOM : MODE_DEFAULT,
                  NULL);
}

const gchar *
cal_settings_store_get_effective_worldclock_time_format (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store),
                          DEFAULT_WORLDCLOCK_TIME_FORMAT);
    return effective_of (store->worldclock_time_format_mode,
                         store->worldclock_time_format,
                         DEFAULT_WORLDCLOCK_TIME_FORMAT);
}

const gchar *
cal_settings_store_get_default_worldclock_time_format (void)
{
    return DEFAULT_WORLDCLOCK_TIME_FORMAT;
}

/* ── 字体（面板/弹窗两套） ────────────────────────────────────── */

gboolean
cal_settings_store_get_panel_font_enabled (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), FALSE);
    return store->panel_font_enabled;
}

void
cal_settings_store_set_panel_font_enabled (CalSettingsStore *store, gboolean value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "panel-font-enabled", value, NULL);
}

const gchar *
cal_settings_store_get_panel_font (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->panel_font;
}

void
cal_settings_store_set_panel_font (CalSettingsStore *store, const gchar *font)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "panel-font", font != NULL ? font : "", NULL);
}

gboolean
cal_settings_store_get_popup_font_enabled (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), FALSE);
    return store->popup_font_enabled;
}

void
cal_settings_store_set_popup_font_enabled (CalSettingsStore *store, gboolean value)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "popup-font-enabled", value, NULL);
}

const gchar *
cal_settings_store_get_popup_font (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->popup_font;
}

void
cal_settings_store_set_popup_font (CalSettingsStore *store, const gchar *font)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "popup-font", font != NULL ? font : "", NULL);
}

/* ── 展示语言 ─────────────────────────────────────────────────── */

/* 语言生命周期（用户定夺）：添加即默认；选择后 xfconf 持久化；
 * 插件重载构造期读键应用维持；移除重加（出厂商路径）回默认 */
const gchar *
cal_settings_store_get_language (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    return store->language;
}

void
cal_settings_store_set_language (CalSettingsStore *store, const gchar *lang)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "language", lang != NULL ? lang : "", NULL);
}

/* 设置界面窗口记忆高度（验收调整批次 F10；-1 = 未调节，宽度恒随内容） */
gint
cal_settings_store_get_settings_dialog_height (CalSettingsStore *store)
{
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), -1);
    return store->settings_dialog_height;
}

void
cal_settings_store_set_settings_dialog_height (CalSettingsStore *store,
                                               gint              height)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_object_set (store, "settings-dialog-height", height, NULL);
}
