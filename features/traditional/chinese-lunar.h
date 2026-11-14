/* SPDX-License-Identifier: GPL-2.0-or-later */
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

/* 详情共享助手（静态格式）："<干支>年（<生肖>）[闰]<月名><日名>"，
 * year 为农历年序号；内置农历与 ICU 农历的 format_detail 共用。
 * 返回值由调用方 g_free */
gchar *
cal_lunar_detail_name (gint year, gint month, gint day, gboolean leap_month);

/* ── 详情格式组件（阶段 6 U-4 新格式，design.md §3.22）──────────── */

/* 干支年（农历年序号 → "丙午"；(年-4) mod 60）与生肖（"马"）；
 * buf 由调用方提供（建议 16 字节） */
void
cal_lunar_ganzhi_year (gint year, gchar *buf, gsize n);

void
cal_lunar_zodiac (gint year, gchar *buf, gsize n);

/* 月名（"十月"/"闰六月"，含闰前缀与"月"；静态缓冲，单线程）与
 * 日名（"十一"；静态表借用指针），均无需释放 */
const gchar *
cal_lunar_month_name (gint month, gboolean leap);

const gchar *
cal_lunar_day_name (gint day);

/* 内置农历后端单例（id: "chinese-lunar"）；display_name 为 msgid，使用处经 _() 翻译 */
const CalTradBackend *
cal_trad_backend_chinese_lunar (void);

G_END_DECLS

#endif /* !__CAL_CHINESE_LUNAR_H__ */
