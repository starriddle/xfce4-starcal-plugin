/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/calendar-window.h - 点击弹出的日历窗口
 */

#ifndef __CAL_CALENDAR_WINDOW_H__
#define __CAL_CALENDAR_WINDOW_H__

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>
#include "panel-plugin/settings-store.h"

G_BEGIN_DECLS

typedef struct _CalCalendarWindow CalCalendarWindow;

/*
 * 创建日历窗口管理对象（窗口本体延迟到首次弹出时创建，之后复用）。
 * @anchor_button 为面板上的锚定按钮（toggle 状态与之同步）；
 * @store 为每实例设置模型（弹窗内模块读取）。
 */
CalCalendarWindow *
cal_calendar_window_new (XfcePanelPlugin *plugin,
                         GtkWidget *anchor_button,
                         CalSettingsStore *store);

/* 开关弹窗：可见则隐藏，否则定位并弹出（定位/关闭行为由 panel 侧处理） */
void
cal_calendar_window_toggle (CalCalendarWindow *window);

/* 语言切换 → 整面板重建（模块 Today/本地 等构造期文案随新语言装配）。
 * 由 plugin.c 在应用新 locale **之后**显式驱动（验收 A-4/5/6 修复：
 * 此前经 store notify 自行重建，先于 locale 应用执行 → 构造期文案
 * 落后一拍）；弹窗未创建时 no-op，首次构建即为当前语言 */
void
cal_calendar_window_on_language_changed (CalCalendarWindow *window);

/* 销毁窗口并释放对象 */
void
cal_calendar_window_free (CalCalendarWindow *window);

G_END_DECLS

#endif /* !__CAL_CALENDAR_WINDOW_H__ */
