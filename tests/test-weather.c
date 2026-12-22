/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * tests/test-weather.c - 天气数据层与 HTTP 解析离线单测
 *
 * 覆盖：toy1 检索 JSONP 解析/候选过滤/显示串、9/12 位 ID 判定、城市
 * sk_2d+dingzhi 与乡镇页面 forecast_default 解析（含 JSON \u 转义与
 * 缺字段/错误回退）、URL 构造、HTTP 响应头/Content-Length/chunked/
 * 重定向解析。无网络、无显示依赖。
 */

#include <gio/gio.h>
#include <string.h>

#include "features/weather/weather.h"
#include "features/weather/weather-http.h"

static const gchar *SEARCH_OK =
    "([{\"ref\":\"101210304010~zhejiang~乌镇镇~wuzhenzhen~桐乡~tongxiang~0573~314500~zhejiang~浙江\"},"
    "{\"ref\":\"10121030401A~zhejiang~乌镇~Ancient Town of Wuzhen~乌镇~Ancient Town of Wuzhen~null~313000~null~浙江省景点\"},"
    "{\"ref\":\"101010100~beijing~北京~Beijing~北京~Beijing~10~100000~BJ~北京\"}])";

static const gchar *SK_OK =
    "var dataSK={\"nameen\":\"pudongxinqu\",\"cityname\":\"浦东新区\","
    "\"city\":\"101020600\",\"temp\":\"11.4\",\"WD\":\"东风\",\"WS\":\"2级\","
    "\"SD\":\"60%\",\"weather\":\"多云\",\"time\":\"12:35\","
    "\"date\":\"12月22日(星期二)\"}";

static const gchar *DINGZHI_OK =
    "var cityDZ101020600 ={\"weatherinfo\":{\"city\":\"101020600\","
    "\"cityname\":\"浦东新区\",\"fctime\":\"202612221100\",\"temp\":\"12℃\","
    "\"tempn\":\"1℃\",\"weather\":\"阴\",\"weathercode\":\"d2\","
    "\"weathercoden\":\"n2\",\"wd\":\"东风转东南风\",\"ws\":\"<3级\"}};"
    "var alarmDZ101020600 ={\"w\":[]}";

static const gchar *TOWN_HTML =
    "<html><head><title>【宁海胡陈乡天气】</title></head><body>"
    "<div class=\"areaSelect webox\"><a href=\"http://zj.weather.com.cn\">浙江</a></div>"
    "<div class=\"areaSelect webox\"><a href=\"http://nb.zj.weather.com.cn/\">宁波</a></div>"
    "<div class=\"webox areaSelect\"><a href=\"javascript:void(0)\">宁海</a></div>"
    "<div class=\"areaSelect webox\"><a href=\"#\">胡陈乡</a></div>"
    "<div class=\"L_weather\"><script>"
    "var forecast_1h = [{\"time\":\"08\",\"weather\":\"晴\",\"temp\":3}];"
    "var forecast_default = {\"time\":\"12:20\",\"weatherBg\":\"weatherBg04\","
    "\"temp\":12,\"wind\":\"南风 1级\",\"humidity\":65,\"maxTemp\":13,"
    "\"minTemp\":3,\"weather\":\"雨\"};"
    "</script></div></body></html>";

static void
test_id_kind (void)
{
    g_assert_cmpint (cal_weather_id_kind ("101020600"), ==,
                     CAL_WEATHER_KIND_CITY);
    g_assert_cmpint (cal_weather_id_kind ("101210408004"), ==,
                     CAL_WEATHER_KIND_TOWN);
    g_assert_cmpint (cal_weather_id_kind ("10121030401A"), ==,
                     CAL_WEATHER_KIND_NONE);
    g_assert_cmpint (cal_weather_id_kind ("10121030401"), ==,
                     CAL_WEATHER_KIND_NONE);
    g_assert_cmpint (cal_weather_id_kind (""), ==, CAL_WEATHER_KIND_NONE);
    g_assert_cmpint (cal_weather_id_kind (NULL), ==, CAL_WEATHER_KIND_NONE);
    g_assert_cmpint (cal_weather_id_kind ("10102060x"), ==,
                     CAL_WEATHER_KIND_NONE);
}

