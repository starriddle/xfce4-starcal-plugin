/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/weather/weather.c - weather.com.cn 数据层实现
 */

#include "weather.h"
#include "weather-http.h"

#include <gio/gio.h>
#include <string.h>

/* ── 轻量 JSON 解析器（GLib 无 JSON/GJson；不引入 json-glib）──────── */
/* 支持对象/数组/字符串（含 \uXXXX 与代理对）/数字/布尔/null，
 * 解析到匹配的结尾即停止（可解析 JS 赋值右侧的 JSON 值）。 */

typedef struct JVal JVal;
typedef enum
{
    JVAL_NULL,
    JVAL_BOOL,
    JVAL_NUMBER,
    JVAL_STRING,
    JVAL_ARRAY,
    JVAL_OBJECT
} JValKind;

struct JVal
{
    JValKind kind;
    gboolean boolean;
    gdouble number;
    gchar *string;
    GPtrArray *array;           /* JVal*（free func = jval_free） */
    GHashTable *object;         /* gchar* -> JVal* */
};

typedef struct
{
    const gchar *data;
    gsize len;
    gsize pos;
    gint depth;
    gboolean error;
} JsonParser;

static void jval_free (gpointer data);

static JVal *
jval_new (JValKind kind)
{
    JVal *v = g_slice_new0 (JVal);

    v->kind = kind;
    return v;
}

static void
jval_free (gpointer data)
{
    JVal *v = data;

    if (v == NULL)
        return;
    g_clear_pointer (&v->string, g_free);
    if (v->array != NULL)
        g_ptr_array_unref (v->array);
    if (v->object != NULL)
        g_hash_table_unref (v->object);
    g_slice_free (JVal, v);
}

static void
jp_skip_ws (JsonParser *p)
{
    while (p->pos < p->len)
    {
        gchar c = p->data[p->pos];

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            p->pos++;
        else
            break;
    }
}

