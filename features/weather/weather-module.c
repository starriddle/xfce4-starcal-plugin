/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/weather/weather-module.c - 天气弹窗模块（feature provider）
 *
 * 右栏 R:2（默认不出现，需在弹窗布局勾选）。weather-source 为
 * weather-com-cn 时拉取天气：城市/区县实况取 sk_2d、预报取 dingzhi，
 * 乡镇取乡镇页面内嵌 forecast_default（无独立预报天气/风向风力）；展示三行：
 *   位置（更新时间）（位置来自设置城市信息：乡镇・城市・省份，无乡镇则 城市・省份；
 *     乡镇空数据回退上级区县时显示实际上级城市信息）
 *   天气实况：{天气}・{当前温度}・湿度{湿度%}・{风向风力}
 *   天气预报：{天气}・{最高温度} ~ {最低温度}・{风向风力}
 *
 * 生命周期：set_active(TRUE) 启动 15 分钟刷新定时器并按缓存是否过期
 * 拉取；set_active(FALSE) 取消在途请求、移除定时器、保留缓存。异步
 * 回调持内容部件引用，经代数与 destroyed 标志丢弃过期/销毁结果。
 */

#include "weather-module.h"
#include "weather.h"
#include "../../panel-plugin/settings-store.h"

#include <gtk/gtk.h>
#include <glib/gi18n.h>

#define WEATHER_REFRESH_SECONDS 900
#define WEATHER_STALE_US (G_GINT64_CONSTANT (900) * G_GINT64_CONSTANT (1000000))

typedef struct
{
    CalSettingsStore *store;
    GtkWidget *box;
    GtkWidget *line1;
    GtkWidget *line2;
    GtkWidget *line3;
    gboolean active;
    gboolean destroyed;
    gboolean loading;
    gboolean has_error;
    guint refresh_timer;
    GCancellable *cancellable;
    guint generation;
    CalWeatherData *data;
    gchar *cache_key;
    gint64 fetched_at_us;
} WeatherState;

static WeatherState *
weather_state_get (GtkWidget *widget)
{
    if (widget == NULL)
        return NULL;
    return g_object_get_data (G_OBJECT (widget), "cal-weather");
}

static void
weather_cancel_inflight (WeatherState *state)
{
    if (state->cancellable != NULL)
    {
        g_cancellable_cancel (state->cancellable);
        g_clear_object (&state->cancellable);
    }
    state->generation++;
    state->loading = FALSE;
}

static void
weather_clear_cache (WeatherState *state)
{
    if (state->data != NULL)
    {
        cal_weather_data_free (state->data);
        state->data = NULL;
    }
    g_clear_pointer (&state->cache_key, g_free);
    state->fetched_at_us = 0;
    state->has_error = FALSE;
}

/* ── 渲染 ───────────────────────────────────────────────────────── */

/* 位置：把设置候选显示串的 " · " 换成全角中点 "・"，不显示更新时间 */
static gchar *
weather_format_location (const gchar *city)
{
    GString *out;
    const gchar *p;

    if (city == NULL || *city == '\0')
        return g_strdup ("");
    out = g_string_new (NULL);
    p = city;
    while (*p != '\0')
    {
        if (g_str_has_prefix (p, " · "))
        {
            g_string_append (out, "・");
            p += strlen (" · ");
        }
        else
        {
            g_string_append_c (out, *p);
            p++;
        }
    }
    return g_string_free (out, FALSE);
}

static void
weather_append_part (GString *out, const gchar *part)
{
    if (part == NULL || *part == '\0')
        return;
    if (out->len > 0)
        g_string_append (out, "・");
    g_string_append (out, part);
}

/* 回退时取实际位置：设置串（如 "斜土路街道 · 徐汇 · 上海"）中从实际
 * 上级城市名对应的段起拼接（→ "徐汇・上海"）；找不到则只用接口位置名 */
static gchar *
weather_format_fallback_location (const gchar *settings_city,
                                  const gchar *api_location)
{
    gchar **parts;
    guint n, i, start = 0;
    gboolean found = FALSE;
    GString *out;

    if (api_location == NULL || *api_location == '\0')
        return weather_format_location (settings_city);
    parts = (settings_city != NULL)
        ? g_strsplit (settings_city, " · ", -1) : NULL;
    n = parts != NULL ? g_strv_length (parts) : 0;
    for (i = 0; i < n; i++)
    {
        if (g_strcmp0 (parts[i], api_location) == 0)
        {
            start = i;
            found = TRUE;
            break;
        }
    }
    if (!found)
    {
        g_strfreev (parts);
        return g_strdup (api_location);
    }
    out = g_string_new (parts[start]);
    for (i = start + 1; i < n; i++)
    {
        if (parts[i][0] != '\0' && g_strcmp0 (parts[i], parts[i - 1]) != 0)
            g_string_append_printf (out, "・%s", parts[i]);
    }
    g_strfreev (parts);
    return g_string_free (out, FALSE);
}

