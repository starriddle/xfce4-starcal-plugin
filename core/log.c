/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/log.c - 插件持久日志实现
 *
 * 插件日志域（由 meson -DG_LOG_DOMAIN 设置）经 GLib 日志处理器写入
 * ~/.cache/xfce4-starcal-plugin.log（遵循 XDG_CACHE_HOME），每行格式：
 *   YYYY-MM-DD HH:MM:SS [LEVEL] message
 * 级别映射：g_debug→DEBUG；g_info/g_message→INFO；
 * g_warning→WARNING；g_critical/g_error→ERROR。
 */

#include "log.h"

#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

static gsize log_initialized = 0;
static gboolean debug_enabled = FALSE;
static gchar *log_path = NULL;
static GMutex log_mutex;

static gboolean
env_flag_enabled (const gchar *name)
{
    const gchar *value = g_getenv (name);

    if (value == NULL || *value == '\0')
        return FALSE;
    return !(g_ascii_strcasecmp (value, "0") == 0
             || g_ascii_strcasecmp (value, "false") == 0
             || g_ascii_strcasecmp (value, "off") == 0
             || g_ascii_strcasecmp (value, "no") == 0);
}

static const gchar *
level_name (GLogLevelFlags level)
{
    switch (level & G_LOG_LEVEL_MASK)
    {
    case G_LOG_LEVEL_DEBUG:
        return "DEBUG";
    case G_LOG_LEVEL_INFO:
    case G_LOG_LEVEL_MESSAGE:
        return "INFO";
    case G_LOG_LEVEL_WARNING:
        return "WARNING";
    case G_LOG_LEVEL_CRITICAL:
    case G_LOG_LEVEL_ERROR:
        return "ERROR";
    default:
        return "INFO";
    }
}

static gboolean
level_enabled (GLogLevelFlags level)
{
    if ((level & G_LOG_LEVEL_DEBUG) != 0)
        return debug_enabled;
    return (level & (G_LOG_LEVEL_INFO | G_LOG_LEVEL_MESSAGE
                     | G_LOG_LEVEL_WARNING | G_LOG_LEVEL_CRITICAL
                     | G_LOG_LEVEL_ERROR)) != 0;
}

/* 一条日志严格占一行：去掉首尾空白并把消息内换行替换为空格 */
static gchar *
sanitize_message (const gchar *message)
{
    gchar *clean = g_strdup (message != NULL ? message : "");
    gchar *p;

    g_strchomp (clean);
    for (p = clean; *p != '\0'; p++)
        if (*p == '\n' || *p == '\r')
            *p = ' ';
    return clean;
}

static void
cal_log_handler (const gchar *domain, GLogLevelFlags level,
                 const gchar *message, gpointer user_data)
{
    GDateTime *now;
    gchar *timestamp;
    gchar *clean;
    gchar *line;
    FILE *file;

    (void) user_data;

    if (!level_enabled (level))
        return;

    /* 处理器内部（例如默认处理器）若再次触发日志，直接交回默认处理，
     * 避免递归写文件 */
    if ((level & G_LOG_FLAG_RECURSION) != 0)
    {
        g_log_default_handler (domain, level, message, NULL);
        return;
    }

    now = g_date_time_new_now_local ();
    timestamp = now != NULL
        ? g_date_time_format (now, "%Y-%m-%d %H:%M:%S")
        : g_strdup ("");
    if (now != NULL)
        g_date_time_unref (now);
    clean = sanitize_message (message);
    line = g_strdup_printf ("%s [%s] %s\n",
                            timestamp != NULL ? timestamp : "",
                            level_name (level), clean);

    g_mutex_lock (&log_mutex);
    file = (log_path != NULL) ? g_fopen (log_path, "a") : NULL;
    if (file != NULL)
    {
        fputs (line, file);
        fclose (file);
    }
    g_mutex_unlock (&log_mutex);

    g_free (line);
    g_free (clean);
    g_free (timestamp);

    /* 保留既有 stderr/journal 诊断；debug/info 是否落到 stderr 仍由
     * GLib 默认处理器（G_MESSAGES_DEBUG）决定 */
    g_log_default_handler (domain, level, message, NULL);
}

void
cal_log_init (void)
{
    if (!g_once_init_enter (&log_initialized))
        return;

    /* 用户在需求中明确：starcal_debug 只在插件启动时读取一次 */
    debug_enabled = env_flag_enabled ("starcal_debug");
    {
        const gchar *cache_dir = g_get_user_cache_dir ();

        g_mkdir_with_parents (cache_dir, 0700);
        log_path = g_build_filename (cache_dir,
                                     "xfce4-starcal-plugin.log", NULL);
    }
    g_mutex_init (&log_mutex);
    g_log_set_handler (CAL_LOG_DOMAIN, G_LOG_LEVEL_MASK,
                       cal_log_handler, NULL);

    g_log (CAL_LOG_DOMAIN, G_LOG_LEVEL_INFO,
           "日志初始化：文件=%s，级别=%s",
           log_path,
           debug_enabled ? "DEBUG" : "INFO");

    g_once_init_leave (&log_initialized, 1);
}