static gint
hex_value (gchar c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static gboolean
jp_parse_hex4 (JsonParser *p, guint32 *out)
{
    guint32 value = 0;
    gint i;

    if (p->pos + 4 > p->len)
        return FALSE;
    for (i = 0; i < 4; i++)
    {
        gint h = hex_value (p->data[p->pos + (gsize) i]);

        if (h < 0)
            return FALSE;
        value = (value << 4) | (guint32) h;
    }
    p->pos += 4;
    *out = value;
    return TRUE;
}

static gchar *
jp_parse_string (JsonParser *p)
{
    GString *out;

    if (p->pos >= p->len || p->data[p->pos] != '"')
    {
        p->error = TRUE;
        return NULL;
    }
    p->pos++;
    out = g_string_new (NULL);

    while (p->pos < p->len)
    {
        guchar c = (guchar) p->data[p->pos++];

        if (c == '"')
            return g_string_free (out, FALSE);
        if (c < 0x20)
            break;
        if (c != '\\')
        {
            g_string_append_c (out, (gchar) c);
            continue;
        }
        if (p->pos >= p->len)
            break;
        {
            gchar esc = p->data[p->pos++];

            switch (esc)
            {
            case '"':  g_string_append_c (out, '"');  break;
            case '\\': g_string_append_c (out, '\\'); break;
            case '/':  g_string_append_c (out, '/');  break;
            case 'b':  g_string_append_c (out, '\b'); break;
            case 'f':  g_string_append_c (out, '\f'); break;
            case 'n':  g_string_append_c (out, '\n'); break;
            case 'r':  g_string_append_c (out, '\r'); break;
            case 't':  g_string_append_c (out, '\t'); break;
            case 'u':
            {
                guint32 code;

                if (!jp_parse_hex4 (p, &code))
                {
                    p->error = TRUE;
                    g_string_free (out, TRUE);
                    return NULL;
                }
                if (code >= 0xD800 && code <= 0xDBFF
                    && p->pos + 2 <= p->len
                    && p->data[p->pos] == '\\'
                    && p->data[p->pos + 1] == 'u')
                {
                    gsize saved = p->pos;
                    guint32 low;

                    p->pos += 2;
                    if (jp_parse_hex4 (p, &low)
                        && low >= 0xDC00 && low <= 0xDFFF)
                    {
                        code = 0x10000 + ((code - 0xD800) << 10)
                               + (low - 0xDC00);
                    }
                    else
                    {
                        p->pos = saved;
                        code = 0xFFFD;
                    }
                }
                else if (code >= 0xD800 && code <= 0xDFFF)
                {
                    code = 0xFFFD;
                }
                {
                    gchar buf[8];
                    gint n = g_unichar_to_utf8 ((gunichar) code, buf);

                    g_string_append_len (out, buf, n);
                }
                break;
            }
            default:
                p->error = TRUE;
                g_string_free (out, TRUE);
                return NULL;
            }
        }
    }

    p->error = TRUE;
    g_string_free (out, TRUE);
    return NULL;
}

static gboolean
jp_parse_number (JsonParser *p, gdouble *out)
{
    gsize start = p->pos;
    gchar *token, *end = NULL;

    if (p->pos < p->len && p->data[p->pos] == '-')
        p->pos++;
    if (p->pos >= p->len)
        return FALSE;
    if (p->data[p->pos] == '0')
        p->pos++;
    else if (p->data[p->pos] >= '1' && p->data[p->pos] <= '9')
    {
        while (p->pos < p->len
               && p->data[p->pos] >= '0' && p->data[p->pos] <= '9')
            p->pos++;
    }
    else
        return FALSE;
    if (p->pos < p->len && p->data[p->pos] == '.')
    {
        p->pos++;
        if (p->pos >= p->len
            || p->data[p->pos] < '0' || p->data[p->pos] > '9')
            return FALSE;
        while (p->pos < p->len
               && p->data[p->pos] >= '0' && p->data[p->pos] <= '9')
            p->pos++;
    }
    if (p->pos < p->len
        && (p->data[p->pos] == 'e' || p->data[p->pos] == 'E'))
    {
        p->pos++;
        if (p->pos < p->len
            && (p->data[p->pos] == '+' || p->data[p->pos] == '-'))
            p->pos++;
        if (p->pos >= p->len
            || p->data[p->pos] < '0' || p->data[p->pos] > '9')
            return FALSE;
        while (p->pos < p->len
               && p->data[p->pos] >= '0' && p->data[p->pos] <= '9')
            p->pos++;
    }
    token = g_strndup (p->data + start, p->pos - start);
    *out = g_ascii_strtod (token, &end);
    {
        gboolean ok = (end != NULL && *end == '\0');

        g_free (token);
        return ok;
    }
}

static JVal *jp_parse_value (JsonParser *p);

static JVal *
jp_parse_array (JsonParser *p)
{
    JVal *v;

    if (p->depth >= 64)
    {
        p->error = TRUE;
        return NULL;
    }
    p->depth++;
    p->pos++;                   /* '[' */
    v = jval_new (JVAL_ARRAY);
    v->array = g_ptr_array_new_with_free_func (jval_free);
    jp_skip_ws (p);
    if (p->pos < p->len && p->data[p->pos] == ']')
    {
        p->pos++;
        p->depth--;
        return v;
    }
    while (TRUE)
    {
        JVal *item;

        jp_skip_ws (p);
        item = jp_parse_value (p);
        if (item == NULL || p->error)
        {
            jval_free (v);
            return NULL;
        }
        g_ptr_array_add (v->array, item);
        jp_skip_ws (p);
        if (p->pos >= p->len)
        {
            p->error = TRUE;
            jval_free (v);
            return NULL;
        }
        if (p->data[p->pos] == ',')
        {
            p->pos++;
            continue;
        }
        if (p->data[p->pos] == ']')
        {
            p->pos++;
            p->depth--;
            return v;
        }
        p->error = TRUE;
        jval_free (v);
        return NULL;
    }
}

static JVal *
jp_parse_object (JsonParser *p)
{
    JVal *v;

    if (p->depth >= 64)
    {
        p->error = TRUE;
        return NULL;
    }
    p->depth++;
    p->pos++;                   /* '{' */
    v = jval_new (JVAL_OBJECT);
    v->object = g_hash_table_new_full (g_str_hash, g_str_equal,
                                      g_free, jval_free);
    jp_skip_ws (p);
    if (p->pos < p->len && p->data[p->pos] == '}')
    {
        p->pos++;
        p->depth--;
        return v;
    }
    while (TRUE)
    {
        gchar *key;
        JVal *item;

        jp_skip_ws (p);
        key = jp_parse_string (p);
        if (key == NULL || p->error)
        {
            g_free (key);
            jval_free (v);
            return NULL;
        }
        jp_skip_ws (p);
        if (p->pos >= p->len || p->data[p->pos] != ':')
        {
            p->error = TRUE;
            g_free (key);
            jval_free (v);
            return NULL;
        }
        p->pos++;
        item = jp_parse_value (p);
        if (item == NULL || p->error)
        {
            g_free (key);
            jval_free (v);
            return NULL;
        }
        g_hash_table_replace (v->object, key, item);
        jp_skip_ws (p);
        if (p->pos >= p->len)
        {
            p->error = TRUE;
            jval_free (v);
            return NULL;
        }
        if (p->data[p->pos] == ',')
        {
            p->pos++;
            continue;
        }
        if (p->data[p->pos] == '}')
        {
            p->pos++;
            p->depth--;
            return v;
        }
        p->error = TRUE;
        jval_free (v);
        return NULL;
    }
}

static JVal *
jp_parse_value (JsonParser *p)
{
    gchar c;

    jp_skip_ws (p);
    if (p->pos >= p->len)
    {
        p->error = TRUE;
        return NULL;
    }
    c = p->data[p->pos];
    if (c == '{')
        return jp_parse_object (p);
    if (c == '[')
        return jp_parse_array (p);
    if (c == '"')
    {
        gchar *s = jp_parse_string (p);
        JVal *v;

        if (s == NULL)
            return NULL;
        v = jval_new (JVAL_STRING);
        v->string = s;
        return v;
    }
    if (c == 't' && p->len - p->pos >= 4
        && strncmp (p->data + p->pos, "true", 4) == 0)
    {
        JVal *v = jval_new (JVAL_BOOL);

        p->pos += 4;
        v->boolean = TRUE;
        return v;
    }
    if (c == 'f' && p->len - p->pos >= 5
        && strncmp (p->data + p->pos, "false", 5) == 0)
    {
        JVal *v = jval_new (JVAL_BOOL);

        p->pos += 5;
        v->boolean = FALSE;
        return v;
    }
    if (c == 'n' && p->len - p->pos >= 4
        && strncmp (p->data + p->pos, "null", 4) == 0)
    {
        p->pos += 4;
        return jval_new (JVAL_NULL);
    }
    if (c == '-' || (c >= '0' && c <= '9'))
    {
        JVal *v = jval_new (JVAL_NUMBER);

        if (!jp_parse_number (p, &v->number))
        {
            p->error = TRUE;
            jval_free (v);
            return NULL;
        }
        return v;
    }

    p->error = TRUE;
    return NULL;
}

static JVal *
parse_json_after_marker (const gchar *text, const gchar *marker)
{
    const gchar *pos;
    JsonParser p;

    if (text == NULL || marker == NULL)
        return NULL;
    pos = strstr (text, marker);
    if (pos == NULL)
        return NULL;
    pos += strlen (marker);
    while (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n'
           || *pos == '=')
        pos++;
    p.data = pos;
    p.len = strlen (pos);
    p.pos = 0;
    p.depth = 0;
    p.error = FALSE;
    return jp_parse_value (&p);
}

/* ── JSON 取值助手 ──────────────────────────────────────────────── */

static JVal *
jobj_get (JVal *object, const gchar *key)
{
    if (object == NULL || object->kind != JVAL_OBJECT)
        return NULL;
    return g_hash_table_lookup (object->object, key);
}

static const gchar *
jval_get_string (JVal *object, const gchar *key)
{
    JVal *v = jobj_get (object, key);

    if (v != NULL && v->kind == JVAL_STRING)
        return v->string;
    return NULL;
}

static gchar *
format_number (gdouble number)
{
    gint64 rounded = (gint64) number;

    if ((gdouble) rounded == number)
        return g_strdup_printf ("%" G_GINT64_FORMAT, rounded);
    return g_strdup_printf ("%g", number);
}

/* 取标量（字符串或数字）文本，调用方 g_free；缺失/空串返回 NULL */
static gchar *
jval_get_scalar (JVal *object, const gchar *key)
{
    JVal *v = jobj_get (object, key);

    if (v == NULL)
        return NULL;
    if (v->kind == JVAL_STRING)
    {
        gchar *s = g_strdup (v->string);

        g_strstrip (s);
        if (*s == '\0')
        {
            g_free (s);
            return NULL;
        }
        return s;
    }
    if (v->kind == JVAL_NUMBER)
        return format_number (v->number);
    return NULL;
}

/* 标量文本附加单位（已含单位不重复追加） */
static gchar *
scalar_with_unit (gchar *value, const gchar *unit)
{
    gchar *result;

    if (value == NULL)
        return NULL;
    if (strstr (value, unit) != NULL)
        return value;
    result = g_strdup_printf ("%s%s", value, unit);
    g_free (value);
    return result;
}

/* 拼接方向 + 风力（任一缺失/空则只用另一项） */
static gchar *
combine_wind (const gchar *direction, const gchar *scale)
{
    if (direction != NULL && *direction != '\0'
        && scale != NULL && *scale != '\0')
        return g_strdup_printf ("%s%s", direction, scale);
    if (direction != NULL && *direction != '\0')
        return g_strdup (direction);
    if (scale != NULL && *scale != '\0')
        return g_strdup (scale);
    return NULL;
}

/* 去除风力文本中的空格（乡镇 forecast_default 的 wind 形如 "南风 1级"，
 * 统一展示为 "南风1级"） */
static gchar *
normalize_wind (const gchar *value)
{
    GString *out;
    const gchar *p;

    if (value == NULL)
        return NULL;
    out = g_string_new (NULL);
    for (p = value; *p != '\0'; p++)
    {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            continue;
        g_string_append_c (out, *p);
    }
    if (out->len == 0)
    {
        g_string_free (out, TRUE);
        return NULL;
    }
    return g_string_free (out, FALSE);
}

/* ── 公共辅助 ───────────────────────────────────────────────────── */

gboolean
cal_weather_source_is_pending (const gchar *source)
{
    return g_strcmp0 (source, CAL_WEATHER_SOURCE_OPEN_METEO) == 0
        || g_strcmp0 (source, CAL_WEATHER_SOURCE_WTTR) == 0;
}

CalWeatherKind
cal_weather_id_kind (const gchar *id)
{
    gsize len, i;

    if (id == NULL)
        return CAL_WEATHER_KIND_NONE;
    len = strlen (id);
    if (len != 9 && len != 12)
        return CAL_WEATHER_KIND_NONE;
    for (i = 0; i < len; i++)
    {
        if (id[i] < '0' || id[i] > '9')
            return CAL_WEATHER_KIND_NONE;
    }
    return len == 9 ? CAL_WEATHER_KIND_CITY : CAL_WEATHER_KIND_TOWN;
}

void
cal_weather_location_free (gpointer location)
{
    CalWeatherLocation *loc = location;

    if (loc == NULL)
        return;
    g_free (loc->id);
    g_free (loc->name);
    g_free (loc->parent);
    g_free (loc->province);
    g_slice_free (CalWeatherLocation, loc);
}

gchar *
cal_weather_location_display (const CalWeatherLocation *location)
{
    GString *out;

    if (location == NULL)
        return g_strdup ("");
    out = g_string_new (location->name != NULL ? location->name : "");
    if (location->parent != NULL && *location->parent != '\0'
        && g_strcmp0 (location->parent, location->name) != 0)
        g_string_append_printf (out, " · %s", location->parent);
    if (location->province != NULL && *location->province != '\0'
        && g_strcmp0 (location->province, location->name) != 0
        && g_strcmp0 (location->province, location->parent) != 0)
        g_string_append_printf (out, " · %s", location->province);
    return g_string_free (out, FALSE);
}

/* ── 检索解析与 URL ─────────────────────────────────────────────── */

GPtrArray *
cal_weather_parse_search (const gchar *body)
{
    const gchar *p;
    const gchar *lb;
    JsonParser parser;
    JVal *root;
    GPtrArray *result;
    guint i;

    if (body == NULL)
        return NULL;
    p = body;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    /* 兼容纯 JSONP 风格 `([...])` 与带回调名 `callback([...])` */
    if (*p != '(')
    {
        p = strchr (p, '(');
        if (p == NULL)
            return NULL;
    }
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    lb = strchr (p, '[');
    if (lb == NULL)
    {
        if (strchr (p, ')') != NULL)
            return g_ptr_array_new_with_free_func (cal_weather_location_free);
        return NULL;
    }
    parser.data = lb;
    parser.len = strlen (lb);
    parser.pos = 0;
    parser.depth = 0;
    parser.error = FALSE;
    root = jp_parse_value (&parser);
    if (root == NULL || parser.error || root->kind != JVAL_ARRAY)
    {
        jval_free (root);
        return NULL;
    }

    result = g_ptr_array_new_with_free_func (cal_weather_location_free);
    for (i = 0; i < root->array->len; i++)
    {
        JVal *item = g_ptr_array_index (root->array, i);
        const gchar *ref = jval_get_string (item, "ref");
        gchar **fields;
        guint n;

        if (ref == NULL)
            continue;
        fields = g_strsplit (ref, "~", -1);
        n = g_strv_length (fields);
        if (n >= 3 && cal_weather_id_kind (fields[0]) != CAL_WEATHER_KIND_NONE)
        {
            CalWeatherLocation *loc = g_slice_new0 (CalWeatherLocation);

            loc->id = g_strdup (fields[0]);
            loc->name = g_strdup (fields[2]);
            if (n > 4 && fields[4][0] != '\0')
                loc->parent = g_strdup (fields[4]);
            if (n > 9 && fields[9][0] != '\0')
                loc->province = g_strdup (fields[9]);
            g_ptr_array_add (result, loc);
        }
        g_strfreev (fields);
    }
    jval_free (root);
    return result;
}

gchar *
cal_weather_search_url (const gchar *query)
{
    gchar *escaped = g_uri_escape_string (query != NULL ? query : "",
                                          NULL, FALSE);
    gint64 now_ms = g_get_real_time () / 1000;
    /* callback + _ 时间戳：无此二者时 toy1 的 CDN 常命中缓存并返回空
     * `()`（2026-12-22 实测），带缓存破坏参数后稳定返回候选 */
    gchar *url = g_strdup_printf (
        "https://toy1.weather.com.cn/search?cityname=%s"
        "&callback=success_jsonpCallback&_=%" G_GINT64_FORMAT,
        escaped, now_ms);

    g_free (escaped);
    return url;
}

gchar *
cal_weather_city_sk_url (const gchar *id, gint64 now_ms)
{
    return g_strdup_printf (
        "https://d1.weather.com.cn/sk_2d/%s.html?_=%" G_GINT64_FORMAT,
        id, now_ms);
}

gchar *
cal_weather_city_dingzhi_url (const gchar *id, gint64 now_ms)
{
    return g_strdup_printf (
        "https://d1.weather.com.cn/dingzhi/%s.html?_=%" G_GINT64_FORMAT,
        id, now_ms);
}

gchar *
cal_weather_town_url (const gchar *id)
{
    return g_strdup_printf (
        "https://forecast.weather.com.cn/town/weather1dn/%s.shtml", id);
}

/* ── 数据模型与解析 ─────────────────────────────────────────────── */

CalWeatherData *
cal_weather_data_new (void)
{
    return g_slice_new0 (CalWeatherData);
}

void
cal_weather_data_free (gpointer data)
{
    CalWeatherData *weather = data;

    if (weather == NULL)
        return;
    g_free (weather->location);
    g_free (weather->weather);
    g_free (weather->temperature);
    g_free (weather->temp_high);
    g_free (weather->temp_low);
    g_free (weather->wind);
    g_free (weather->humidity);
    g_free (weather->updated);
    g_free (weather->forecast_weather);
    g_free (weather->forecast_wind);
    g_slice_free (CalWeatherData, weather);
}

/* 接口对象可能直接是字段对象（sk_2d），也可能包一层 weatherinfo（dingzhi） */
static JVal *
unwrap_weatherinfo (JVal *root)
{
    JVal *info;

    if (root == NULL || root->kind != JVAL_OBJECT)
        return NULL;
    info = jobj_get (root, "weatherinfo");
    if (info != NULL && info->kind == JVAL_OBJECT)
        return info;
    return root;
}

gboolean
cal_weather_parse_city (const gchar *sk_body, const gchar *dingzhi_body,
                        const gchar *id, const gchar *fallback_name,
                        CalWeatherData **out, GError **error)
{
    JVal *root;
    JVal *info;
    JVal *dz_root = NULL;
    JVal *dz = NULL;
    CalWeatherData *data;
    const gchar *cityname, *weather, *wd, *ws, *sd, *time_str;

    g_return_val_if_fail (out != NULL, FALSE);
    *out = NULL;
    if (sk_body == NULL || *sk_body == '\0')
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Empty sk_2d response");
        return FALSE;
    }
    root = parse_json_after_marker (sk_body, "var dataSK");
    info = unwrap_weatherinfo (root);
    if (root == NULL || info == NULL)
    {
        jval_free (root);
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Malformed sk_2d response");
        return FALSE;
    }

    data = cal_weather_data_new ();
    data->kind = CAL_WEATHER_KIND_CITY;
    cityname = jval_get_string (info, "cityname");
    if (cityname != NULL && *cityname != '\0')
        data->location = g_strdup (cityname);
    else if (fallback_name != NULL && *fallback_name != '\0')
        data->location = g_strdup (fallback_name);

    weather = jval_get_string (info, "weather");
    if (weather != NULL && *weather != '\0')
        data->weather = g_strdup (weather);
    data->temperature = scalar_with_unit (jval_get_scalar (info, "temp"),
                                          "℃");
    wd = jval_get_string (info, "WD");
    ws = jval_get_string (info, "WS");
    data->wind = combine_wind (wd, ws);
    sd = jval_get_string (info, "SD");
    if (sd != NULL && *sd != '\0')
        data->humidity = scalar_with_unit (g_strdup (sd), "%");
    time_str = jval_get_string (info, "time");
    if (time_str != NULL && *time_str != '\0')
        data->updated = g_strdup (time_str);
    jval_free (root);

    /* 当日预报（高低温/风回退）：解析失败不致命 */
    if (dingzhi_body != NULL && *dingzhi_body != '\0')
    {
        gchar *marker = (id != NULL)
            ? g_strdup_printf ("var cityDZ%s", id)
            : g_strdup ("var cityDZ");

        dz_root = parse_json_after_marker (dingzhi_body, marker);
        if (dz_root == NULL || dz_root->kind != JVAL_OBJECT)
        {
            jval_free (dz_root);
            dz_root = parse_json_after_marker (dingzhi_body, "var cityDZ");
        }
        g_free (marker);
        dz = unwrap_weatherinfo (dz_root);
    }
    if (dz != NULL)
    {
        data->temp_high = scalar_with_unit (jval_get_scalar (dz, "temp"),
                                            "℃");
        data->temp_low = scalar_with_unit (jval_get_scalar (dz, "tempn"),
                                           "℃");
        weather = jval_get_string (dz, "weather");
        if (weather != NULL && *weather != '\0')
            data->forecast_weather = g_strdup (weather);
        wd = jval_get_string (dz, "wd");
        ws = jval_get_string (dz, "ws");
        data->forecast_wind = combine_wind (wd, ws);
        if (data->weather == NULL && data->forecast_weather != NULL)
            data->weather = g_strdup (data->forecast_weather);
        if (data->wind == NULL && data->forecast_wind != NULL)
            data->wind = g_strdup (data->forecast_wind);
    }
    jval_free (dz_root);

    *out = data;
    return TRUE;
}

