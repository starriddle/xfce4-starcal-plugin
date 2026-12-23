/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/weather/weather-http.c - 天气模块轻量 HTTPS 客户端实现
 */

#include "weather-http.h"

#include <gio/gio.h>
#include <string.h>

#define WEATHER_HTTP_TIMEOUT_SECONDS 15
#define WEATHER_HTTP_MAX_REDIRECTS   3
#define WEATHER_HTTP_MAX_BYTES       (4 * 1024 * 1024)
#define WEATHER_HTTP_USER_AGENT \
    "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 " \
    "(KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36"

void
cal_weather_http_response_clear (CalWeatherHttpResponse *response)
{
    if (response == NULL)
        return;
    g_clear_pointer (&response->location, g_free);
    g_clear_pointer (&response->body, g_free);
    response->body_len = 0;
    response->status = 0;
}

/* 在 [start, len) 中查找下一个行结束符；返回行内容长度，未找到返回 -1
 * （allow_eof TRUE 时把 len 视作行尾，用于最后一行无换行的响应头），
 * *next 指向下一行起点（CRLF 跳过两字节、LF 跳一字节） */
static gssize
find_line (const gchar *buf, gsize len, gsize start, gsize *next,
           gboolean allow_eof)
{
    gsize i;

    for (i = start; i < len; i++)
    {
        if (buf[i] == '\n')
        {
            gsize line_len = i - start;

            if (line_len > 0 && buf[i - 1] == '\r')
                line_len--;
            *next = i + 1;
            return (gssize) line_len;
        }
    }
    if (allow_eof && start < len)
    {
        gsize line_len = len - start;

        if (line_len > 0 && buf[len - 1] == '\r')
            line_len--;
        *next = len;
        return (gssize) line_len;
    }
    return -1;
}

/* 解 chunked 响应体（raw_body[0..len)，返回新分配的字节数组） */
static gboolean
decode_chunked (const gchar *raw_body, gsize len,
                GByteArray **decoded, GError **error)
{
    GByteArray *out = g_byte_array_new ();
    gsize pos = 0;

    while (TRUE)
    {
        gsize next = 0;
        gssize line_len = find_line (raw_body, len, pos, &next, FALSE);
        gchar *size_str, *semi;
        gint64 chunk_size;

        if (line_len <= 0)
        {
            g_byte_array_unref (out);
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                         "Malformed chunked response");
            return FALSE;
        }
        size_str = g_strndup (raw_body + pos, (gsize) line_len);
        semi = strchr (size_str, ';');
        if (semi != NULL)
            *semi = '\0';
        g_strstrip (size_str);
        chunk_size = g_ascii_strtoll (size_str, NULL, 16);
        g_free (size_str);
        if (chunk_size < 0 || chunk_size > (gint64) (WEATHER_HTTP_MAX_BYTES))
        {
            g_byte_array_unref (out);
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                         "Malformed chunk size");
            return FALSE;
        }
        pos = next;
        if (chunk_size == 0)
            break;                  /* 0 块后允许 trailer，忽略 */
        if ((gsize) chunk_size > len - pos)
        {
            g_byte_array_unref (out);
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                         "Truncated chunked response");
            return FALSE;
        }
        g_byte_array_append (out, (const guint8 *) raw_body + pos,
                             (guint) chunk_size);
        pos += (gsize) chunk_size;
        /* 跳过块尾 CRLF */
        if (pos < len && raw_body[pos] == '\r')
            pos++;
        if (pos < len && raw_body[pos] == '\n')
            pos++;
    }

    *decoded = out;
    return TRUE;
}

