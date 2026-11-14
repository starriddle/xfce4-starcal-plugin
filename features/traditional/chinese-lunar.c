/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/chinese-lunar.c - 内置农历后端实现（design.md §3.10）
 *
 * 运行时纯自算、零依赖：压缩年表查表累加换算 + 干支生肖数学推算。
 * 基准：农历 1900 年正月初一 = 公历 1900-01-31（表首年），覆盖 1900–2100。
 * 换算失败（超出范围）返回 FALSE，静默降级，非错误（design.md §3.17）。
 */

#include "chinese-lunar.h"
#include "lunar-table.h"
#include <glib/gi18n.h>

/* ---- 年表解码 ---- */

static guint32
year_entry (gint yi)   /* yi = 农历年 - CAL_LUNAR_TABLE_BASE_YEAR */
{
    return cal_lunar_table[yi];
}

static gint
month_days_of (guint32 entry, gint month, gboolean leap)
{
    if (leap)
        return ((entry >> 17) & 1) ? 30 : 29;
    return ((entry >> (4 + month - 1)) & 1) ? 30 : 29;
}

static gint
year_total_days (guint32 entry)
{
    gint total = 0;
    gint m;

    for (m = 1; m <= 12; m++)
        total += month_days_of (entry, m, FALSE);
    if (entry & 0xF)
        total += month_days_of (entry, entry & 0xF, TRUE);
    return total;
}

static gint32
epoch_julian (void)    /* 农历 1900 正月初一 = 1900-01-31 的儒略日 */
{
    GDate *date;
    gint32 jd;

    date = g_date_new_dmy (31, G_DATE_JANUARY, CAL_LUNAR_TABLE_BASE_YEAR);
    jd = g_date_get_julian (date);
    g_date_free (date);
    return jd;
}

/* ---- 换算（查表累加） ---- */

static gboolean
backend_convert (const CalTradBackend *self,
                 GDateTime            *day,
                 CalTradDate          *out)
{
    static gint32 epoch = 0;
    gint     y, m, d;
    gint32   offset;
    gint32   acc = 0;
    gint     yi;
    guint32  entry;
    gint     leap_no;
    gint     remaining;

    g_return_val_if_fail (day != NULL, FALSE);
    g_return_val_if_fail (out != NULL, FALSE);
    (void) self;

    g_date_time_get_ymd (day, &y, &m, &d);
    {
        GDate  *date = g_date_new_dmy (d, (GDateMonth) m, (GDateYear) y);
        gint32  jd = g_date_get_julian (date);

        g_date_free (date);
        if (epoch == 0)
            epoch = epoch_julian ();
        offset = jd - epoch;
    }

    if (offset < 0)
        return FALSE;                 /* 早于 1900-01-31 */

    /* 定位农历年：逐年累加年长 */
    for (yi = 0; yi < CAL_LUNAR_TABLE_YEARS; yi++)
    {
        gint total = year_total_days (year_entry (yi));

        if (offset < acc + total)
            break;
        acc += total;
    }
    if (yi == CAL_LUNAR_TABLE_YEARS)
        return FALSE;                 /* 晚于农历 2100 年末（公历 2101 年初） */

    entry = year_entry (yi);
    leap_no = entry & 0xF;
    remaining = offset - acc;

    /* 年内逐月累加：月 1..12，闰月紧随其基础月之后 */
    for (m = 1; m <= 12; m++)
    {
        gint len = month_days_of (entry, m, FALSE);

        if (remaining < len)
        {
            out->year = CAL_LUNAR_TABLE_BASE_YEAR + yi;
            out->month = m;
            out->day = remaining + 1;
            out->leap_month = FALSE;
            out->month_days = len;
            return TRUE;
        }
        remaining -= len;

        if (m == leap_no)
        {
            gint llen = month_days_of (entry, m, TRUE);

            if (remaining < llen)
            {
                out->year = CAL_LUNAR_TABLE_BASE_YEAR + yi;
                out->month = leap_no;
                out->day = remaining + 1;
                out->leap_month = TRUE;
                out->month_days = llen;
                return TRUE;
            }
            remaining -= llen;
        }
    }

    return FALSE;                     /* 不可达：年表自洽（总天数守恒） */
}

/* ---- 文本格式化 ---- */

/* 月名：正月…腊月；日名：初一…三十（三十仅大月存在） */
static const gchar *const MONTH_NAMES[] =
{
    "正", "二", "三", "四", "五", "六",
    "七", "八", "九", "十", "冬", "腊",
};

static const gchar *const DAY_NAMES[] =
{
    "初一", "初二", "初三", "初四", "初五",
    "初六", "初七", "初八", "初九", "初十",
    "十一", "十二", "十三", "十四", "十五",
    "十六", "十七", "十八", "十九", "二十",
    "廿一", "廿二", "廿三", "廿四", "廿五",
    "廿六", "廿七", "廿八", "廿九", "三十",
};