/* 从乡镇页面取最后一个 .areaSelect（离当前页面最近的面包屑叶子）的
 * <a href="#">名称</a> */
static gchar *
extract_town_location (const gchar *html)
{
    const gchar *area = html;
    const gchar *last = NULL;
    const gchar *a, *gt, *close;
    gchar *name;

    while ((area = strstr (area, "areaSelect")) != NULL)
    {
        last = area;
        area += strlen ("areaSelect");
    }
    if (last == NULL)
        return NULL;
    a = strstr (last, "<a");
    if (a == NULL)
        return NULL;
    gt = strchr (a, '>');
    if (gt == NULL)
        return NULL;
    close = strstr (gt + 1, "</a>");
    if (close == NULL)
        return NULL;
    name = g_strndup (gt + 1, (gsize) (close - (gt + 1)));
    g_strstrip (name);
    if (*name == '\0')
    {
        g_free (name);
        return NULL;
    }
    return name;
}

gboolean
cal_weather_parse_town (const gchar *html, const gchar *fallback_name,
                        CalWeatherData **out, GError **error)
{
    JVal *root;
    CalWeatherData *data;
    const gchar *weather, *wind, *time_str;
    gchar *location;

    g_return_val_if_fail (out != NULL, FALSE);
    *out = NULL;
    if (html == NULL || *html == '\0')
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Empty town weather page");
        return FALSE;
    }
    root = parse_json_after_marker (html, "forecast_default");
    if (root == NULL || root->kind != JVAL_OBJECT)
    {
        jval_free (root);
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Malformed town weather page");
        return FALSE;
    }

    data = cal_weather_data_new ();
    data->kind = CAL_WEATHER_KIND_TOWN;
    location = extract_town_location (html);
    if (location == NULL && fallback_name != NULL && *fallback_name != '\0')
        location = g_strdup (fallback_name);
    data->location = location;
    weather = jval_get_string (root, "weather");
    if (weather != NULL && *weather != '\0')
        data->weather = g_strdup (weather);
    data->temperature = scalar_with_unit (jval_get_scalar (root, "temp"),
                                          "℃");
    data->temp_high = scalar_with_unit (jval_get_scalar (root, "maxTemp"),
                                        "℃");
    data->temp_low = scalar_with_unit (jval_get_scalar (root, "minTemp"),
                                       "℃");
    wind = jval_get_string (root, "wind");
    if (wind != NULL && *wind != '\0')
        data->wind = normalize_wind (wind);
    data->humidity = scalar_with_unit (jval_get_scalar (root, "humidity"),
                                       "%");
    time_str = jval_get_string (root, "time");
    if (time_str != NULL && *time_str != '\0')
        data->updated = g_strdup (time_str);
    jval_free (root);
    if (data->weather == NULL && data->temperature == NULL
        && data->temp_high == NULL && data->temp_low == NULL)
    {
        /* 部分街道/乡镇页面 forecast_default 为空对象（{}），视为无数据 */
        cal_weather_data_free (data);
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "Empty town weather data");
        return FALSE;
    }
    *out = data;
    return TRUE;
}

