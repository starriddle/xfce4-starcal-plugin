/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/worldclock/worldclock-module.h - 世界时钟 feature 声明
 * （弹窗模块在 worldclock-module.c；数据层接口见 worldclock.h）
 */

#ifndef __CAL_WORLDCLOCK_MODULE_H__
#define __CAL_WORLDCLOCK_MODULE_H__

#include "../feature-provider.h"

G_BEGIN_DECLS

/* 世界时钟 feature：贡献 world-clock 弹窗模块（右栏默认第 1 位）
 * 与"世界时间"设置区块 */
const CalFeature *
cal_feature_worldclock (void);

/* 设置区块工厂（feature.create_settings_block）：
 * 三列列表 + 符号按钮 + 添加对话框（worldclock-settings.c） */
GtkWidget *
cal_worldclock_create_settings_block (CalSettingsStore *store);

G_END_DECLS

#endif /* !__CAL_WORLDCLOCK_MODULE_H__ */
