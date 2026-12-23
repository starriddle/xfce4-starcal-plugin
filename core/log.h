/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/log.h - 插件持久日志（~/.cache/xfce4-starcal-plugin.log）
 */

#ifndef __CAL_LOG_H__
#define __CAL_LOG_H__

#include <glib.h>

#define CAL_LOG_DOMAIN "xfce4-starcal-plugin"

G_BEGIN_DECLS

/*
 * 安装插件日志域处理器并创建日志文件目录。必须在插件启动时调用一次；
 * 重复调用幂等。starcal_debug 环境变量只在此首次调用时读取：
 * 非空且非 0/false/off/no 视为开启 debug 级别，其余情况只记录 info 及以上。
 * 所有日志仍交给 GLib 默认处理器（原有 stderr/journal 行为保留）。
 */
void
cal_log_init (void);

G_END_DECLS

#endif /* !__CAL_LOG_H__ */