/* ── 日志辅助 ───────────────────────────────────────────────────── */

static gchar *
weather_error_detail (const GError *error)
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

static gchar *
weather_body_excerpt (const gchar *body)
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

/* 设置串形如 "周浦镇 · 浦东新区 · 上海"（乡镇・城市・省份）；回退上级
 * 区县时去掉首段乡镇，保留 "浦东新区 · 上海" 作为日志/兜底显示名，
 * 避免把原乡镇名误标到上级请求上 */
static gchar *
weather_parent_display_name (const gchar *city)
{
    gchar **parts;
    guint n;
    gchar *name;

    if (city == NULL || *city == '\0')
        return g_strdup ("");
    parts = g_strsplit (city, " · ", -1);
    n = g_strv_length (parts);
    name = n >= 2 ? g_strjoinv (" · ", parts + 1) : g_strdup (city);
    g_strfreev (parts);
    return name;
}

/* ── 异步检索/拉取（GTask 工作线程）────────────────────────────── */

typedef struct
{
    gchar *query;
} WeatherSearchTask;

typedef struct
{
    gchar *id;
    gchar *fallback_name;
} WeatherFetchTask;

static void
search_task_free (gpointer data)
{
    WeatherSearchTask *task = data;

    if (task == NULL)
        return;
    g_free (task->query);
    g_free (task);
}

