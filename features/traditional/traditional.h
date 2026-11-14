/* SPDX-License-Identifier: GPL-2.0-or-later */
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

/* 按设置值解析后端（阶段 6 U-1 起）：未启用（traditional-enabled=FALSE）
 * 或历法缺失（icu:* 而运行时不可用）→ NULL；未知 id → 回退内置农历
 * 并警告（design.md §3.17）。启用开关与历法选择分离后由本函数统一
 * 施加语义。 */
const CalTradBackend *
cal_traditional_backend_from_setting (CalSettingsStore *store);

/* 阶段 9 批次 C：day-text-priority 键缺失（用户从未配置）时写入初始
 * 启用集——内置（系统级来源）类别按发现序；用户目录来源（扩展/自建/
 * custom）不写入 = 默认停用，须在节日选择列表显式启用。键已存在
 * （含空串）不动。插件构造期调用一次 */
void
cal_traditional_ensure_priority_defaults (CalSettingsStore *store);

/* 设置界面"月历面板"块第二行：启用勾选框 + "传统历法：" + 历法下拉
 * （无"无"选项；所选历法缺失时该项附缺失备注并保留下拉，§3.22）。
 * 返回值由调用方装箱释放。 */
GtkWidget *
cal_traditional_create_calendar_row (CalSettingsStore *store);

/* 测试钩子：取设置区块内的启用/停用列表 widget（非传统历法块返回 FALSE） */
gboolean
cal_traditional_settings_get_lists (GtkWidget   *settings_block,
                                    GtkWidget  **enabled_list,
                                    GtkWidget  **disabled_list);

G_END_DECLS

#endif /* !__CAL_TRADITIONAL_H__ */