static gchar *
weather_format_line1 (const CalWeatherData *data, const gchar *fallback_city)
{
    gchar *location;

    if (data != NULL && data->is_fallback
        && data->location != NULL && *data->location != '\0')
        location = weather_format_fallback_location (fallback_city,
                                                     data->location);
    else
        location = weather_format_location (fallback_city);
    if (data != NULL && data->updated != NULL && *data->updated != '\0')
    {
        gchar *with_time = g_strdup_printf ("%s（%s）", location,
                                            data->updated);

        g_free (location);
        return with_time;
    }
    return location;
}

static gchar *
weather_format_line2 (const CalWeatherData *data)
{
    GString *out;
    GString *parts;

    if (data == NULL)
        return g_strdup ("");
    parts = g_string_new (NULL);
    weather_append_part (parts, data->weather);
    weather_append_part (parts, data->temperature);
    if (data->humidity != NULL && *data->humidity != '\0')
    {
        gchar *humidity = g_strdup_printf ("湿度%s", data->humidity);

        weather_append_part (parts, humidity);
        g_free (humidity);
    }
    weather_append_part (parts, data->wind);
    out = g_string_new ("天气实况：");
    g_string_append (out, parts->str);
    g_string_free (parts, TRUE);
    return g_string_free (out, FALSE);
}

static gchar *
weather_format_line3 (const CalWeatherData *data)
{
    GString *out;
    GString *parts;

    if (data == NULL)
        return g_strdup ("");
    parts = g_string_new (NULL);
    weather_append_part (parts, data->forecast_weather);
    if ((data->temp_high != NULL && *data->temp_high != '\0')
        || (data->temp_low != NULL && *data->temp_low != '\0'))
    {
        gboolean have_high = data->temp_high != NULL && *data->temp_high != '\0';
        gboolean have_low = data->temp_low != NULL && *data->temp_low != '\0';
        gchar *range;

        if (have_high && have_low)
            range = g_strdup_printf ("%s ~ %s", data->temp_high,
                                     data->temp_low);
        else
            range = g_strdup (have_high ? data->temp_high : data->temp_low);
        weather_append_part (parts, range);
        g_free (range);
    }
    weather_append_part (parts, data->forecast_wind);
    if (parts->len == 0)
        return g_string_free (parts, TRUE);
    out = g_string_new ("天气预报：");
    g_string_append (out, parts->str);
    g_string_free (parts, TRUE);
    return g_string_free (out, FALSE);
}

static void
weather_set_line (GtkWidget *label, const gchar *text)
{
    gtk_label_set_text (GTK_LABEL (label), text != NULL ? text : "");
    if (text != NULL && *text != '\0')
        gtk_widget_show (label);
    else
        gtk_widget_hide (label);
}

static void
weather_set_lines (WeatherState *state, const gchar *line1,
                   const gchar *line2, const gchar *line3)
{
    weather_set_line (state->line1, line1);
    weather_set_line (state->line2, line2);
    weather_set_line (state->line3, line3);
}

static void
weather_render (WeatherState *state)
{
    const gchar *source;
    const gchar *city = NULL;
    const gchar *city_id = NULL;

    if (state == NULL || state->destroyed)
        return;
    source = state->store != NULL
                 ? cal_settings_store_get_weather_source (state->store)
                 : CAL_WEATHER_SOURCE_DEFAULT;
    if (state->store != NULL)
    {
        city = cal_settings_store_get_weather_city (state->store);
        city_id = cal_settings_store_get_weather_city_id (state->store);
    }
    if (cal_weather_source_is_pending (source))
    {
        weather_set_lines (state,
                           _ ("This weather source is not implemented yet"),
                           NULL, NULL);
        return;
    }
    if ((city == NULL || *city == '\0')
        && (city_id == NULL || *city_id == '\0'))
    {
        weather_set_lines (state, _ ("Set a city in settings"), NULL, NULL);
        return;
    }
    if (state->data != NULL)
    {
        gchar *line1 = weather_format_line1 (state->data, city);
        gchar *line2 = weather_format_line2 (state->data);
        gchar *line3 = weather_format_line3 (state->data);

        weather_set_lines (state, line1, line2, line3);
        g_free (line1);
        g_free (line2);
        g_free (line3);
        return;
    }
    if (state->loading)
    {
        weather_set_lines (state, _ ("Loading weather…"), NULL, NULL);
        return;
    }
    if (state->has_error)
    {
        weather_set_lines (state, _ ("Unable to fetch weather"), NULL, NULL);
        return;
    }
    weather_set_lines (state, city != NULL ? city : "", NULL, NULL);
}

