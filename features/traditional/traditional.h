/*
 * features/traditional/traditional.h - 传统历法 feature（design.md §3.6/§3.10）
 *
 * 贡献两个弹窗模块（右栏）：traditional-detail（选中日传统历法详情 +
 * 节日名）、special-days（标题"节日信息"，全部命中按优先序列出）。
 * 日文本源链（副行）由 festival-data.c 的 resolve_day_text 提供。
 */

#ifndef __CAL_TRADITIONAL_H__
#define __CAL_TRADITIONAL_H__

#include "features/feature-provider.h"

G_BEGIN_DECLS

/* 传统历法 feature 单例（在 features.c 注册） */
const CalFeature *
cal_feature_traditional (void);

G_END_DECLS

#endif /* !__CAL_TRADITIONAL_H__ */
