/*
 * tools/gen-lunar-table.c - 农历压缩年表离线生成器（design.md §3.10 / task 3.2）
 *
 * 一次性开发期工具：以 ICU chinese 历法为数据来源，生成 1900–2100 年
 * 农历压缩年表，输出 lunar-table.h 到标准输出：
 *
 *     ./gen-lunar-table > ../features/traditional/lunar-table.h
 *
 * 表编码（每 guint32，低→高位）：
 *   bit  0–3    闰月月号（0 = 无闰月；1–12）
 *   bit  4–16   正月–腊月各月大小（1 = 大月 30 天，0 = 小月 29 天）
 *   bit  17     闰月大小（1 = 大月，0 = 小月）
 *
 * 覆盖范围：农历 1900 年正月初一（公历 1900-01-31）至农历 2100 年腊月末。
 * ICU 只参与本工具的一次性数据生成；运行时换算为纯查表累加（chinese-lunar.c），
 * 与 ICU 再无关系。数据可信度由生成来源背书 + tests/test-lunar-icu.c 逐采样日
 * 一致性互验（内置实现 vs ICU，两套独立路径）。
 *
 * 生成器自带自检：锚点日期（1900-01-31 / 2025-01-29 / 2026-02-17 春节正日）、
 * 每年月数 12–13、月长 29–30、闰月至多一个且月号 = 其月序索引、年总天数 353–385。
 */

#include <glib.h>
#include <stdio.h>
#include <unicode/ucal.h>

#define LUNAR_BASE_YEAR 1900
#define LUNAR_YEARS     201          /* 1900–2100 */

typedef struct
{
    gint month_idx;   /* ICU UCAL_MONTH（0 基） */
    gint is_leap;     /* ICU UCAL_IS_LEAP_MONTH */
    gint len;         /* 该月天数（公历逐日累计） */
} MonthBucket;

typedef struct
{
    gint         year;             /* 农历年号 = ICU YEAR */
    GArray      *buckets;          /* MonthBucket，年内月序 */
} LunarYear;

/* UTC 时区下以当日正午查询，避免任何时区/DST 边界影响。
 * 注意：必须用 ucal_setMillis（纪元毫秒与历法无关）；ucal_setDateTime
 * 设置的是该历法自身字段（chinese 历的 YEAR/MONTH），不能喂公历日期。
 * 年号取 UCAL_EXTENDED_YEAR = 正月初一所在公历年（UCAL_YEAR 是 60 甲子
 * 循环年内序号，1984 年 = 1，不能用作年桶键）。 */
static UCalendar *
open_chinese_calendar (void)
{
    UErrorCode  ec = U_ZERO_ERROR;
    static const UChar utc[] = { 'U', 'T', 'C', 0 };
    UCalendar  *cal;

    cal = ucal_open (utc, 3, "en_US@calendar=chinese", UCAL_TRADITIONAL, &ec);
    if (U_FAILURE (ec))
        g_error ("ucal_open 失败: %s", u_errorName (ec));
    return cal;
}

static void
query_day (UCalendar *cal, gint y, gint m, gint d,
           gint *year, gint *month_idx, gint *is_leap, gint *day_of_month)
{
    UErrorCode ec = U_ZERO_ERROR;
    GDateTime *dt = g_date_time_new_utc (y, m, d, 12, 0, 0);
    gint64     ms = g_date_time_to_unix (dt) * G_GINT64_CONSTANT (1000);

    g_date_time_unref (dt);
    ucal_setMillis (cal, (UDate) ms, &ec);
    if (U_FAILURE (ec))
        g_error ("ucal_setMillis(%d-%d-%d) 失败: %s", y, m, d, u_errorName (ec));

    if (year)
        *year = (gint) ucal_get (cal, UCAL_EXTENDED_YEAR, &ec);
    if (month_idx)
        *month_idx = (gint) ucal_get (cal, UCAL_MONTH, &ec);
    if (is_leap)
        *is_leap = (gint) ucal_get (cal, UCAL_IS_LEAP_MONTH, &ec);
    if (day_of_month)
        *day_of_month = (gint) ucal_get (cal, UCAL_DAY_OF_MONTH, &ec);
}