gboolean
cal_weather_http_parse_response (const gchar *raw, gsize raw_len,
                                 CalWeatherHttpResponse *response,
                                 GError **error)
{
    gsize header_end = (gsize) -1;
    gsize sep_len = 0;
    gsize pos, next = 0;
    gssize line_len;
    gint status = 0;
    gboolean chunked = FALSE;
    gint64 content_length = -1;
    gchar *location = NULL;
    const gchar *body;
    gsize body_len;

    g_return_val_if_fail (response != NULL, FALSE);
    memset (response, 0, sizeof (*response));

    for (pos = 0; pos + 1 < raw_len; pos++)
    {
        if (pos + 3 < raw_len
            && memcmp (raw + pos, "\r\n\r\n", 4) == 0)
        {
            header_end = pos;
            sep_len = 4;
            break;
        }
        if (raw[pos] == '\n' && raw[pos + 1] == '\n')
        {
            header_end = pos;
            sep_len = 2;
            break;
        }
    }
    if (header_end == (gsize) -1)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Malformed HTTP response (no header terminator)");
        return FALSE;
    }

    /* 状态行 */
    pos = 0;
    line_len = find_line (raw, header_end, pos, &next, TRUE);
    if (line_len < 0 || line_len < 12
        || strncmp (raw, "HTTP/", 5) != 0)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Malformed HTTP status line");
        return FALSE;
    }
    {
        gchar *line = g_strndup (raw, (gsize) line_len);
        gchar *space = strchr (line, ' ');

        if (space == NULL || space[1] == '\0')
        {
            g_free (line);
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                         "Malformed HTTP status line");
            return FALSE;
        }
        status = (gint) g_ascii_strtoll (space + 1, NULL, 10);
        g_free (line);
    }
    if (status < 100 || status > 599)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Invalid HTTP status code");
        return FALSE;
    }
    pos = next;

    /* 响应头（大小写不敏感头名） */
    while (pos < header_end)
    {
        gchar *line, *colon, *name, *value;

        line_len = find_line (raw, header_end, pos, &next, TRUE);
        if (line_len < 0)
            break;
        if (line_len == 0)
        {
            pos = next;
            continue;
        }
        line = g_strndup (raw + pos, (gsize) line_len);
        colon = strchr (line, ':');
        if (colon != NULL)
        {
            *colon = '\0';
            name = g_ascii_strdown (line, -1);
            value = colon + 1;
            while (*value == ' ' || *value == '\t')
                value++;
            g_strchomp (value);
            if (g_strcmp0 (name, "transfer-encoding") == 0)
            {
                gchar *lower = g_ascii_strdown (value, -1);

                if (strstr (lower, "chunked") != NULL)
                    chunked = TRUE;
                g_free (lower);
            }
            else if (g_strcmp0 (name, "content-length") == 0)
            {
                content_length = g_ascii_strtoll (value, NULL, 10);
            }
            else if (g_strcmp0 (name, "location") == 0)
            {
                g_free (location);
                location = g_strdup (value);
            }
            g_free (name);
        }
        g_free (line);
        pos = next;
    }

    body = raw + header_end + sep_len;
    body_len = raw_len - (header_end + sep_len);

    if (chunked)
    {
        GByteArray *decoded = NULL;

        if (!decode_chunked (body, body_len, &decoded, error))
        {
            g_free (location);
            return FALSE;
        }
        response->body_len = decoded->len;
        response->body = g_strndup ((const gchar *) decoded->data,
                                    decoded->len);
        g_byte_array_unref (decoded);
    }
    else if (content_length >= 0)
    {
        if ((gsize) content_length > body_len)
        {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                         "Truncated HTTP response body");
            g_free (location);
            return FALSE;
        }
        response->body_len = (gsize) content_length;
        response->body = g_strndup (body, response->body_len);
    }
    else
    {
        response->body_len = body_len;
        response->body = g_strndup (body, body_len);
    }
    response->status = status;
    response->location = location;
    return TRUE;
}

