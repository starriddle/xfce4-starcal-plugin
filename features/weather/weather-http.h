/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/weather/weather-http.{h,c} - 天气模块轻量 HTTPS 客户端
 *
 * 仅依赖既有 gio-2.0 + glib-networking（GIO 内置 TLS），不引入 libsoup /
 * curl 等新依赖。对 weather.com.cn 只需 GET：浏览器 UA、可选 Referer、
 * 超时、重定向、Content-Length / chunked 解析、响应体大小上限。
 *
 * 网络调用为同步实现，由调用方放进 GTask 工作线程（weather.c 的异步
 * 包装），绝不阻塞主循环；解析部分为纯函数，可离线单测。
 */

#ifndef __CAL_WEATHER_HTTP_H__
#define __CAL_WEATHER_HTTP_H__

#include <gio/gio.h>

G_BEGIN_DECLS

/* 解析后的单次 HTTP 响应（body 已解 chunked 并 NUL 结尾） */
typedef struct
{
    gint   status;          /* HTTP 状态码 */
    gchar *location;        /* Location 头（无则 NULL） */
    gchar *body;            /* 响应体（已转 NUL 结尾，可能为空串） */
    gsize  body_len;
} CalWeatherHttpResponse;

void
cal_weather_http_response_clear (CalWeatherHttpResponse *response);

/* 纯函数：解析原始 HTTP 响应字节（含头与未解码的响应体）。
 * 支持 Content-Length 与 Transfer-Encoding: chunked；不处理压缩
 * （请求固定 Accept-Encoding: identity）。失败返回 FALSE。 */
gboolean
cal_weather_http_parse_response (const gchar *raw, gsize raw_len,
                                 CalWeatherHttpResponse *response,
                                 GError **error);

/* 同步 GET：返回响应体（调用方 g_free；非 2xx / 网络错误返回 NULL 并
 * 设置 error）。referer 为 NULL/空时不发送 Referer 头；自动跟随最多
 * 3 次重定向。调用方应在线程中调用。 */
gchar *
cal_weather_http_get_sync (const gchar *url, const gchar *referer,
                           GCancellable *cancellable, GError **error);

G_END_DECLS

#endif /* !__CAL_WEATHER_HTTP_H__ */