/* ICU chinese 历字段语义（探针实测确认）：
 * - UCAL_EXTENDED_YEAR = 正月初一所在公历年（年桶键/农历年号）；
 * - UCAL_MONTH = 农历月号 - 1，闰月与基础月共用月号（闰二月亦为 1），
 *   UCAL_IS_LEAP_MONTH 区分；闰月之后月份无平移。
 * 故月号恒为 month_idx + 1。 */
static guint32
build_year_entry (const LunarYear *ly)
{
    guint32 entry = 0;
    guint   i;
    gint    leap_no = 0;

    g_assert_cmpuint (ly->buckets->len, >=, 12);
    g_assert_cmpuint (ly->buckets->len, <=, 13);

    for (i = 0; i < ly->buckets->len; i++)
    {
        MonthBucket *b = &g_array_index (ly->buckets, MonthBucket, i);
        gint month_no = b->month_idx + 1;

        g_assert_cmpint (b->len, >=, 29);
        g_assert_cmpint (b->len, <=, 30);
        g_assert_cmpint (month_no, >=, 1);
        g_assert_cmpint (month_no, <=, 12);

        if (b->is_leap)
        {
            /* 闰月至多一个 */
            g_assert_cmpint (leap_no, ==, 0);
            leap_no = month_no;
            if (b->len == 30)
                entry |= ((guint32) 1) << 17;
        }
        else
        {
            if (b->len == 30)
                entry |= ((guint32) 1) << (4 + month_no - 1);
        }
    }

    if (leap_no > 0)
        entry |= (guint32) leap_no;

    /* 月号覆盖校验：非闰月桶的月号应恰为 1..12 全集 */
    {
        gboolean seen[13] = { FALSE };

        for (i = 0; i < ly->buckets->len; i++)
        {
            MonthBucket *b = &g_array_index (ly->buckets, MonthBucket, i);
            gint month_no = b->month_idx + 1;

            if (!b->is_leap)
            {
                g_assert (!seen[month_no]);
                seen[month_no] = TRUE;
            }
        }
        for (i = 1; i <= 12; i++)
            g_assert (seen[i]);
    }

    return entry;
}

