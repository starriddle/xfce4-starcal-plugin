/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/format.c - 格式引擎实现
 */

#include "core/format.h"

#include <string.h>

gchar *
cal_format_render (GDateTime *now,
                   const gchar *format)
{
    g_return_val_if_fail (now != NULL, NULL);

    if (format == NULL || *format == '\0')
        return NULL;

    return g_date_time_format (now, format);
}

gchar *
cal_format_render_or_default (GDateTime *now,
                              const gchar *format,
                              const gchar *fallback_format)
{
    gchar *text;

    text = cal_format_render (now, format);
    if (text == NULL)
        text = cal_format_render (now, fallback_format);
    if (text == NULL)
        text = g_strdup ("");

    return text;
}

gboolean
cal_format_has_seconds (const gchar *format)
{
    const gchar *p;

    if (format == NULL)
        return FALSE;

    for (p = format; *p != '\0'; p++)
    {
        if (*p != '%')
            continue;

        p++;
        switch (*p)
        {
            case '%':       /* 转义的百分号，跳过 */
                continue;
            case 'S':       /* 秒 */
            case 's':       /* 时间戳 */
            case 'T':       /* %H:%M:%S */
            case 'c':       /* 本地化完整日期时间（含秒） */
            case 'r':       /* 12h 含秒 */
            case 'X':       /* 本地化时间（通常含秒） */
                return TRUE;
            case '\0':
                return FALSE;
            default:
                break;
        }
    }

    return FALSE;
}