/* ── 异步请求 ───────────────────────────────────────────────────── */

typedef struct
{
    GObject *owner;             /* 内容部件引用（防销毁后回调悬空） */
    guint generation;
    gchar *cache_key;
} WeatherFetchCtx;

typedef struct
{
    GObject *owner;
    guint generation;
    gchar *query;               /* 检索词（用于精确匹配候选） */
    gchar *cache_key;
} WeatherSearchCtx;

static void weather_fetch_done (GObject *source, GAsyncResult *result,
                                gpointer user_data);

static void
weather_start_fetch (WeatherState *state, const gchar *id,
                     const gchar *fallback_name, const gchar *key)
{
    WeatherFetchCtx *ctx = g_new0 (WeatherFetchCtx, 1);

    ctx->owner = g_object_ref (G_OBJECT (state->box));
    ctx->generation = state->generation;
    ctx->cache_key = g_strdup (key);
    cal_weather_fetch_async (id, fallback_name, state->cancellable,
                             weather_fetch_done, ctx);
}

static gboolean
weather_location_matches (const CalWeatherLocation *loc, const gchar *text)
{
    gchar *display;
    gboolean match;

    if (loc == NULL || text == NULL)
        return FALSE;
    if (g_strcmp0 (loc->name, text) == 0)
        return TRUE;
    display = cal_weather_location_display (loc);
    match = (g_strcmp0 (display, text) == 0);
    g_free (display);
    return match;
}

static void
weather_search_done (GObject *source, GAsyncResult *result, gpointer user_data)
{
    WeatherSearchCtx *ctx = user_data;
    WeatherState *state = weather_state_get (GTK_WIDGET (ctx->owner));
    GError *error = NULL;
    GPtrArray *results;
    CalWeatherLocation *picked = NULL;
    guint i;

    (void) source;
    results = cal_weather_search_finish (result, &error);
    if (state == NULL || state->destroyed
        || ctx->generation != state->generation)
    {
        g_clear_error (&error);
        if (results != NULL)
            g_ptr_array_unref (results);
        g_clear_object (&ctx->owner);
        g_free (ctx->query);
        g_free (ctx->cache_key);
        g_free (ctx);
        return;
    }

    if (results != NULL)
    {
        for (i = 0; i < results->len; i++)
        {
            CalWeatherLocation *loc = g_ptr_array_index (results, i);

            if (weather_location_matches (loc, ctx->query))
            {
                picked = loc;
                break;
            }
        }
        if (picked == NULL && results->len > 0)
            picked = g_ptr_array_index (results, 0);
    }

    if (picked == NULL)
    {
        g_clear_error (&error);
        state->loading = FALSE;
        state->has_error = TRUE;
        g_clear_object (&state->cancellable);
        weather_render (state);
        if (results != NULL)
            g_ptr_array_unref (results);
        g_clear_object (&ctx->owner);
        g_free (ctx->query);
        g_free (ctx->cache_key);
        g_free (ctx);
        return;
    }

    {
        WeatherFetchCtx *fetch_ctx = g_new0 (WeatherFetchCtx, 1);

        fetch_ctx->owner = g_object_ref (ctx->owner);
        fetch_ctx->generation = ctx->generation;
        fetch_ctx->cache_key = g_strdup (ctx->cache_key);
        cal_weather_fetch_async (picked->id, picked->name,
                                 state->cancellable,
                                 weather_fetch_done, fetch_ctx);
    }
    g_clear_error (&error);
    g_ptr_array_unref (results);
    g_clear_object (&ctx->owner);
    g_free (ctx->query);
    g_free (ctx->cache_key);
    g_free (ctx);
}