static void
fetch_task_free (gpointer data)
{
    WeatherFetchTask *task = data;

    if (task == NULL)
        return;
    g_free (task->id);
    g_free (task->fallback_name);
    g_free (task);
}

static void
search_task_thread (GTask *task, gpointer source_object, gpointer task_data,
                    GCancellable *cancellable)
{
    WeatherSearchTask *st = task_data;
    GError *error = NULL;
    gchar *url, *body;
    GPtrArray *results;
    const gchar *query = st->query != NULL ? st->query : "";

    (void) source_object;
    url = cal_weather_search_url (st->query);
    body = cal_weather_http_get_sync (url, CAL_WEATHER_REFERER, cancellable,
                                      &error);
    if (body == NULL)
    {
        gchar *detail = weather_error_detail (error);

        if (error != NULL
            && g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_info ("天气城市检索已取消：query=\"%s\"，请求地址=%s，%s",
                    query, url, detail);
        else
            g_critical ("天气城市检索失败：query=\"%s\"，请求地址=%s，%s",
                        query, url, detail);
        g_free (detail);
        g_free (url);
        g_task_return_error (task, error);
        return;
    }
    if (g_cancellable_is_cancelled (cancellable))
    {
        g_info ("天气城市检索已取消：query=\"%s\"，请求地址=%s",
                query, url);
        g_free (body);
        g_free (url);
        g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_CANCELLED,
                                 "Cancelled");
        return;
    }
    results = cal_weather_parse_search (body);
    if (results == NULL)
    {
        gchar *excerpt = weather_body_excerpt (body);

        g_critical ("天气城市检索失败：query=\"%s\"，请求地址=%s，解析失败"
                    "（响应内容：%s）", query, url, excerpt);
        g_free (excerpt);
        g_free (body);
        g_free (url);
        g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                 "Malformed weather search response");
        return;
    }
    if (results->len == 0)
    {
        gchar *excerpt = weather_body_excerpt (body);

        g_warning ("天气城市检索无结果：query=\"%s\"，请求地址=%s，返回 0 个"
                   "候选（响应内容：%s）", query, url, excerpt);
        g_free (excerpt);
    }
    else
    {
        g_info ("天气城市检索成功：query=\"%s\"，请求地址=%s，返回 %u 个候选",
                query, url, results->len);
    }
    g_free (body);
    g_free (url);
    g_task_return_pointer (task, results,
                           (GDestroyNotify) g_ptr_array_unref);
}

