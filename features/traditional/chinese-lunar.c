/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/chinese-lunar.c - 内置农历后端实现（design.md §3.10）
 *
 * 运行时纯自算、零依赖：压缩锚点年表 + 干支生肖数学推算。
 * 批次 F2 锚点表改版（2026-11-30 用户定稿，design.md §3.18）：
 * 每条 guint32 内嵌正月初一锚点（公历 1/21–2/21，bit 18–23），
 * 公历年内任意一天 O(1) 比较定位农历年（jd ≥ anchor(G) → 年 G，
 * 否则年 G−1），年内才逐月累加——链式逐年累加退役。
 * 表 = 农历 762–2056 年（1295 条），公历骨架 763–2056 全覆盖；
 * 公历 763 年开头属农历 762 年年末段，由表首整年条目覆盖。
 * 范围依据 = 三库共识窗口（lunar_python/tyme4py/sxtwl 全量对比，
 * 763–2056 完全一致）；范围外（1–762、2057–9999）优雅降级
 * （换算失败返回 FALSE，静默降级，非错误，design.md §3.17）。
 */

#include "chinese-lunar.h"
#include "lunar-table.h"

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

/* 正月初一锚点 → 儒略日（表索引 y = 公历年号；锚点恒落同年 1/21–2/21） */
static gint32
anchor_julian (gint y)
{
    guint32 entry = year_entry (y - CAL_LUNAR_TABLE_BASE_YEAR);
    gint    am = 1 + ((entry >> 23) & 1);
    gint    ad = 1 + ((entry >> 18) & 0x1F);
    GDate  *date;
    gint32  jd;

    date = g_date_new_dmy (ad, (GDateMonth) am, (GDateYear) y);
    jd = g_date_get_julian (date);
    g_date_free (date);
    return jd;
}

/* ---- 换算（锚点定位 + 年内累加） ---- */

static gboolean
backend_convert (const CalTradBackend *self,
                 GDateTime            *day,
                 CalTradDate          *out)
{
    gint     y, m, d;
    gint32   jd, base;
    gint     remaining;
    gint     yi;
    guint32  entry;
    gint     leap_no;

    g_return_val_if_fail (day != NULL, FALSE);
    g_return_val_if_fail (out != NULL, FALSE);
    (void) self;

    g_date_time_get_ymd (day, &y, &m, &d);
    if (y < CAL_LUNAR_TABLE_BASE_YEAR + 1
        || y > CAL_LUNAR_TABLE_BASE_YEAR + CAL_LUNAR_TABLE_YEARS - 1)
        return FALSE;                 /* 公历 763–2056 之外（月历装配钳位
                                         1–9999 下的纯防御分支） */
    {
        GDate  *date = g_date_new_dmy (d, (GDateMonth) m, (GDateYear) y);
        jd = g_date_get_julian (date);
        g_date_free (date);
    }

    /* 锚点定位农历年：jd ≥ anchor(G) → 农历年 G，否则 G−1（表首年
     * 覆盖 G = 763 的年末段情形） */
    yi = y;
    base = anchor_julian (yi);
    if (jd < base)
    {
        yi -= 1;
        base = anchor_julian (yi);
    }

    entry = year_entry (yi - CAL_LUNAR_TABLE_BASE_YEAR);
    leap_no = entry & 0xF;
    remaining = jd - base;

    /* 年内逐月累加：月 1..12，闰月紧随其基础月之后 */
    for (m = 1; m <= 12; m++)
    {
        gint len = month_days_of (entry, m, FALSE);

        if (remaining < len)
        {
            out->year = yi;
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
                out->year = yi;
                out->month = leap_no;
                out->day = remaining + 1;
                out->leap_month = TRUE;
                out->month_days = llen;
                return TRUE;
            }
            remaining -= llen;
        }
    }

    return FALSE;                     /* 不可达：年表自洽（锚点年差 = 年长，
                                         生成期断言） */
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
    backend_convert,
    backend_format_day,
    backend_format_detail,
};

const CalTradBackend *
cal_trad_backend_chinese_lunar (void)
{
    return &chinese_lunar_backend;
}
