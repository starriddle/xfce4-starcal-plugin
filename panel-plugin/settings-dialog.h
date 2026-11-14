/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/settings-dialog.h - 设置对话框（外观页）
 */

#ifndef __CAL_SETTINGS_DIALOG_H__
#define __CAL_SETTINGS_DIALOG_H__

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>

#include "settings-store.h"

G_BEGIN_DECLS

typedef struct _CalSettingsDialog CalSettingsDialog;

/*
 * 创建设置对话框（不显示）。store 以引用计数持有，UI 变更即时写入 store。
 *
 * 生命周期（方案 A：关闭即销毁）：
 *   - @owner 为所有者的指针槽位（&plugin->dialog）；对话框在任何路径下
 *     被 GTK 销毁时，先回置 *owner = NULL 再释放自身；
 *   - 所有者主动释放（free_data）也经 cal_settings_dialog_free 统一走
 *     gtk_widget_destroy → 同一销毁回调，保证单次释放。
 */
CalSettingsDialog *
cal_settings_dialog_new (XfcePanelPlugin *plugin,
                         CalSettingsStore *store,
                         CalSettingsDialog **owner);

/* 显示并前置对话框；用户关闭后对象自动释放（下次 configure 再重建） */
void
cal_settings_dialog_show (CalSettingsDialog *dialog);

/* 释放（对话框打开中则先销毁窗口） */
void
cal_settings_dialog_free (CalSettingsDialog *dialog);

G_END_DECLS

#endif /* !__CAL_SETTINGS_DIALOG_H__ */