static void
test_source_pending (void)
{
    g_assert_true (cal_weather_source_is_pending ("open-meteo"));
    g_assert_true (cal_weather_source_is_pending ("wttr-in"));
    g_assert_false (cal_weather_source_is_pending ("weather-com-cn"));
    g_assert_false (cal_weather_source_is_pending ("cma"));     /* 旧值回退 */
    g_assert_false (cal_weather_source_is_pending (NULL));
}

static void
test_search_parse (void)
{
    GPtrArray *results;
    CalWeatherLocation *loc;
    gchar *display;

    results = cal_weather_parse_search (SEARCH_OK);
    g_assert_nonnull (results);
    g_assert_cmpuint (results->len, ==, 2);   /* 景点 ID（...A）被过滤 */

    loc = g_ptr_array_index (results, 0);
    g_assert_cmpstr (loc->id, ==, "101210304010");
    g_assert_cmpstr (loc->name, ==, "乌镇镇");
    g_assert_cmpstr (loc->parent, ==, "桐乡");
    g_assert_cmpstr (loc->province, ==, "浙江");
    display = cal_weather_location_display (loc);
    g_assert_cmpstr (display, ==, "乌镇镇 · 桐乡 · 浙江");
    g_free (display);

    loc = g_ptr_array_index (results, 1);
    g_assert_cmpstr (loc->id, ==, "101010100");
    display = cal_weather_location_display (loc);
    g_assert_cmpstr (display, ==, "北京");  /* 上级/省份与名称相同去重 */
    g_free (display);
    g_ptr_array_unref (results);

    results = cal_weather_parse_search ("()");
    g_assert_nonnull (results);
    g_assert_cmpuint (results->len, ==, 0);
    g_ptr_array_unref (results);

    results = cal_weather_parse_search (
        "success_jsonpCallback("
        "[{\"ref\":\"101210408~zhejiang~宁海~Ninghai~宁海~Ninghai~574~315600~NH~浙江\"},"
        "{\"ref\":\"10121040802A~zhejiang~宁海森林温泉~Ninghai Forest Hot Spring~宁海森林温泉~Ninghai Forest Hot Spring~null~315600~null~浙江省景点\"}]"
        ")");
    g_assert_nonnull (results);
    g_assert_cmpuint (results->len, ==, 1);
    g_assert_cmpstr (((CalWeatherLocation *) g_ptr_array_index (results, 0))->id,
                     ==, "101210408");
    {
        gchar *display = cal_weather_location_display (
            (CalWeatherLocation *) g_ptr_array_index (results, 0));

        g_assert_cmpstr (display, ==, "宁海 · 浙江");
        g_free (display);
    }
    g_ptr_array_unref (results);

    results = cal_weather_parse_search ("success_jsonpCallback()");
    g_assert_nonnull (results);
    g_assert_cmpuint (results->len, ==, 0);
    g_ptr_array_unref (results);

    g_assert_null (cal_weather_parse_search ("<html>403</html>"));
    g_assert_null (cal_weather_parse_search ("([{\"ref\":bad}])"));
    g_assert_null (cal_weather_parse_search (NULL));
}

static void
test_urls (void)
{
    gchar *url, *escaped;

    url = cal_weather_search_url ("乌镇");
    escaped = g_uri_escape_string ("乌镇", NULL, FALSE);
    g_assert_true (g_str_has_prefix (
        url, "https://toy1.weather.com.cn/search?cityname="));
    g_assert_nonnull (strstr (url, escaped));
    g_assert_nonnull (strstr (url, "&callback=success_jsonpCallback&_="));
    g_free (escaped);
    g_free (url);

    url = cal_weather_city_sk_url ("101020600", 1797913061471);
    g_assert_cmpstr (url, ==,
                     "https://d1.weather.com.cn/sk_2d/101020600.html?_=1797913061471");
    g_free (url);
    url = cal_weather_city_dingzhi_url ("101020600", 1797913061471);
    g_assert_cmpstr (url, ==,
                     "https://d1.weather.com.cn/dingzhi/101020600.html?_=1797913061471");
    g_free (url);
    url = cal_weather_town_url ("101210408004");
    g_assert_cmpstr (url, ==,
                     "https://forecast.weather.com.cn/town/weather1dn/101210408004.shtml");
    g_free (url);
}

