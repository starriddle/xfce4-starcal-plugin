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
    const gchar *id;            /* "chinese-lunar" / "icu:chinese" / "icu:buddhist" / ... */
    const gchar *display_name;  /* msgid（N_ 标记），使用处经 _() 翻译，含来源标注 */

    /* 公历日 → 本历法日期；不支持/超出范围返回 FALSE（静默降级，非错误） */
    gboolean (*convert)      (const CalTradBackend *self, GDateTime *day, CalTradDate *out);
    /* 副行短文本（如 "十月初九"），返回值由调用方 g_free */
    gchar    *(*format_day)    (const CalTradBackend *self, const CalTradDate *date);
    /* 详情长文本（如 "丙午年（马）十月初九"），返回值由调用方 g_free */
    gchar    *(*format_detail) (const CalTradBackend *self, const CalTradDate *date);
};

G_END_DECLS

#endif /* !__CAL_TRAD_BACKEND_H__ */
