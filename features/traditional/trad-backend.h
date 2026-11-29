/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/trad-backend.h - 传统历法后端接口（design.md §3.10）
 *
 * 并列注册的后端（内置农历 / ICU 各历法）实现本接口。后端只负责
 * 公历→本历法换算与文本格式化；节日判定、源链与 UI 均在更上层。
 */

#ifndef __CAL_TRAD_BACKEND_H__
#define __CAL_TRAD_BACKEND_H__

#include <glib.h>

G_BEGIN_DECLS

/* 换算结果：本历法下的年/月/日。leap_month 仅农历类历法使用；
 * month_days 为所在月总天数（网格/详情可能用到）。 */
typedef struct
{
    gint     year;
    gint     month;
    gint     day;
    gboolean leap_month;
    gint     month_days;
} CalTradDate;

typedef struct _CalTradBackend CalTradBackend;
struct _CalTradBackend
{
    const gchar *id;            /* 历法键（存储值）："chinese-lunar"（CAS 官方数据）、
                                 * "shouxing-lunar"（寿星算法数据）——批次 F3 起
                                 * id 跟随显示名；显示名 gettext 串经
                                 * display_msgid 供设置下拉/详情前缀使用 */
    gboolean lunar_kind;        /* 农历类（详情走 compose_lunar_detail 组合，
                                 * 非农历历法走各自 format_detail） */
    const gchar *display_msgid; /* 英文显示名（msgid 即英文；各语言 po 给
                                 * 母语名——设置下拉与详情前缀同串） */
    gconstpointer table;        /* 农历类：年表描述（LunarTableDesc，仅本
                                 * 文件族内部解释）；非农历 = NULL */
    const gchar *desc;          /* 描述（年度范围等，locale 无关数字串；
                                 * 下拉显示"名称（描述）"） */
    /* 公历日 → 本历法日期；不支持/超出范围返回 FALSE（静默降级，非错误） */
    gboolean (*convert)      (const CalTradBackend *self, GDateTime *day, CalTradDate *out);
    /* 副行短文本（如 "十月初九"），返回值由调用方 g_free */
    gchar    *(*format_day)    (const CalTradBackend *self, const CalTradDate *date);
    /* 详情长文本（如 "丙午年（马）十月初九"），返回值由调用方 g_free */
    gchar    *(*format_detail) (const CalTradBackend *self, const CalTradDate *date);
};

G_END_DECLS

#endif /* !__CAL_TRAD_BACKEND_H__ */
