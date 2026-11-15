/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/popup-modules.{c,h} - 弹窗两栏模块框架（design.md §3.8/§3.19）
 *
 * 职责：收集注册的模块（核心 month-grid/gregorian-detail + 各 feature
 * 贡献模块）、解析 popup-modules 布局串、把各模块 create() 的 widget 按
 * 左右两栏装箱（GtkPaned）、选中日/翻月变化 → 广播各模块 update()。
 *
 * 布局串编码（阶段 10 统一编码）：`栏别L/R|模块id|0/1`，元素间换行符；
 * 段序 = 左栏启用 → 右栏启用 → 左栏停用 → 右栏停用（启用为主分组）；
 * 栏内序 = 元素位置（解析按栏独立计数，显式序号字段撤销）。严格三段
 * 式：非法片段警告并忽略。
 * 前向兼容双向成立：布局串中不存在的 module_id 被忽略；未出现在布局串
 * 中的已注册模块追加到其 default_column/default_order 位置。
 */

#ifndef __CAL_POPUP_MODULES_H__
#define __CAL_POPUP_MODULES_H__

#include <gtk/gtk.h>
#include "features/feature-provider.h"

G_BEGIN_DECLS

/* 布局串中的一项（统一编码：末段为显示开关；order = 解析时的栏内位置） */
typedef struct
{
    gchar *module_id;
    gchar  column;      /* 'L' / 'R' */
    gint   order;
    gboolean enabled;   /* 2026-11-08 复选框语义：FALSE = 弹窗不构建该模块
                         * （仅弹窗模块层；设置区块等不受影响，design.md §3.19） */
} CalPopupLayoutItem;

/* 解析布局串（非法片段警告并跳过）；返回 GPtrArray(CalPopupLayoutItem*)，
 * 调用方 g_ptr_array_unref */
GPtrArray *
cal_popup_layout_parse (const gchar *encoded);

/* 编码布局项为布局串（调用方 g_free） */
gchar *
cal_popup_layout_encode (GPtrArray *items);     /* CalPopupLayoutItem* */

/* 注册表（含核心模块 + 各 feature 贡献模块；首次调用构建） */
const CalPopupModule * const *
cal_popup_modules_get_registered (gsize *n);

/*
 * 构建两栏面板：返回 GtkPaned；左右 GtkBox 分别经 left_box/right_box
 * 返回（可为 NULL）。layout_encoded 为 NULL/空 = 默认布局；布局中
 * enabled=FALSE 的模块不构建（§3.19 v2）。布局持久化于 xfconf
 * popup-modules（统一编码见 settings-store.h 总表）。
 */
GtkWidget *
cal_popup_modules_build_panel (CalSettingsStore *store,
                               const gchar      *layout_encoded,
                               GtkWidget       **left_box,
                               GtkWidget       **right_box);

/* 广播选中日变化到面板内全部模块（panel 为 build_panel 返回值） */
void
cal_popup_modules_update_all (GtkWidget        *panel,
                              CalSettingsStore *store,
                              GDateTime        *selected);

/* 广播弹窗显隐到面板内全部模块（可选 set_active 钩子，NULL = 不参与；
 * 修复批次 W：世界时钟秒级 tick 随弹窗可见性生灭，B-5"关闭即停"） */
void
cal_popup_modules_set_active_all (GtkWidget *panel, gboolean active);

G_END_DECLS

#endif /* !__CAL_POPUP_MODULES_H__ */
