/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/panel-button.h - 面板按钮：时间显示、tooltip、点击开关日历弹窗
 */

#ifndef __CAL_PANEL_BUTTON_H__
#define __CAL_PANEL_BUTTON_H__

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>

#include "core/clock.h"
#include "panel-plugin/settings-store.h"

G_BEGIN_DECLS

typedef struct _CalPanelButton CalPanelButton;

/*
 * 创建面板按钮（toggle button + 时间标签）。
 * 默认状态：format = "%H:%M"，tooltip 开启且独立格式。
 * @store 为每实例设置模型（转交日历弹窗，按钮持有引用）。
 */
CalPanelButton *
cal_panel_button_new (XfcePanelPlugin *plugin, CalSettingsStore *store);

/* 取按钮控件（加到 XfcePanelPlugin 容器用） */
GtkWidget *
cal_panel_button_get_widget (CalPanelButton *button);

/* 立即重渲染一次（语言切换后 %A 等随新 locale；平时由 tick 驱动） */
void
cal_panel_button_refresh (CalPanelButton *button);

/* 语言切换链（plugin.c 在应用新 locale 之后驱动）：面板标签重渲染 +
 * 日历弹窗整面板重建（模块 Today/本地 等构造期文案随新语言装配） */
void
cal_panel_button_on_language_changed (CalPanelButton *button);

/* 设置主显示格式；刷新间隔自动跟随（含秒 1s，否则 60s） */
void
cal_panel_button_set_format (CalPanelButton *button,
                             const gchar *format);

const gchar *
cal_panel_button_get_format (CalPanelButton *button);

/* 悬浮提示（tooltip）：开关与独立格式 */
void
cal_panel_button_set_tooltip_enabled (CalPanelButton *button,
                                      gboolean enabled);

gboolean
cal_panel_button_get_tooltip_enabled (CalPanelButton *button);

void
cal_panel_button_set_tooltip_format (CalPanelButton *button,
                                     const gchar *format);

const gchar *
cal_panel_button_get_tooltip_format (CalPanelButton *button);

/* 销毁（含关闭弹窗、停止时间源） */
void
cal_panel_button_free (CalPanelButton *button);

G_END_DECLS

#endif /* !__CAL_PANEL_BUTTON_H__ */
