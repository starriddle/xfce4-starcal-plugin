/*
 * features/traditional/traditional.h - 传统历法 feature（design.md §3.6/§3.10）
 *
 * 贡献一个弹窗模块（右栏）：festival-info（原 special-days，2026-11-08
 * 更名；全部节日命中按优先序列出，显示 name 全名）。
 * （2026-11-07 用户调整：traditional-detail 已并入核心 date-detail 模块，
 * 本文件 build_detail_text API 由其复用。）
 * 日文本源链（副行）由 festival-data.c 的 resolve_day_text 提供。
 */

#ifndef __CAL_TRADITIONAL_H__
#define __CAL_TRADITIONAL_H__

#include "features/feature-provider.h"
#include "features/traditional/trad-backend.h"

G_BEGIN_DECLS

/* 传统历法 feature 单例（在 features.c 注册） */
const CalFeature *
cal_feature_traditional (void);

/* 选中日完整传统历法描述（详情文本 + 最优命中节日名），供网格每格
 * tooltip 与核心 date-detail 模块共用；返回值由调用方 g_free */
gchar *
cal_traditional_build_detail_text (CalSettingsStore *store, GDateTime *day);

/* 每格 tooltip 文本（2026-11-07 规格）：公历行 + 传统历法行（如适用）+
 * 命中节日（每条一行）；返回值由调用方 g_free */
gchar *
cal_traditional_build_tooltip_text (CalSettingsStore *store, GDateTime *day);

/* ICU 可用性策略（design.md §3.12）：store 的 traditional-calendar 指向
 * icu:* 而运行时不可用 → 自动回写 "none"。插件 construct 后调用一次。 */
void
cal_traditional_apply_availability_policy (CalSettingsStore *store);

/* 按设置值解析后端："none"/空 → NULL；未知 id → 回退内置农历并警告
 * （design.md §3.17）；icu:* 不可用 → NULL */
const CalTradBackend *
cal_traditional_backend_from_setting (CalSettingsStore *store);

/* 测试钩子：取设置区块内的启用/停用列表 widget（非传统历法块返回 FALSE） */
gboolean
cal_traditional_settings_get_lists (GtkWidget   *settings_block,
                                    GtkWidget  **enabled_list,
                                    GtkWidget  **disabled_list);

G_END_DECLS

#endif /* !__CAL_TRADITIONAL_H__ */