static const gchar *const STEMS[] =
{
    "甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸",
};

static const gchar *const BRANCHES[] =
{
    "子", "丑", "寅", "卯", "辰", "巳", "午", "未", "申", "酉", "戌", "亥",
};

static const gchar *const ZODIAC[] =
{
    "鼠", "牛", "虎", "兔", "龙", "蛇", "马", "羊", "猴", "鸡", "狗", "猪",
};

static gchar *
backend_format_day (const CalTradBackend *self, const CalTradDate *date)
{
    g_return_val_if_fail (date != NULL, NULL);
    (void) self;

    /* 2026-11-07 副行定制：初一显示月名，其余显示日名 */
    return g_strdup (cal_lunar_sub_name (date->month, date->day,
                                         date->leap_month));
}

/* 详情共享助手（2026-11-07 统一显示规则）：内置农历与 ICU 农历的
 * format_detail 均经此——干支 =（年-4）mod 60 取天干地支，生肖 = 地支
 * 对应；year 为农历年序号。返回值由调用方 g_free */
gchar *
cal_lunar_detail_name (gint year, gint month, gint day, gboolean leap_month)
{
    gint cyc;

    g_return_val_if_fail (month >= 1 && month <= 12, NULL);
    g_return_val_if_fail (day >= 1 && day <= 30, NULL);

    cyc = (year - 4) % 60;
    if (cyc < 0)
        cyc += 60;

    return g_strdup_printf ("%s%s年（%s）%s%s月%s",
                            STEMS[cyc % 10],
                            BRANCHES[cyc % 12],
                            ZODIAC[cyc % 12],
                            leap_month ? "闰" : "",
                            MONTH_NAMES[month - 1],
                            DAY_NAMES[day - 1]);
}

/* ── 详情格式组件（阶段 6 U-4，design.md §3.22）────────────────── */

void
cal_lunar_ganzhi_year (gint year, gchar *buf, gsize n)
{
    gint cyc = (year - 4) % 60;

    if (cyc < 0)
        cyc += 60;
    g_snprintf (buf, n, "%s%s", STEMS[cyc % 10], BRANCHES[cyc % 12]);
}

void
cal_lunar_zodiac (gint year, gchar *buf, gsize n)
{
    gint cyc = (year - 4) % 60;

    if (cyc < 0)
        cyc += 60;
    g_snprintf (buf, n, "%s", ZODIAC[cyc % 12]);
}

const gchar *
cal_lunar_month_name (gint month, gboolean leap)
{
    static gchar buf[16];   /* GTK 主线程单线程（同 sub_name 模式） */

    g_return_val_if_fail (month >= 1 && month <= 12, "");
    g_snprintf (buf, sizeof buf, "%s%s月", leap ? "闰" : "",
                MONTH_NAMES[month - 1]);
    return buf;
}

const gchar *
cal_lunar_day_name (gint day)
{
    g_return_val_if_fail (day >= 1 && day <= 30, "");
    return DAY_NAMES[day - 1];
}

static gchar *
backend_format_detail (const CalTradBackend *self, const CalTradDate *date)
{
    g_return_val_if_fail (date != NULL, NULL);
    (void) self;

    return cal_lunar_detail_name (date->year, date->month, date->day,
                                  date->leap_month);
}

/* 副行定制名（2026-11-07 用户规则）：初一 → 中文月名（正月…腊月，闰月
 * 加"闰"前缀）；其余 → 中文日名（初二…三十）。静态表内字符串，无需释放；
 * 供内置农历与 ICU 农历后端共用（icu-backend.c 引用） */
const gchar *
cal_lunar_sub_name (gint month, gint day, gboolean leap_month)
{
    static gchar buf[16];   /* GTK 主线程单线程使用（同 weekday_name 模式） */

    g_return_val_if_fail (month >= 1 && month <= 12, "");
    g_return_val_if_fail (day >= 1 && day <= 30, "");

    if (day == 1)
    {
        g_snprintf (buf, sizeof (buf), "%s%s月",
                    leap_month ? "闰" : "", MONTH_NAMES[month - 1]);
        return buf;
    }
    return DAY_NAMES[day - 1];
}

/* ---- 后端单例 ---- */

static const CalTradBackend chinese_lunar_backend =
{
    "chinese-lunar",
    N_ ("Lunar (built-in)"),
    backend_convert,
    backend_format_day,
    backend_format_detail,
};

const CalTradBackend *
cal_trad_backend_chinese_lunar (void)
{
    return &chinese_lunar_backend;
}
