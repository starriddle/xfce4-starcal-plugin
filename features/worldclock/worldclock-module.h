/*
 * features/worldclock/worldclock-module.h - 世界时钟 feature 声明
 * （弹窗模块在 worldclock-module.c；数据层接口见 worldclock.h）
 */

#ifndef __CAL_WORLDCLOCK_MODULE_H__
#define __CAL_WORLDCLOCK_MODULE_H__

#include "../feature-provider.h"

G_BEGIN_DECLS

/* 世界时钟 feature：贡献 world-clock 弹窗模块（右栏默认第 1 位）；
 * 设置区块由设置对话框侧批次 D 补充 */
const CalFeature *
cal_feature_worldclock (void);

G_END_DECLS

#endif /* !__CAL_WORLDCLOCK_MODULE_H__ */
