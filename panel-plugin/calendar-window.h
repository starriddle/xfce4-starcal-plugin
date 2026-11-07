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

/* 主时钟 tick 转发：弹窗可见期间刷新各模块（gregorian-detail 实时时间） */
void
cal_calendar_window_tick (CalCalendarWindow *window);

/* 弹窗显隐回调：显/隐各触发一次（panel-button 借此把主时钟间隔
 * 提到 1s、隐藏后还原为主格式间隔） */
void
cal_calendar_window_set_visible_callback (CalCalendarWindow *window,
                                          void (*cb) (gboolean visible,
                                                      gpointer user_data),
                                          gpointer user_data);

/* 弹窗当前是否可见 */
gboolean
cal_calendar_window_is_visible (CalCalendarWindow *window);

/* 销毁窗口并释放对象 */
void
cal_calendar_window_free (CalCalendarWindow *window);

G_END_DECLS

#endif /* !__CAL_CALENDAR_WINDOW_H__ */