/* 单次 GET（不跟随重定向） */
static gboolean
http_get_once (const gchar *url, const gchar *referer,
               GCancellable *cancellable,
               CalWeatherHttpResponse *response, GError **error)
{
    GUri *uri = NULL;
    const gchar *scheme, *host, *path, *query;
    gint port;
    gboolean is_https;
    gchar *host_header = NULL;
    gchar *target = NULL;
    GString *request = NULL;
    GSocketClient *client = NULL;
    GSocketConnection *conn = NULL;
    GIOStream *stream = NULL;
    GOutputStream *out = NULL;
    GInputStream *in = NULL;
    GByteArray *raw = NULL;
    gboolean ok = FALSE;

    memset (response, 0, sizeof (*response));
    uri = g_uri_parse (url, G_URI_FLAGS_ENCODED_PATH
                                 | G_URI_FLAGS_ENCODED_QUERY, error);
    if (uri == NULL)
        return FALSE;
    scheme = g_uri_get_scheme (uri);
    host = g_uri_get_host (uri);
    if (scheme == NULL || host == NULL || *host == '\0')
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "Invalid URL");
        g_uri_unref (uri);
        return FALSE;
    }
    is_https = (g_ascii_strcasecmp (scheme, "https") == 0);
    if (!is_https && g_ascii_strcasecmp (scheme, "http") != 0)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                     "Unsupported URL scheme");
        g_uri_unref (uri);
        return FALSE;
    }
    port = g_uri_get_port (uri);
    if (port <= 0)
        port = is_https ? 443 : 80;
    path = g_uri_get_path (uri);
    query = g_uri_get_query (uri);
    if (path == NULL || *path == '\0')
        path = "/";
    if (query != NULL && *query != '\0')
        target = g_strdup_printf ("%s?%s", path, query);
    else
        target = g_strdup (path);

    if ((is_https && port == 443) || (!is_https && port == 80))
    {
        if (strchr (host, ':') != NULL)
            host_header = g_strdup_printf ("[%s]", host);
        else
            host_header = g_strdup (host);
    }
    else
    {
        if (strchr (host, ':') != NULL)
            host_header = g_strdup_printf ("[%s]:%d", host, port);
        else
            host_header = g_strdup_printf ("%s:%d", host, port);
    }

    request = g_string_new (NULL);
    g_string_append_printf (request, "GET %s HTTP/1.1\r\n", target);
    g_string_append_printf (request, "Host: %s\r\n", host_header);
    g_string_append_printf (request, "User-Agent: %s\r\n",
                            WEATHER_HTTP_USER_AGENT);
    g_string_append (request, "Accept: */*\r\n");
    g_string_append (request, "Accept-Encoding: identity\r\n");
    g_string_append (request, "Connection: close\r\n");
    /* weather.com.cn 的 CDN 会拒绝缺少浏览器 Fetch Metadata 的请求
     * （d1 / toy1 实测直接 403；补上以下头后恢复 200，cookie 预热无效）。
     * 与浏览器 XHR/fetch 发出的同站请求头保持一致。 */
    g_string_append (request, "Sec-Fetch-Dest: empty\r\n");
    g_string_append (request, "Sec-Fetch-Mode: cors\r\n");
    g_string_append (request, "Sec-Fetch-Site: same-site\r\n");
    if (referer != NULL && *referer != '\0')
        g_string_append_printf (request, "Referer: %s\r\n", referer);
    g_string_append (request, "\r\n");

    client = g_socket_client_new ();
    g_socket_client_set_timeout (client, WEATHER_HTTP_TIMEOUT_SECONDS);
    conn = g_socket_client_connect_to_host (client, host, (guint16) port,
                                            cancellable, error);
    if (conn == NULL)
        goto out;

    if (is_https)
    {
        GSocketConnectable *identity = g_network_address_new (host, port);
        GIOStream *tls = g_tls_client_connection_new (G_IO_STREAM (conn),
                                                      identity, error);

        g_object_unref (identity);
        if (tls == NULL)
            goto out;
        if (!g_tls_connection_handshake (G_TLS_CONNECTION (tls),
                                         cancellable, error))
        {
            g_object_unref (tls);
            goto out;
        }
        stream = tls;
    }
    else
    {
        stream = G_IO_STREAM (g_object_ref (conn));
    }

    out = g_io_stream_get_output_stream (stream);
    if (!g_output_stream_write_all (out, request->str, request->len,
                                    NULL, cancellable, error))
        goto out;
    if (!g_output_stream_flush (out, cancellable, error))
        goto out;

    in = g_io_stream_get_input_stream (stream);
    raw = g_byte_array_new ();
    while (TRUE)
    {
        guint8 buf[8192];
        gssize n = g_input_stream_read (in, buf, sizeof (buf),
                                        cancellable, error);

        if (n < 0)
            goto out;
        if (n == 0)
            break;
        if (raw->len + (gsize) n > WEATHER_HTTP_MAX_BYTES)
        {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_NO_SPACE,
                         "HTTP response too large");
            goto out;
        }
        g_byte_array_append (raw, buf, (guint) n);
    }

    {
        GByteArray *raw_with_nul = g_byte_array_new ();
        gboolean parsed;

        if (raw->len > 0)
            g_byte_array_append (raw_with_nul, raw->data, raw->len);
        g_byte_array_append (raw_with_nul, (const guint8 *) "", 1);
        parsed = cal_weather_http_parse_response (
            (const gchar *) raw_with_nul->data, raw->len, response, error);
        g_byte_array_unref (raw_with_nul);
        if (!parsed)
            goto out;
    }
    ok = TRUE;

