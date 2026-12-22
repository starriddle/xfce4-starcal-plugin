/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/weather/weather.{h,c} - weather.com.cn 数据层
 *
 * 纯数据解析与 URL 构造（离线可测）+ GTask 异步检索/拉取包装。
 * 来源：
 *   - 城市/区县（9 位数字 ID）：d1.weather.com.cn/sk_2d/<id>.html（实况）
 *     + d1.weather.com.cn/dingzhi/<id>.html（当日高低温/预报）；
 *     两接口均需浏览器 UA + weather.com.cn Referer。
 *   - 乡镇（12 位数字 ID）：forecast.weather.com.cn/town/weather1dn/<id>.shtml
 *     页面内嵌 forecast_default（当前天气/温湿度/风/高低温）。
 *   - 检索：toy1.weather.com.cn/search?cityname=<query>（JSONP 风格数组，
 *     覆盖城市/区县/乡镇；有限流，调用方需防抖与缓存）。
 */

#ifndef __CAL_WEATHER_H__
#define __CAL_WEATHER_H__

#include <gio/gio.h>

G_BEGIN_DECLS

#define CAL_WEATHER_SOURCE_DEFAULT     "weather-com-cn"
#define CAL_WEATHER_SOURCE_OPEN_METEO  "open-meteo"
#define CAL_WEATHER_SOURCE_WTTR        "wttr-in"
#define CAL_WEATHER_REFERER            "https://www.weather.com.cn/"

typedef enum
{
    CAL_WEATHER_KIND_NONE = 0,
    CAL_WEATHER_KIND_CITY,      /* 9 位数字 ID：城市/区县 */
    CAL_WEATHER_KIND_TOWN       /* 12 位数字 ID：乡镇/街道 */
} CalWeatherKind;

typedef struct
{
    gchar *id;
    gchar *name;
    gchar *parent;
    gchar *province;
} CalWeatherLocation;

typedef struct
{
    gchar *location;
    gchar *weather;
    gchar *temperature;     /* 含单位，如 "11.4℃" */
    gchar *temp_high;       /* 含单位，如 "12℃" */
    gchar *temp_low;        /* 含单位，如 "1℃" */
    gchar *wind;            /* 实况风向风力，如 "东风2级" */
    gchar *humidity;        /* 含单位，如 "60%" */
    gchar *updated;         /* 如 "12:35" */
    gchar *forecast_weather;/* 预报天气（城市来自 dingzhi；乡镇无 = NULL） */
    gchar *forecast_wind;   /* 预报风向风力（城市来自 dingzhi；乡镇无 = NULL） */
    gboolean is_fallback;   /* TRUE = 乡镇空数据回退上级区县所得 */
    CalWeatherKind kind;
} CalWeatherData;

/* 天气源是否本轮已实现：open-meteo / wttr-in 为预留占位；其他（含
 * 旧值 cma / 未知值 / 空串）一律回退 weather.com.cn */
gboolean
cal_weather_source_is_pending (const gchar *source);

/* ID 判定：9 位十进制数字 = 城市/区县；12 位数字 = 乡镇/街道；其他
 * （含景点 `...A`、空串）返回 NONE */
CalWeatherKind
cal_weather_id_kind (const gchar *id);

void
cal_weather_location_free (gpointer location);

/* 候选显示串：名称 · 上级 · 省份（去重跳过与名称相同项），调用方 g_free */
gchar *
cal_weather_location_display (const CalWeatherLocation *location);

/* 解析 toy1 搜索结果；`()` 返回空数组；格式非法返回 NULL。
 * 返回 GPtrArray(CalWeatherLocation*)，free func 已设置 */
GPtrArray *
cal_weather_parse_search (const gchar *body);

/* URL 构造（均返回新分配字符串） */
gchar *
cal_weather_search_url (const gchar *query);

gchar *
cal_weather_city_sk_url (const gchar *id, gint64 now_ms);

gchar *
cal_weather_city_dingzhi_url (const gchar *id, gint64 now_ms);

gchar *
cal_weather_town_url (const gchar *id);

CalWeatherData *
cal_weather_data_new (void);

void
cal_weather_data_free (gpointer data);

/* 解析城市/区县数据：sk_body 必需（失败返回 FALSE）；dingzhi_body 可为
 * NULL/解析失败（仅缺高低温/风回退，不导致失败）。fallback_name 为
 * 接口未给位置名时的兜底。 */
gboolean
cal_weather_parse_city (const gchar *sk_body, const gchar *dingzhi_body,
                        const gchar *id, const gchar *fallback_name,
                        CalWeatherData **out, GError **error);

/* 解析乡镇页面内嵌 forecast_default；失败返回 FALSE */
gboolean
cal_weather_parse_town (const gchar *html, const gchar *fallback_name,
                        CalWeatherData **out, GError **error);

/* 异步检索（GTask 工作线程内执行网络请求）：回调后经 finish 取
 * GPtrArray(CalWeatherLocation*)，调用方 g_ptr_array_unref */
void
cal_weather_search_async (const gchar *query,
                          GCancellable *cancellable,
                          GAsyncReadyCallback callback,
                          gpointer user_data);

GPtrArray *
cal_weather_search_finish (GAsyncResult *result, GError **error);

/* 异步拉取天气（id 为 9/12 位数字 ID）：回调后经 finish 取
 * CalWeatherData*（调用方 cal_weather_data_free） */
void
cal_weather_fetch_async (const gchar *id, const gchar *fallback_name,
                         GCancellable *cancellable,
                         GAsyncReadyCallback callback,
                         gpointer user_data);

CalWeatherData *
cal_weather_fetch_finish (GAsyncResult *result, GError **error);

G_END_DECLS

#endif /* !__CAL_WEATHER_H__ */