static void
weather_fetch_done (GObject *source, GAsyncResult *result, gpointer user_data)
{
    WeatherFetchCtx *ctx = user_data;
    WeatherState *state = weather_state_get (GTK_WIDGET (ctx->owner));
    GError *error = NULL;
    CalWeatherData *data;

    (void) source;
    data = cal_weather_fetch_finish (result, &error);
    if (state == NULL || state->destroyed
        || ctx->generation != state->generation)
    {
        cal_weather_data_free (data);
        g_clear_error (&error);
        g_clear_object (&ctx->owner);
        g_free (ctx->cache_key);
        g_free (ctx);
        return;
    }

    state->loading = FALSE;
    g_clear_object (&state->cancellable);
    if (data != NULL)
    {
        weather_clear_cache (state);
        state->data = data;
        state->cache_key = g_strdup (ctx->cache_key);
        state->fetched_at_us = g_get_monotonic_time ();
        state->has_error = FALSE;
        weather_render (state);
    }
    else
    {
        state->has_error = TRUE;
        g_clear_error (&error);
        weather_render (state);
    }
    g_clear_object (&ctx->owner);
    g_free (ctx->cache_key);
    g_free (ctx);
}

/* ── 刷新与配置驱动 ─────────────────────────────────────────────── */

static void
weather_refresh (WeatherState *state, gboolean force)
{
    const gchar *source;
    const gchar *city = NULL;
    const gchar *city_id = NULL;
    gchar *key;
    gint64 now;

    if (state == NULL || state->destroyed || !state->active
        || state->store == NULL)
        return;
    source = cal_settings_store_get_weather_source (state->store);
    if (cal_weather_source_is_pending (source))
    {
        weather_render (state);
        return;
    }
    city = cal_settings_store_get_weather_city (state->store);
    city_id = cal_settings_store_get_weather_city_id (state->store);
    if ((city == NULL || *city == '\0')
        && (city_id == NULL || *city_id == '\0'))
    {
        weather_render (state);
        return;
    }
    key = g_strdup_printf ("%s|%s|%s",
                           (city_id != NULL && *city_id != '\0') ? city_id
                                                                 : "",
                           (city != NULL) ? city : "",
                           source != NULL ? source : "");
    now = g_get_monotonic_time ();
    if (!force && state->data != NULL && state->cache_key != NULL
        && g_strcmp0 (state->cache_key, key) == 0
        && now - state->fetched_at_us < WEATHER_STALE_US)
    {
        g_free (key);
        weather_render (state);
        return;
    }
    if (state->loading)
    {
        g_free (key);
        return;
    }

    weather_cancel_inflight (state);
    state->has_error = FALSE;
    state->loading = TRUE;
    state->cancellable = g_cancellable_new ();
    if (state->data == NULL)
        weather_render (state);

    if (city_id != NULL && *city_id != '\0')
    {
        weather_start_fetch (state, city_id, city, key);
    }
    else
    {
        WeatherSearchCtx *ctx = g_new0 (WeatherSearchCtx, 1);

        ctx->owner = g_object_ref (G_OBJECT (state->box));
        ctx->generation = state->generation;
        ctx->query = g_strdup (city != NULL ? city : "");
        ctx->cache_key = g_strdup (key);
        cal_weather_search_async (ctx->query, state->cancellable,
                                  weather_search_done, ctx);
    }
    g_free (key);
}

static gboolean
weather_timer_cb (gpointer user_data)
{
    WeatherState *state = user_data;

    if (state == NULL || state->destroyed)
        return G_SOURCE_REMOVE;
    weather_refresh (state, FALSE);
    return G_SOURCE_CONTINUE;
}

static void
weather_timer_stop (WeatherState *state)
{
    if (state->refresh_timer != 0)
    {
        g_source_remove (state->refresh_timer);
        state->refresh_timer = 0;
    }
}

static void
weather_timer_start (WeatherState *state)
{
    if (state->refresh_timer == 0)
        state->refresh_timer = g_timeout_add_seconds (
            WEATHER_REFRESH_SECONDS, weather_timer_cb, state);
}

static void
weather_on_config_changed (GObject *object, GParamSpec *pspec,
                           gpointer user_data)
{
    GtkWidget *box = user_data;
    WeatherState *state = weather_state_get (box);

    (void) object;
    (void) pspec;
    if (state == NULL || state->destroyed)
        return;
    weather_cancel_inflight (state);
    weather_clear_cache (state);
    weather_render (state);
    if (state->active)
        weather_refresh (state, FALSE);
}

static void
weather_on_destroy (GtkWidget *widget, gpointer user_data)
{
    WeatherState *state = user_data;

    (void) widget;
    state->destroyed = TRUE;
    state->active = FALSE;
    weather_timer_stop (state);
    weather_cancel_inflight (state);
}