int
main (void)
{
    UCalendar *cal;
    GDate     *day;
    guint32    table[LUNAR_YEARS];
    gint       n_years = 0;
    LunarYear  cur = { 0, NULL };

    cal = open_chinese_calendar ();

    /* 锚点自检：1900-01-31 = 农历 1900 正月初一 */
    {
        gint y, mi, le, dm;
        query_day (cal, 1900, 1, 31, &y, &mi, &le, &dm);
        g_assert_cmpint (y, ==, 1900);
        g_assert_cmpint (mi, ==, 0);
        g_assert_cmpint (le, ==, 0);
        g_assert_cmpint (dm, ==, 1);
    }
    /* 锚点自检：2025-01-29 / 2026-02-17 = 春节正日 */
    {
        gint y, mi, le, dm;
        query_day (cal, 2025, 1, 29, &y, &mi, &le, &dm);
        g_assert_cmpint (y, ==, 2025);
        g_assert_cmpint (mi, ==, 0);
        g_assert_cmpint (dm, ==, 1);
        query_day (cal, 2026, 2, 17, &y, &mi, &le, &dm);
        g_assert_cmpint (y, ==, 2026);
        g_assert_cmpint (mi, ==, 0);
        g_assert_cmpint (le, ==, 0);
        g_assert_cmpint (dm, ==, 1);
        /* 全部诊断信息走 stderr：stdout 专用于头文件产物 */
        g_printerr ("锚点自检通过：1900-01-31 / 2025-01-29 / 2026-02-17 均为正月初一\n");
    }

    cur.buckets = g_array_new (FALSE, FALSE, sizeof (MonthBucket));
    day = g_date_new_dmy (31, G_DATE_JANUARY, 1900);

    while (1)
    {
        gint y, mi, le, dm;

        query_day (cal, g_date_get_year (day), g_date_get_month (day),
                   g_date_get_day (day), &y, &mi, &le, &dm);

        if (y > LUNAR_BASE_YEAR + LUNAR_YEARS - 1)
            break;                       /* 农历 2100 年已收满，遇 2101 年即止 */

        if (cur.year != y)
        {
            /* 新农历年开始：封存上一年（首日直接落入） */
            if (cur.year != 0)
            {
                g_assert_cmpint (n_years, <, LUNAR_YEARS);
                table[n_years++] = build_year_entry (&cur);
            }
            cur.year = y;
            g_array_set_size (cur.buckets, 0);
        }

        /* 同 (month_idx, is_leap) 桶即同一农历月，逐日累计月长 */
        if (cur.buckets->len > 0)
        {
            MonthBucket *last = &g_array_index (cur.buckets, MonthBucket,
                                                cur.buckets->len - 1);
            if (last->month_idx == mi && last->is_leap == le)
            {
                last->len++;
                goto next_day;
            }
        }
        {
            MonthBucket b = { mi, le, 1 };
            g_array_append_val (cur.buckets, b);
        }

next_day:
        g_date_add_days (day, 1);
    }

    /* 收尾：最后一个农历年（2100） */
    g_assert_cmpint (n_years, ==, LUNAR_YEARS - 1);
    table[n_years++] = build_year_entry (&cur);

    g_date_free (day);
    g_array_unref (cur.buckets);
    ucal_close (cal);

    /* 输出头文件 */
    g_print ("/*\n"
             " * features/traditional/lunar-table.h - 农历压缩年表（生成物，勿手改）\n"
             " *\n"
             " * 由 tools/gen-lunar-table.c 从 ICU chinese 历法一次性生成（%04d-%02d-%02d），\n"
             " * 覆盖农历 %d–%d 年。表编码（每 guint32，低→高位）：\n"
             " *   bit 0-3 闰月月号（0=无）；bit 4-16 各月大小（1=大月30天）；bit 17 闰月大小。\n"
             " * 运行时换算见 chinese-lunar.c（纯查表累加，零依赖）。\n"
             " */\n\n"
             "#ifndef __CAL_LUNAR_TABLE_H__\n"
             "#define __CAL_LUNAR_TABLE_H__\n\n"
             "#define CAL_LUNAR_TABLE_BASE_YEAR %d\n"
             "#define CAL_LUNAR_TABLE_YEARS %d\n\n"
             "static const guint32 cal_lunar_table[CAL_LUNAR_TABLE_YEARS] =\n{\n",
             1900, 1, 31, LUNAR_BASE_YEAR, LUNAR_BASE_YEAR + LUNAR_YEARS - 1,
             LUNAR_BASE_YEAR, LUNAR_YEARS);

    for (gint i = 0; i < LUNAR_YEARS; i++)
    {
        g_print ("    0x%08X,", table[i]);
        if ((i % 6) == 5 || i == LUNAR_YEARS - 1)
            g_print ("\n");
    }

    g_print ("};\n\n#endif /* !__CAL_LUNAR_TABLE_H__ */\n");

    /* 汇总信息打到 stderr，避免混入产物 */
    for (gint i = 0; i < LUNAR_YEARS; i++)
    {
        guint32 e = table[i];
        gint total = 0;
        for (gint m = 0; m < 12; m++)
            total += ((e >> (4 + m)) & 1) ? 30 : 29;
        if (e & 0xF)
            total += ((e >> 17) & 1) ? 30 : 29;
        g_assert_cmpint (total, >=, 353);
        g_assert_cmpint (total, <=, 385);
    }
    g_printerr ("生成完成：%d 个农历年（%d–%d），全部年长自检通过。\n",
                n_years, LUNAR_BASE_YEAR, LUNAR_BASE_YEAR + LUNAR_YEARS - 1);
    return 0;
}
