/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/chinese-lunar.c - 内置农历后端实现（design.md §3.10）
 *
 * 运行时纯自算、零依赖：压缩锚点年表 + 干支生肖数学推算。
 * 批次 F2 锚点表改版（2026-11-30 用户定稿，design.md §3.18）：
 * 每条 guint32 内嵌正月初一锚点（公历 1/21–2/21，bit 18–23），
 * 公历年内任意一天 O(1) 比较定位农历年（jd ≥ anchor(G) → 年 G，
 * 否则年 G−1），年内才逐月累加——链式逐年累加退役。
 * 表与覆盖（批次 F3 定稿，**按农历完整年计**——用户定夺 2026-11-30：
 * 农历年不按公历截断，覆盖 = 农历正月初一 .. 表末农历年腊月末）：
 *   "chinese-lunar"（中国农历）= CAS 官方年表 lunar-table-cas.h
 *     （农历 1821–2027 共 207 条，紫金山官方日历逐日提取 + 单年
 *     2027 日历补末端，纯官方数据零算法）——覆盖公历 1821-02-03
 *     （正月初一）.. 2028-01-25（农历 2027 腊月廿九）；
 *   "shouxing-lunar"（寿星农历）= 寿星锚点年表 lunar-table.h
 *     （农历 763–2056 共 1294 条，tyme4py 内核）——覆盖公历
 *     763-01-23（春节 763）.. 2057-02-03（农历 2056 腊月三十）；
 *     农历 762 为三库分歧年（用户定夺不入表），公历 763 春节前降级。
 * 范围外优雅降级（换算失败返回 FALSE，静默降级，非错误，§3.17）。
 *
 * 批次 F3（2026-11-30 用户定夺）命名重排 + 双实例：本文件为共享转换
 * 内核（LunarTableDesc 参数化）× 两份年表。id 跟随显示名（原
 * chinese-lunar 身份归 CAS 官方数据源）。
 */

#include "chinese-lunar.h"
#include "lunar-table.h"
#include "lunar-table-cas.h"

/* 年表描述：同一锚点格式 × 两份数据源（批次 F3） */
typedef struct
{
    const guint32 *entries;     /* 条目体 */
    gint base_year;             /* 表首农历年 = 索引 0 的公历年号 */
    gint years;                 /* 条目数 */
    gint first_year;            /* 覆盖起始公历年（寿星 763 = CAS 1900 =
                                 * 各自表首农历年正月初一） */
} LunarTableDesc;

static const LunarTableDesc SHOUXING_TABLE = {
    cal_lunar_table, CAL_LUNAR_TABLE_BASE_YEAR, CAL_LUNAR_TABLE_YEARS,
    CAL_LUNAR_TABLE_BASE_YEAR };   /* 763 = 表首农历完整年（正月初一起覆盖） */

static const LunarTableDesc CAS_TABLE = {
    cal_lunar_table_cas, CAL_LUNAR_TABLE_CAS_BASE_YEAR,
    CAL_LUNAR_TABLE_CAS_YEARS, CAL_LUNAR_TABLE_CAS_BASE_YEAR };

/* ---- 年表解码 ---- */

static guint32
year_entry (const LunarTableDesc *t, gint yi)   /* yi = 农历年 - base_year */
{
    return t->entries[yi];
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
anchor_julian (const LunarTableDesc *t, gint y)
{
    guint32 entry = year_entry (t, y - t->base_year);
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
    const LunarTableDesc *t = self->table;
    gint     y, m, d;
    gint32   jd, base;
    gint     remaining;
    gint     yi;
    guint32  entry;
    gint     leap_no;

    g_return_val_if_fail (day != NULL, FALSE);
    g_return_val_if_fail (out != NULL, FALSE);

    g_date_time_get_ymd (day, &y, &m, &d);
    if (y < t->first_year || y > t->base_year + t->years)
        return FALSE;                 /* 各自年表覆盖范围之外（月历装配钳位
                                         1–9999 下的纯防御分支） */
    {
        GDate  *date = g_date_new_dmy (d, (GDateMonth) m, (GDateYear) y);
        jd = g_date_get_julian (date);
        g_date_free (date);
    }

    /* 锚点定位农历年（O(1)，农历完整年口径——用户定夺 2026-11-30：
     * 农历年不按公历截断）：jd ≥ anchor(G) → 农历年 G，否则 G−1；
     * y = 表末公历年（base+years）时整年归入表末农历年（其腊月延伸
     * 至公历下一年春节前，超出部分由年内累加落空返回 FALSE） */
    yi = y;
    if (yi == t->base_year + t->years)
    {
        yi -= 1;
        base = anchor_julian (t, yi);
    }
    else
    {
        base = anchor_julian (t, yi);
        if (jd < base)
        {
            yi -= 1;
            if (yi < t->base_year)
                return FALSE;         /* 表首年正月初一之前（如 CAS
                                         1900-01-01..30、寿星 763-01-01..22） */
            base = anchor_julian (t, yi);
        }
    }

    entry = year_entry (t, yi - t->base_year);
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

/* 月名（不含"月"字：正/二/…/冬/腊，闰月加"闰"前缀如 闰六）——
 * 日历格式 %M 用（2026-12-21 用户需求：默认格式 "%M月" 自带"月"字），
 * 静态缓冲，单线程 */
const gchar *
cal_lunar_month_short_name (gint month, gboolean leap)
{
    static gchar buf[16];

    g_return_val_if_fail (month >= 1 && month <= 12, "");
    g_snprintf (buf, sizeof buf, "%s%s", leap ? "闰" : "",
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
 * 农历类后端共用（chinese-lunar / shouxing-lunar，批次 F3 双实例） */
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

/* ---- 后端实例（批次 F3 双实例：同一转换内核 × 两份年表） ----
 * id 跟随显示名（用户定夺）：chinese-lunar（中国农历）= CAS 官方数据
 * （紫金山官方日历逐日提取，农历 1900–2024，纯官方数据零算法）；
 * shouxing-lunar（寿星农历）= 寿星锚点年表（tyme4py 内核，762–2056）。
 * 转换/副行/干支推算共享；详情前缀 = 各自 display_msgid（gettext）。
 * 出厂默认 traditional-calendar = "chinese-lunar"（中国农历，官方数据），
 * 寿星农历为更宽窗口（763–2056）的选项。 */

static const CalTradBackend shouxing_lunar_backend =
{
    "shouxing-lunar",
    TRUE,                       /* lunar_kind：详情走 compose_lunar_detail */
    "Shouxing Lunar",
    &SHOUXING_TABLE,
    "763-2056",                 /* desc：农历完整年范围 */
    backend_convert,
    backend_format_day,
    backend_format_detail,
};

static const CalTradBackend chinese_lunar_backend =
{
    "chinese-lunar",
    TRUE,
    "Chinese Lunar",
    &CAS_TABLE,
    "1821-2027",
    backend_convert,
    backend_format_day,
    backend_format_detail,
};

const CalTradBackend *
cal_trad_backend_shouxing_lunar (void)
{
    return &shouxing_lunar_backend;
}

const CalTradBackend *
cal_trad_backend_chinese_lunar (void)
{
    return &chinese_lunar_backend;
}