static void
weather_state_free (gpointer data)
{
    WeatherState *state = data;

    weather_timer_stop (state);
    weather_cancel_inflight (state);
    weather_clear_cache (state);
    g_clear_object (&state->store);
    g_slice_free (WeatherState, state);
}

/* ── 模块 create / update / set_active ──────────────────────────── */

static GtkWidget *
weather_module_create (CalSettingsStore *store)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
    WeatherState *state = g_slice_new0 (WeatherState);

    state->store = (store != NULL) ? g_object_ref (store) : NULL;
    state->box = box;
    state->line1 = gtk_label_new (NULL);
    state->line2 = gtk_label_new (NULL);
    state->line3 = gtk_label_new (NULL);
    gtk_label_set_xalign (GTK_LABEL (state->line1), 0.0);
    gtk_label_set_xalign (GTK_LABEL (state->line2), 0.0);
    gtk_label_set_xalign (GTK_LABEL (state->line3), 0.0);
    gtk_label_set_ellipsize (GTK_LABEL (state->line1), PANGO_ELLIPSIZE_END);
    gtk_label_set_ellipsize (GTK_LABEL (state->line2), PANGO_ELLIPSIZE_END);
    gtk_label_set_ellipsize (GTK_LABEL (state->line3), PANGO_ELLIPSIZE_END);
    gtk_widget_set_halign (state->line1, GTK_ALIGN_FILL);
    gtk_widget_set_halign (state->line2, GTK_ALIGN_FILL);
    gtk_widget_set_halign (state->line3, GTK_ALIGN_FILL);
    gtk_widget_set_hexpand (state->line1, TRUE);
    gtk_widget_set_hexpand (state->line2, TRUE);
    gtk_widget_set_hexpand (state->line3, TRUE);
    gtk_box_pack_start (GTK_BOX (box), state->line1, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (box), state->line2, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (box), state->line3, FALSE, FALSE, 0);

    g_object_set_data_full (G_OBJECT (box), "cal-weather", state,
                            weather_state_free);
    g_signal_connect (G_OBJECT (box), "destroy",
                      G_CALLBACK (weather_on_destroy), state);
    if (store != NULL)
    {
        g_signal_connect_object (store, "notify::weather-source",
                                 G_CALLBACK (weather_on_config_changed), box, 0);
        g_signal_connect_object (store, "notify::weather-city",
                                 G_CALLBACK (weather_on_config_changed), box, 0);
        g_signal_connect_object (store, "notify::weather-city-id",
                                 G_CALLBACK (weather_on_config_changed), box, 0);
    }
    weather_render (state);
    return box;
}

static void
weather_module_update (CalSettingsStore *store, GtkWidget *widget,
                       GDateTime *selected)
{
    WeatherState *state = weather_state_get (widget);

    (void) store;
    (void) selected;
    if (state == NULL || state->destroyed)
        return;
    weather_render (state);
    if (state->active)
        weather_refresh (state, FALSE);
}

static void
weather_module_set_active (GtkWidget *widget, gboolean active)
{
    WeatherState *state = weather_state_get (widget);

    if (state == NULL || state->destroyed)
        return;
    if (active)
    {
        if (state->active)
            return;
        state->active = TRUE;
        weather_render (state);
        weather_refresh (state, FALSE);
        weather_timer_start (state);
    }
    else
    {
        if (!state->active)
            return;
        state->active = FALSE;
        weather_timer_stop (state);
        weather_cancel_inflight (state);
        weather_render (state);
    }
}

/* ── 模块表与 feature ─────────────────────────────────────────── */

static const CalPopupModule weather_modules[] =
{
    {
        "weather",
        N_ ("Weather"),         /* 与设置天气板块标题同串 */
        "right", 2,             /* 默认布局 R:2（world-clock R:0、date-detail R:1 之后） */
        weather_module_create,
        weather_module_update,
        weather_module_set_active,
        FALSE,                  /* 默认不出现：布局列表勾选后才显示 */
    },
};

static const CalPopupModule *
weather_get_popup_modules (gsize *n)
{
    if (n != NULL)
        *n = G_N_ELEMENTS (weather_modules);
    return weather_modules;
}

static const CalFeature weather_feature =
{
    "weather",
    N_ ("Weather"),
    weather_get_popup_modules,
    NULL,                       /* 网格副行与天气无关 */
    NULL,                       /* 设置区块仍由 settings-dialog 装配 */
    NULL,                       /* 无"月历面板"行 */
};

const CalFeature *
cal_feature_weather (void)
{
    return &weather_feature;
}