void
cal_weather_search_async (const gchar *query,
                          GCancellable *cancellable,
                          GAsyncReadyCallback callback,
                          gpointer user_data)
{
    GTask *task;
    WeatherSearchTask *st;

    g_debug ("天气城市检索开始：query=\"%s\"",
             query != NULL ? query : "");
    task = g_task_new (NULL, cancellable, callback, user_data);
    g_task_set_source_tag (task, (gpointer) cal_weather_search_async);
    st = g_new0 (WeatherSearchTask, 1);
    st->query = g_strdup (query != NULL ? query : "");
    g_task_set_task_data (task, st, search_task_free);
    g_task_run_in_thread (task, search_task_thread);
    g_object_unref (task);
}

GPtrArray *
cal_weather_search_finish (GAsyncResult *result, GError **error)
{
    g_return_val_if_fail (G_IS_TASK (result), NULL);
    if (g_task_get_source_tag (G_TASK (result))
        != (gpointer) cal_weather_search_async)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                     "Invalid async result");
        return NULL;
    }
    return g_task_propagate_pointer (G_TASK (result), error);
}

/* 拉取 9 位城市/区县数据：sk_2d 实况 + dingzhi 预报 */
static gboolean
fetch_city_data (const gchar *id, const gchar *fallback_name,
                 GCancellable *cancellable, CalWeatherData **out,
                 GError **error)
{
    gint64 now_ms = g_get_real_time () / 1000;
    gchar *sk_url = cal_weather_city_sk_url (id, now_ms);
    gchar *sk_body = cal_weather_http_get_sync (sk_url, CAL_WEATHER_REFERER,
                                                cancellable, error);
    gchar *dz_url = NULL, *dz_body = NULL;
    GError *dz_error = NULL;
    gboolean ok = FALSE;
    const gchar *sid = id != NULL ? id : "";
    const gchar *name = fallback_name != NULL ? fallback_name : "";
    gchar *detail;

    if (sk_body == NULL)
    {
        detail = weather_error_detail (error != NULL ? *error : NULL);
        if (error != NULL && *error != NULL
            && g_error_matches (*error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_info ("天气请求已取消：id=%s，名称=\"%s\"，请求地址=%s，%s",
                    sid, name, sk_url, detail);
        else
            g_critical ("天气请求失败：id=%s，名称=\"%s\"，请求地址=%s，%s",
                        sid, name, sk_url, detail);
        g_free (detail);
        g_free (sk_url);
        return FALSE;
    }
    dz_url = cal_weather_city_dingzhi_url (id, now_ms);
    dz_body = cal_weather_http_get_sync (dz_url, CAL_WEATHER_REFERER,
                                         cancellable, &dz_error);
    if (dz_body == NULL && dz_error != NULL
        && !g_error_matches (dz_error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    {
        detail = weather_error_detail (dz_error);
        g_warning ("天气预报接口请求失败（已忽略，继续使用实况数据）：id=%s，"
                   "名称=\"%s\"，请求地址=%s，%s",
                   sid, name, dz_url, detail);
        g_free (detail);
    }
    g_clear_error (&dz_error);
    if (g_cancellable_is_cancelled (cancellable))
    {
        g_info ("天气请求已取消：id=%s，名称=\"%s\"，实况地址=%s，预报地址=%s",
                sid, name, sk_url, dz_url);
        g_free (sk_body);
        g_free (dz_body);
        g_free (sk_url);
        g_free (dz_url);
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Cancelled");
        return FALSE;
    }
    ok = cal_weather_parse_city (sk_body, dz_body, id, fallback_name,
                                 out, error);
    if (ok)
    {
        CalWeatherData *city = out != NULL ? *out : NULL;

        g_info ("天气请求成功：id=%s，名称=\"%s\"，实况地址=%s，预报地址=%s，"
                "位置=\"%s\"，天气=\"%s\"，温度=\"%s\"，更新时间=\"%s\"",
                sid, name, sk_url, dz_url,
                city != NULL && city->location != NULL
                    ? city->location : "",
                city != NULL && city->weather != NULL ? city->weather : "",
                city != NULL && city->temperature != NULL
                    ? city->temperature : "",
                city != NULL && city->updated != NULL ? city->updated : "");
    }
    else
    {
        gchar *excerpt = weather_body_excerpt (sk_body);

        detail = weather_error_detail (error != NULL ? *error : NULL);
        g_critical ("天气请求失败：id=%s，名称=\"%s\"，实况地址=%s，预报地址=%s，"
                    "解析失败：%s（响应内容：%s）",
                    sid, name, sk_url, dz_url, detail, excerpt);
        g_free (detail);
        g_free (excerpt);
    }
    g_free (sk_body);
    g_free (dz_body);
    g_free (sk_url);
    g_free (dz_url);
    return ok;
}

static void
fetch_task_thread (GTask *task, gpointer source_object, gpointer task_data,
                   GCancellable *cancellable)
{
    WeatherFetchTask *ft = task_data;
    CalWeatherKind kind;
    GError *error = NULL;
    CalWeatherData *data = NULL;
    gboolean ok = FALSE;

    (void) source_object;
    kind = cal_weather_id_kind (ft->id);
    if (kind == CAL_WEATHER_KIND_TOWN)
    {
        gchar *url = cal_weather_town_url (ft->id);
        gchar *body = cal_weather_http_get_sync (url, NULL, cancellable,
                                                 &error);

        if (body == NULL)
        {
            gchar *detail = weather_error_detail (error);

            if (error != NULL
                && g_error_matches (error, G_IO_ERROR,
                                    G_IO_ERROR_CANCELLED))
                g_info ("天气请求已取消：id=%s，名称=\"%s\"，请求地址=%s，%s",
                        ft->id, ft->fallback_name, url, detail);
            else
                g_critical ("天气请求失败：id=%s，名称=\"%s\"，请求地址=%s，%s",
                            ft->id, ft->fallback_name, url, detail);
            g_free (detail);
        }
        else
        {
            ok = cal_weather_parse_town (body, ft->fallback_name, &data,
                                         &error);
            if (ok)
            {
                g_info ("天气请求成功：id=%s，名称=\"%s\"，请求地址=%s，"
                        "位置=\"%s\"，天气=\"%s\"，温度=\"%s\"，更新时间=\"%s\"",
                        ft->id, ft->fallback_name, url,
                        data != NULL && data->location != NULL
                            ? data->location : "",
                        data != NULL && data->weather != NULL
                            ? data->weather : "",
                        data != NULL && data->temperature != NULL
                            ? data->temperature : "",
                        data != NULL && data->updated != NULL
                            ? data->updated : "");
            }
            else
            {
                gchar *detail = weather_error_detail (error);
                const gchar *hint =
                    g_cancellable_is_cancelled (cancellable)
                        ? "；请求已取消" : "；将回退到上级区县";

                if (error != NULL && error->message != NULL
                    && strstr (error->message,
                               "Empty town weather data") != NULL)
                    g_warning ("天气请求失败：id=%s，名称=\"%s\"，请求地址=%s，"
                               "页面返回的天气数据为空（%s）%s",
                               ft->id, ft->fallback_name, url, detail, hint);
                else
                    g_warning ("天气请求失败：id=%s，名称=\"%s\"，请求地址=%s，"
                               "解析失败（%s）%s",
                               ft->id, ft->fallback_name, url, detail, hint);
                g_free (detail);
            }
            g_free (body);
        }
        /* 部分街道页面 forecast_default 为空：回退到上级区县（12 位 ID
         * 前 9 位即父级 9 位城市/区县 ID）的 sk_2d + dingzhi 数据 */
        if (!ok && !g_cancellable_is_cancelled (cancellable)
            && ft->id != NULL && strlen (ft->id) == 12)
        {
            gchar *parent = g_strndup (ft->id, 9);

            if (cal_weather_id_kind (parent) == CAL_WEATHER_KIND_CITY)
            {
                gchar *parent_name = weather_parent_display_name (
                    ft->fallback_name);

                g_clear_error (&error);
                cal_weather_data_free (data);
                data = NULL;
                ok = fetch_city_data (parent, parent_name, cancellable,
                                      &data, &error);
                if (ok && data != NULL)
                    data->is_fallback = TRUE;
                g_free (parent_name);
            }
            g_free (parent);
        }
        g_free (url);
    }
    else if (kind == CAL_WEATHER_KIND_CITY)
    {
        ok = fetch_city_data (ft->id, ft->fallback_name, cancellable,
                              &data, &error);
    }
    else
    {
        g_set_error (&error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "Invalid weather location id: %s", ft->id);
        g_critical ("天气请求失败：id=%s，名称=\"%s\"，%s",
                    ft->id, ft->fallback_name, error->message);
    }

    if (ok && data != NULL)
        g_task_return_pointer (task, data,
                               (GDestroyNotify) cal_weather_data_free);
    else
    {
        cal_weather_data_free (data);
        if (error == NULL)
        {
            g_set_error (&error, G_IO_ERROR, G_IO_ERROR_FAILED,
                         "Failed to fetch weather");
            g_critical ("天气请求失败：id=%s，名称=\"%s\"，%s",
                        ft->id, ft->fallback_name, error->message);
        }
        g_task_return_error (task, error);
    }
}

void
cal_weather_fetch_async (const gchar *id, const gchar *fallback_name,
                         GCancellable *cancellable,
                         GAsyncReadyCallback callback,
                         gpointer user_data)
{
    GTask *task;
    WeatherFetchTask *ft;

    g_debug ("天气请求开始：id=%s，名称=\"%s\"",
             id != NULL ? id : "",
             fallback_name != NULL ? fallback_name : "");
    task = g_task_new (NULL, cancellable, callback, user_data);
    g_task_set_source_tag (task, (gpointer) cal_weather_fetch_async);
    ft = g_new0 (WeatherFetchTask, 1);
    ft->id = g_strdup (id != NULL ? id : "");
    ft->fallback_name = g_strdup (fallback_name != NULL ? fallback_name : "");
    g_task_set_task_data (task, ft, fetch_task_free);
    g_task_run_in_thread (task, fetch_task_thread);
    g_object_unref (task);
}

CalWeatherData *
cal_weather_fetch_finish (GAsyncResult *result, GError **error)
{
    g_return_val_if_fail (G_IS_TASK (result), NULL);
    if (g_task_get_source_tag (G_TASK (result))
        != (gpointer) cal_weather_fetch_async)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                     "Invalid async result");
        return NULL;
    }
    return g_task_propagate_pointer (G_TASK (result), error);
}
