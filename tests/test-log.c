/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * tests/test-log.c - 持久日志级别过滤测试
 *
 * 由 meson 分别以默认环境 / starcal_debug=1 各启动一个独立进程
 * （starcal_debug 只在 cal_log_init 首次调用时读取一次）。
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "core/log.h"

int
main (int argc, char **argv)
{
    gboolean debug = argc > 1 && g_strcmp0 (argv[1], "debug") == 0;
    gchar *tmp_base = g_strdup (g_get_tmp_dir ());
    gchar *tmp = g_build_filename (tmp_base, "starcal-log-XXXXXX", NULL);
    gchar *path;
    gchar *content = NULL;
    gsize length = 0;

    g_free (tmp_base);
    g_assert_nonnull (g_mkdtemp (tmp));
    g_setenv ("XDG_CACHE_HOME", tmp, TRUE);
    g_setenv ("starcal_debug", debug ? "1" : "", TRUE);

    cal_log_init ();
    /* 环境变量只在启动时读取一次：初始化后再改不应影响级别 */
    g_setenv ("starcal_debug", debug ? "0" : "1", TRUE);
    g_log (CAL_LOG_DOMAIN, G_LOG_LEVEL_DEBUG, "debug-message");
    g_log (CAL_LOG_DOMAIN, G_LOG_LEVEL_INFO, "info-message");
    g_log (CAL_LOG_DOMAIN, G_LOG_LEVEL_MESSAGE, "message-message");
    g_log (CAL_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "warning-message");
    g_log (CAL_LOG_DOMAIN, G_LOG_LEVEL_CRITICAL, "critical-message");

    path = g_build_filename (tmp, "xfce4-starcal-plugin.log", NULL);
    g_assert_true (g_file_get_contents (path, &content, &length, NULL));
    g_assert_nonnull (strstr (content, "日志初始化"));
    if (debug)
        g_assert_nonnull (strstr (content, "[DEBUG] debug-message"));
    else
        g_assert_null (strstr (content, "debug-message"));
    g_assert_nonnull (strstr (content, "[INFO] info-message"));
    g_assert_nonnull (strstr (content, "[INFO] message-message"));
    g_assert_nonnull (strstr (content, "[WARNING] warning-message"));
    g_assert_nonnull (strstr (content, "[ERROR] critical-message"));

    g_free (content);
    g_remove (path);
    g_free (path);
    g_rmdir (tmp);
    g_free (tmp);
    return 0;
}
