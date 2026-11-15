/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/format-row.h - "默认/自定义"双态格式行（阶段 10 面板标签
 * 引入，验收调整批次 F3 通用化：面板标签格式/提示格式/年月格式/时钟格式
 * 四处复用）
 *
 * 语义（用户定夺）：
 * - 下拉仅两项 默认/自定义；
 * - 默认态 = 输入框显示内置默认格式串且**置灰不可点**（同字体行未勾选
 *   的 FontButton 形态）；
 * - 自定义态 = 显示上一次自定义值（从未自定义则空）且可编辑；
 * - mode 键与值键分离持久化——默认态不清除自定义值，切回自定义即回显；
 * - 行自同步：store notify（mode/value 属性）驱动回填，外部 xfconf 编辑
 *   即时反映，无需调用方 sync。
 */

#ifndef __CAL_FORMAT_ROW_H__
#define __CAL_FORMAT_ROW_H__

#include <gtk/gtk.h>
#include "panel-plugin/settings-store.h"

G_BEGIN_DECLS

/* 构造 hbox 形态行：[标签][下拉][输入框(hexpand)]——供 hbox 装配
 * （如世界时钟"每行城市数"同行追加）。调用方装箱；随 widget 销毁释放 */
GtkWidget *
cal_format_mode_row_new (CalSettingsStore *store,
                         const gchar      *label_text,   /* 已翻译 */
                         const gchar      *value_prop,   /* store 值键属性名 */
                         const gchar      *mode_prop,    /* store mode 属性名 */
                         const gchar      *default_format);

/* 构造并装入 4 列网格（标签 col1 / 下拉 col2 / 输入框 col3，col0 留空）
 * ——供共享网格装配（列对齐同"面板标签"网格）。entry_out 可返回输入框
 * （行高量测等用途，可为 NULL） */
void
cal_format_mode_row_attach (CalSettingsStore *store,
                            const gchar      *label_text,
                            const gchar      *value_prop,
                            const gchar      *mode_prop,
                            const gchar      *default_format,
                            GtkGrid          *grid,
                            gint              row,
                            GtkWidget       **entry_out);

G_END_DECLS

#endif /* !__CAL_FORMAT_ROW_H__ */
