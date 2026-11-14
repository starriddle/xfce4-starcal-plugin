/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/format.h - 格式引擎：预设定义与时间格式化渲染
 */

#ifndef __CAL_FORMAT_H__
#define __CAL_FORMAT_H__

#include <glib.h>
#include <glib/gi18n.h>

G_BEGIN_DECLS

/* 单个显示格式预设（id 用于设置存储；display_name 供设置界面显示，用 N_ 标记翻译） */
typedef struct
{
    const gchar *id;
    const gchar *format;
    const gchar *display_name;
} CalFormatPreset;

/* 预设列表；@length 返回条目数，可为 NULL */
const CalFormatPreset *
cal_format_get_presets (gsize *length);

/* 按 id 查预设；未找到返回 NULL（自定义格式不在此列） */
const CalFormatPreset *
cal_format_lookup_preset (const gchar *id);

/*
 * 用 @format 渲染 @now（g_date_time_format 包装）。
 * @format 为 NULL/空串或含非法转换符时返回 NULL。
 */
gchar *
cal_format_render (GDateTime *now,
                   const gchar *format);

/* 同 cal_format_render，但渲染失败时回退渲染 @fallback_format（保证非 NULL 返回） */
gchar *
cal_format_render_or_default (GDateTime *now,
                              const gchar *format,
                              const gchar *fallback_format);

/* 格式串是否包含秒级字段（决定刷新间隔：含秒 1s，否则 60s） */
gboolean
cal_format_has_seconds (const gchar *format);

G_END_DECLS

#endif /* !__CAL_FORMAT_H__ */