out:
    if (raw != NULL)
        g_byte_array_unref (raw);
    if (stream != NULL)
    {
        g_io_stream_close (stream, NULL, NULL);
        g_object_unref (stream);
    }
    if (conn != NULL)
        g_object_unref (conn);
    if (client != NULL)
        g_object_unref (client);
    if (request != NULL)
        g_string_free (request, TRUE);
    g_free (host_header);
    g_free (target);
    g_uri_unref (uri);
    return ok;
}

static gchar *
weather_http_body_excerpt (const gchar *body)
{
    gchar *excerpt;
    gchar *p;

    if (body == NULL || *body == '\0')
        return g_strdup ("（空响应体）");
    excerpt = g_strndup (body, 512);
    for (p = excerpt; *p != '\0'; p++)
        if (*p == '\r' || *p == '\n' || *p == '\t')
            *p = ' ';
    g_strchomp (excerpt);
    return excerpt;
}

static gchar *
weather_http_get_sync_internal (const gchar *url, const gchar *referer,
                                GCancellable *cancellable, GError **error)
{
    gchar *current;
    guint redirects;

    g_return_val_if_fail (url != NULL, NULL);
    current = g_strdup (url);

    for (redirects = 0; redirects <= WEATHER_HTTP_MAX_REDIRECTS; redirects++)
    {
        CalWeatherHttpResponse response = { 0 };
        gboolean ok;

        ok = http_get_once (current, referer, cancellable, &response, error);
        if (!ok)
        {
            cal_weather_http_response_clear (&response);
            g_free (current);
            return NULL;
        }

        if (response.status >= 300 && response.status < 400
            && response.status != 304
            && response.location != NULL && *response.location != '\0')
        {
            if (redirects == WEATHER_HTTP_MAX_REDIRECTS)
            {
                g_set_error (error, G_IO_ERROR, G_IO_ERROR_TOO_MANY_LINKS,
                             "Too many HTTP redirects");
                cal_weather_http_response_clear (&response);
                g_free (current);
                return NULL;
            }
            {
                gchar *next = g_uri_resolve_relative (
                    current, response.location,
                    G_URI_FLAGS_ENCODED_PATH | G_URI_FLAGS_ENCODED_QUERY,
                    error);

                if (next == NULL)
                {
                    cal_weather_http_response_clear (&response);
                    g_free (current);
                    return NULL;
                }
                g_free (current);
                current = next;
            }
            cal_weather_http_response_clear (&response);
            continue;
        }

        if (response.status < 200 || response.status >= 300)
        {
            gchar *excerpt = weather_http_body_excerpt (response.body);

            g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                         "HTTP request failed with status %d; response: %s",
                         response.status, excerpt);
            g_free (excerpt);
            cal_weather_http_response_clear (&response);
            g_free (current);
            return NULL;
        }

        g_free (current);
        {
            gchar *body = response.body;

            response.body = NULL;
            cal_weather_http_response_clear (&response);
            return body;
        }
    }

    g_free (current);
    return NULL;
}

static gchar *
weather_http_error_detail (const GError *error)
{
    const gchar *domain;

    if (error == NULL)
        return g_strdup ("无返回错误信息");
    domain = error->domain != 0 ? g_quark_to_string (error->domain) : NULL;
    return g_strdup_printf ("错误域=%s，代码=%d，信息=%s",
                            domain != NULL ? domain : "unknown",
                            error->code,
                            error->message != NULL ? error->message
                                                   : "（空）");
}

gchar *
cal_weather_http_get_sync (const gchar *url, const gchar *referer,
                           GCancellable *cancellable, GError **error)
{
    gchar *body;

    g_return_val_if_fail (url != NULL, NULL);
    g_debug ("天气 HTTP 请求开始：GET %s", url);
    body = weather_http_get_sync_internal (url, referer, cancellable, error);
    if (body != NULL)
    {
        g_debug ("天气 HTTP 请求成功：GET %s，响应 %zu 字节",
                 url, strlen (body));
    }
    else
    {
        const GError *gerror = error != NULL ? *error : NULL;
        gchar *detail = weather_http_error_detail (gerror);

        if (gerror != NULL
            && g_error_matches (gerror, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_debug ("天气 HTTP 请求已取消：GET %s，%s", url, detail);
        else
            g_debug ("天气 HTTP 请求失败：GET %s，%s", url, detail);
        g_free (detail);
    }
    return body;
}
