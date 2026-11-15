/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/format.h - 格式引擎：时间格式化渲染
 *
 * （阶段 10：显示格式下拉改 默认/自定义 双态，预设表撤销——格式选择
 * 语义移入 settings-dialog 的 mode 行与 settings-store 的 *-mode 键）
 */

#ifndef __CAL_FORMAT_H__
#define __CAL_FORMAT_H__

#include <glib.h>
#include <glib/gi18n.h>

G_BEGIN_DECLS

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