static void
test_city_parse (void)
{
    CalWeatherData *data = NULL;
    GError *error = NULL;

    g_assert_true (cal_weather_parse_city (SK_OK, DINGZHI_OK, "101020600",
                                           NULL, &data, &error));
    g_assert_no_error (error);
    g_assert_nonnull (data);
    g_assert_cmpint (data->kind, ==, CAL_WEATHER_KIND_CITY);
    g_assert_cmpstr (data->location, ==, "浦东新区");
    g_assert_cmpstr (data->weather, ==, "多云");
    g_assert_cmpstr (data->temperature, ==, "11.4℃");
    g_assert_cmpstr (data->temp_high, ==, "12℃");
    g_assert_cmpstr (data->temp_low, ==, "1℃");
    g_assert_cmpstr (data->wind, ==, "东风2级");
    g_assert_cmpstr (data->humidity, ==, "60%");
    g_assert_cmpstr (data->updated, ==, "12:35");
    g_assert_cmpstr (data->forecast_weather, ==, "阴");
    g_assert_cmpstr (data->forecast_wind, ==, "东风转东南风<3级");
    cal_weather_data_free (data);

    /* dingzhi 缺失：当前数据仍成功，高低温/风回退为空 */
    data = NULL;
    g_assert_true (cal_weather_parse_city (SK_OK, NULL, "101020600",
                                           "兜底名", &data, &error));
    g_assert_no_error (error);
    g_assert_cmpstr (data->location, ==, "浦东新区");
    g_assert_null (data->temp_high);
    g_assert_null (data->temp_low);
    g_assert_cmpstr (data->wind, ==, "东风2级");
    g_assert_null (data->forecast_weather);
    g_assert_null (data->forecast_wind);
    cal_weather_data_free (data);

    /* JSON \u 转义（位置名） */
    data = NULL;
    {
        const gchar *sk_escaped =
            "var dataSK={\"cityname\":\"\\u6d66\\u4e1c\\u65b0\\u533a\","
            "\"temp\":\"11.4\",\"WD\":\"东风\",\"WS\":\"2级\",\"SD\":\"60%\","
            "\"weather\":\"多云\",\"time\":\"12:35\"}";

        g_assert_true (cal_weather_parse_city (sk_escaped, NULL, "101020600",
                                               NULL, &data, &error));
        g_assert_no_error (error);
        g_assert_cmpstr (data->location, ==, "浦东新区");
        cal_weather_data_free (data);
    }

    /* 错误响应：失败并设置错误 */
    data = NULL;
    g_assert_false (cal_weather_parse_city ("<html>403</html>", NULL,
                                            "101020600", NULL, &data, &error));
    g_assert_nonnull (error);
    g_assert_null (data);
    g_clear_error (&error);
}

