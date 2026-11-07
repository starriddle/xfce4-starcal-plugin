/*
 * features/traditional/chinese-lunar.h - 内置农历后端（design.md §3.10）
 *
 * 运行时纯自算、零依赖：压缩年表（lunar-table.h，ICU 离线一次性生成）
 * 查表累加换算 + 干支生肖数学推算。ICU 只参与年表的离线生成，
 * 运行时与 ICU 无任何关系。
 */

#ifndef __CAL_CHINESE_LUNAR_H__
#define __CAL_CHINESE_LUNAR_H__

#include "trad-backend.h"

G_BEGIN_DECLS

/* 副行定制名（静态表内字符串）：初一 → 月名（正月…腊月/闰月），其余 →
 * 中文日名；内置农历与 ICU 农历后端的 format_day 共用（2026-11-07） */
const gchar *
cal_lunar_sub_name (gint month, gint day, gboolean leap_month);

/* 内置农历后端单例（id: "lunar-zh"）；display_name 为 msgid，使用处经 _() 翻译 */
const CalTradBackend *
cal_trad_backend_lunar_zh (void);

G_END_DECLS

#endif /* !__CAL_CHINESE_LUNAR_H__ */