static void
test_town_parse (void)
{
    CalWeatherData *data = NULL;
    GError *error = NULL;

    g_assert_true (cal_weather_parse_town (TOWN_HTML, "兜底名", &data,
                                           &error));
    g_assert_no_error (error);
    g_assert_nonnull (data);
    g_assert_cmpint (data->kind, ==, CAL_WEATHER_KIND_TOWN);
    g_assert_cmpstr (data->location, ==, "胡陈乡");  /* 取最后 areaSelect */
    g_assert_cmpstr (data->weather, ==, "雨");
    g_assert_cmpstr (data->temperature, ==, "12℃");
    g_assert_cmpstr (data->temp_high, ==, "13℃");
    g_assert_cmpstr (data->temp_low, ==, "3℃");
    g_assert_cmpstr (data->wind, ==, "南风1级");
    g_assert_cmpstr (data->humidity, ==, "65%");
    g_assert_cmpstr (data->updated, ==, "12:20");
    g_assert_null (data->forecast_weather);
    g_assert_null (data->forecast_wind);
    cal_weather_data_free (data);

    /* 无 areaSelect → fallback_name 兜底 */
    data = NULL;
    g_assert_true (cal_weather_parse_town (
        "<script>var forecast_default={\"temp\":5,\"weather\":\"晴\"};</script>",
        "某乡", &data, &error));
    g_assert_no_error (error);
    g_assert_cmpstr (data->location, ==, "某乡");
    g_assert_cmpstr (data->temperature, ==, "5℃");
    g_assert_null (data->temp_high);
    cal_weather_data_free (data);

    /* forecast_default 为空对象（如上海斜土路街道页面）→ 解析失败，
     * 由拉取层回退父级区县数据 */
    data = NULL;
    g_assert_false (cal_weather_parse_town (
        "<script>var forecast_1h = []; var forecast_default = {};</script>",
        "斜土路街道", &data, &error));
    g_assert_nonnull (error);
    g_assert_null (data);
    g_clear_error (&error);

    data = NULL;
    g_assert_false (cal_weather_parse_town ("<html>empty</html>", NULL,
                                            &data, &error));
    g_assert_nonnull (error);
    g_assert_null (data);
    g_clear_error (&error);
}

static void
test_http_parse (void)
{
    CalWeatherHttpResponse resp;
    GError *error = NULL;

    {
        const gchar *plain =
            "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
            "Content-Length: 5\r\n\r\nhello";

        g_assert_true (cal_weather_http_parse_response (
            plain, strlen (plain), &resp, &error));
    }
    g_assert_no_error (error);
    g_assert_cmpint (resp.status, ==, 200);
    g_assert_cmpstr (resp.body, ==, "hello");
    g_assert_cmpuint (resp.body_len, ==, 5);
    g_assert_null (resp.location);
    cal_weather_http_response_clear (&resp);

    {
        const gchar *chunked =
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
            "5\r\nhello\r\n6;ext=1\r\n world\r\n0\r\n\r\n";

        g_assert_true (cal_weather_http_parse_response (
            chunked, strlen (chunked), &resp, &error));
        g_assert_no_error (error);
        g_assert_cmpint (resp.status, ==, 200);
        g_assert_cmpstr (resp.body, ==, "hello world");
        cal_weather_http_response_clear (&resp);
    }

    {
        const gchar *redirect =
            "HTTP/1.1 302 Found\r\nLocation: https://example.com/a\r\n"
            "Content-Length: 0\r\n\r\n";

        g_assert_true (cal_weather_http_parse_response (
            redirect, strlen (redirect), &resp, &error));
        g_assert_no_error (error);
        g_assert_cmpint (resp.status, ==, 302);
        g_assert_cmpstr (resp.location, ==, "https://example.com/a");
        g_assert_cmpstr (resp.body, ==, "");
        cal_weather_http_response_clear (&resp);
    }

    g_assert_false (cal_weather_http_parse_response (
        "garbage", 7, &resp, &error));
    g_assert_nonnull (error);
    g_clear_error (&error);

    {
        const gchar *truncated =
            "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhi";

        g_assert_false (cal_weather_http_parse_response (
            truncated, strlen (truncated), &resp, &error));
    }
    g_assert_nonnull (error);
    g_clear_error (&error);
}

int
main (int argc, char *argv[])
{
    g_test_init (&argc, &argv, NULL);
    g_test_add_func ("/weather/id-kind", test_id_kind);
    g_test_add_func ("/weather/source-pending", test_source_pending);
    g_test_add_func ("/weather/search-parse", test_search_parse);
    g_test_add_func ("/weather/urls", test_urls);
    g_test_add_func ("/weather/city-parse", test_city_parse);
    g_test_add_func ("/weather/town-parse", test_town_parse);
    g_test_add_func ("/weather/http-parse", test_http_parse);
    return g_test_run ();
}
