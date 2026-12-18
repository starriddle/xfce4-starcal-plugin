/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * tests/test-lunar-sx.c - 农历运行时换算验证（批次 F，design.md
 * §3.18）。分层语义（2026-11-14 用户更正定稿）：**数据层** = 寿星
 * （lunar-python）生成的年表即新的内置数据、本身为权威（外部背书：
 * 节气对照 HKO 240/240、春节 2026/2027 与法定假日数据互证），无需
 * 一致性比对；**实现层** = C 运行时换算（查表累加/月干支推算）为
 * 验证对象——本测试以寿星生成的期望值（tests/lunar-oracle-sx.txt，
 * tools/gen-lunar-table.py --oracle 生成）验证实现正确性。
 *
 * 样本口径：每个农历月的初一日、十五日、月末（7458 行；为原 ICU
 * 采样口径"初一/十五/腊月末"的扩展——且以真实公历日期为采样基准，
 * 不依赖被测结果自评）。字段 = 公历年 月 日 | 期望农历年 月号
 * 闰(0/1) 月内日序。测试逐公历日换算，与样本两指针同步比对。
 * 另含已知日期锚点（2025-01-29、2026-02-17 春节正日、2026-02-16 除夕、
 * 2023/2025 闰月样本、干支生肖文本、范围外静默失败）。
 * 测试不安装、不进插件 .so，仅 meson test 运行（ORACLE_FILE 由
 * meson test env 指向源码树内 oracle 文件）。
 */

#include <glib.h>
#include <glib/gi18n.h>
#include <stdio.h>

#include "features/traditional/chinese-lunar.h"

typedef struct
{
    gint gy, gm, gd;            /* 公历日期 */
    gint year, month, day;      /* 期望农历 */
    gint leap;                  /* 0/1（gint 便于 sscanf 直读） */
} OracleRow;

static OracleRow *rows = NULL;
static gsize n_rows = 0;
static gsize row_idx = 0;
static gint failures = 0;
static gint samples = 0;
static gint leap_samples = 0;

static void
load_oracle (void)
{
    const gchar *path = g_getenv ("ORACLE_FILE");
    FILE *fp;
    gchar line[256];
    GArray *arr;
    gint prev = 0;

    if (path == NULL || *path == '\0')
        g_error ("ORACLE_FILE 未设置（meson test env 应指向 "
                 "tests/lunar-oracle-sx.txt）");
    fp = fopen (path, "r");
    if (fp == NULL)
        g_error ("oracle 文件打开失败: %s", path);

    arr = g_array_new (FALSE, FALSE, sizeof (OracleRow));
    while (fgets (line, sizeof line, fp) != NULL)
    {
        OracleRow r;
        gint y, m, d, ly, lm, lp, dom;

        if (line[0] == '#')
            continue;
        if (sscanf (line, "%d %d %d %d %d %d %d",
                    &y, &m, &d, &ly, &lm, &lp, &dom) != 7)
            continue;
        if (y * 10000 + m * 100 + d <= prev)
            g_error ("oracle 文件日期非递增: %04d-%02d-%02d", y, m, d);
        prev = y * 10000 + m * 100 + d;

        r.gy = y; r.gm = m; r.gd = d;
        r.year = ly; r.month = lm; r.leap = lp; r.day = dom;
        g_array_append_vals (arr, &r, 1);
    }
    fclose (fp);
    n_rows = arr->len;
    rows = (OracleRow *) g_array_free (arr, FALSE);
    if (n_rows == 0)
        g_error ("oracle 文件为空: %s", path);
}

/* oracle 两指针同步比对：本日在 oracle 口径内才比对 */
static void
compare_sample (gint gy, gint gm, gint gd, const CalTradDate *mine)
{
    OracleRow *r;

    while (row_idx < n_rows
           && (rows[row_idx].gy < gy
               || (rows[row_idx].gy == gy
                   && (rows[row_idx].gm < gm
                       || (rows[row_idx].gm == gm
                           && rows[row_idx].gd < gd)))))
        row_idx++;

    if (row_idx >= n_rows || rows[row_idx].gy != gy
        || rows[row_idx].gm != gm || rows[row_idx].gd != gd)
        return;

    r = &rows[row_idx];
    samples++;
    if (mine->leap_month)
        leap_samples++;

    if (mine->year != r->year || mine->month != r->month
        || mine->day != r->day || mine->leap_month != (r->leap != 0))
    {
        failures++;
        g_printerr ("不一致: 公历 %04d-%02d-%02d  内置=(%d, %d月%s, %d)  "
                    "寿星=(%d, %d月%s, %d)\n",
                    gy, gm, gd,
                    mine->year, mine->month,
                    mine->leap_month ? "闰" : "", mine->day,
                    r->year, r->month, r->leap ? "闰" : "", r->day);
    }
}

static void
expect_on (CalTradBackend *backend, gint gy, gint gm, gint gd,
           gint year, gint month, gint day, gboolean leap,
           const gchar *context)
{
    GDateTime *dt = g_date_time_new_local (gy, gm, gd, 12, 0, 0);
    CalTradDate out = { 0, };
    gboolean ok;

    ok = backend->convert (backend, dt, &out);
    if (!ok || out.year != year || out.month != month || out.day != day
        || out.leap_month != leap)
    {
        failures++;
        g_printerr ("锚点失败[%s]: %04d-%02d-%02d → %s 期望=(%d, %d月%s, %d)\n",
                    context, gy, gm, gd, ok ? "换算不符" : "换算失败",
                    year, month, leap ? "闰" : "", day);
    }
    g_date_time_unref (dt);
}

int
main (void)
{
    /* 批次 F3：oracle = 寿星（tyme4py）数据 → 走查寿星农历后端 */
    CalTradBackend *backend = (CalTradBackend *) cal_trad_backend_shouxing_lunar ();
    GDate *day = g_date_new_dmy (23, G_DATE_JANUARY, 763);
    gint   last_gy = 0, last_gm = 0, last_gd = 0;

    load_oracle ();

    /* 逐公历日换算，oracle 两指针同步比对（农历完整年口径：
     * 763-01-23 春节 .. 2057-02-03 农历 2056 腊月三十） */
    {
        GDate end;
        gint32 end_jd;
        g_date_clear (&end, 1);
        g_date_set_dmy (&end, 3, G_DATE_FEBRUARY, 2057);
        end_jd = (gint32) g_date_get_julian (&end);
        while ((gint32) g_date_get_julian (day) <= end_jd)
    {
        gint gy = (gint) g_date_get_year (day);
        gint gm = (gint) g_date_get_month (day);
        gint gd = (gint) g_date_get_day (day);
        GDateTime *dt = g_date_time_new_local (gy, gm, gd, 12, 0, 0);
        CalTradDate mine = { 0, };
        gboolean ok = backend->convert (backend, dt, &mine);

        g_date_time_unref (dt);

        if (!ok)
        {
            /* 表范围内不得失败（2057-02-03 落在农历 2056 腊月三十） */
            failures++;
            g_printerr ("换算失败: %04d-%02d-%02d（表范围内不应发生）\n", gy, gm, gd);
        }
        else
        {
            compare_sample (gy, gm, gd, &mine);
        }

        last_gy = gy; last_gm = gm; last_gd = gd;
        g_date_add_days (day, 1);
    }
    }
    g_date_free (day);

    /* 边界锚点（批次 F3 农历完整年口径：表首 = 春节 763 =
     * 农历 763 正月初一；表尾 = 农历 2056 腊月三十/除夕 2057-02-03） */
    expect_on (backend, 763, 1, 23, 763, 1, 1, FALSE, "763 春节（表首正月初一）");
    expect_on (backend, 2057, 2, 3, 2056, 12, 30, FALSE, "农历 2056 除夕（腊月三十）");

    /* 已知日期锚点（design.md §3.18 + 用户法定假日数据） */
    expect_on (backend, 2025, 1, 29, 2025, 1, 1, FALSE, "2025 春节");
    expect_on (backend, 2026, 2, 17, 2026, 1, 1, FALSE, "2026 春节");
    expect_on (backend, 2026, 2, 16, 2025, 12, 29, FALSE, "2026 除夕（腊月小）");
    expect_on (backend, 2027, 2, 5, 2026, 12, 29, FALSE, "2027 除夕（寿星：腊月小）");
    expect_on (backend, 2027, 2, 6, 2027, 1, 1, FALSE, "2027 春节（ICU 分歧修正后）");
    expect_on (backend, 2023, 3, 22, 2023, 2, 1, TRUE, "2023 闰二月初一");
    expect_on (backend, 2025, 7, 25, 2025, 6, 1, TRUE, "2025 闰六月初一");

    /* 文本锚点：干支生肖与月日名 */
    {
        GDateTime *dt = g_date_time_new_local (2026, 2, 17, 12, 0, 0);
        CalTradDate out = { 0, };
        gchar *text;

        if (backend->convert (backend, dt, &out))
        {
            text = backend->format_detail (backend, &out);
            if (g_strcmp0 (text, "丙午年（马）正月初一") != 0)
            {
                failures++;
                g_printerr ("详情文本不符: 2026-02-17 → %s（期望 丙午年（马）正月初一）\n", text);
            }
            g_free (text);

            text = backend->format_day (backend, &out);
            /* 2026-11-07 副行定制：初一 → 中文月名 */
            if (g_strcmp0 (text, "正月") != 0)
            {
                failures++;
                g_printerr ("副行文本不符: 2026-02-17 → %s（期望 正月）\n", text);
            }
            g_free (text);
        }
        g_date_time_unref (dt);

        /* 干支周期锚点：1984 甲子年 */
        dt = g_date_time_new_local (1984, 2, 2, 12, 0, 0);
        if (backend->convert (backend, dt, &out))
        {
            text = backend->format_detail (backend, &out);
            if (!g_str_has_prefix (text, "甲子年（鼠）"))
            {
                failures++;
                g_printerr ("干支不符: 1984-02-02 → %s（期望 甲子年（鼠）…）\n", text);
            }
            g_free (text);
        }
        g_date_time_unref (dt);
    }

    /* 范围外静默失败（design.md §3.17；农历完整年 763–2056）——
     * 春节前属农历 762（三库分歧年，不入表）、春节 2057 起属农历 2057 */
    {
        GDateTime *dt = g_date_time_new_local (763, 1, 22, 12, 0, 0);
        CalTradDate out = { 0, };

        if (backend->convert (backend, dt, &out))
        {
            failures++;
            g_printerr ("范围外(763-01-22)应返回 FALSE\n");
        }
        g_date_time_unref (dt);

        dt = g_date_time_new_local (2057, 2, 4, 12, 0, 0);
        if (backend->convert (backend, dt, &out))
        {
            failures++;
            g_printerr ("范围外(2057-02-04 春节)应返回 FALSE\n");
        }
        g_date_time_unref (dt);
    }

    /* 批次 F3：中国农历（chinese-lunar，CAS 官方年表 1821–2027）锚点 */
    {
        CalTradBackend *cas = (CalTradBackend *) cal_trad_backend_chinese_lunar ();

        expect_on (cas, 1821, 2, 3, 1821, 1, 1, FALSE,
                   "CAS 1821 正月初一（表首）");
        expect_on (cas, 1900, 1, 31, 1900, 1, 1, FALSE,
                   "CAS 1900 正月初一");
        expect_on (cas, 2026, 2, 17, 2026, 1, 1, FALSE, "CAS 2026 春节");
        expect_on (cas, 2026, 12, 31, 2026, 11, 23, FALSE, "CAS 2026 年末（冬月廿三）");
        /* 农历完整年口径：农历 2026 腊月延伸至 2027-02-05（春节 2027 前一日） */
        expect_on (cas, 2027, 1, 1, 2026, 11, 24, FALSE, "CAS 2027 年首（农历 2026 冬月廿四）");
        expect_on (cas, 2027, 2, 5, 2026, 12, 29, FALSE, "CAS 农历 2026 腊月廿九");
        expect_on (cas, 2027, 2, 6, 2027, 1, 1, FALSE, "CAS 2027 春节");
        expect_on (cas, 2027, 12, 31, 2027, 12, 4, FALSE, "CAS 2027 年末（腊月初四）");
        expect_on (cas, 2028, 1, 25, 2027, 12, 29, FALSE,
                   "CAS 农历 2027 腊月廿九（表尾）");
        /* 范围外：表 = 农历完整年 1821–2027（公历 1821-02-03..2028-01-25） */
        {
            GDateTime *dt = g_date_time_new_local (1821, 2, 2, 12, 0, 0);
            CalTradDate out = { 0, };

            if (cas->convert (cas, dt, &out))
            {
                failures++;
                g_printerr ("CAS 范围外(1821-02-02 表首前)应返回 FALSE\n");
            }
            g_date_time_unref (dt);

            dt = g_date_time_new_local (2028, 1, 26, 12, 0, 0);
            if (cas->convert (cas, dt, &out))
            {
                failures++;
                g_printerr ("CAS 范围外(2028-01-26 春节)应返回 FALSE\n");
            }
            g_date_time_unref (dt);
        }
    }

    if (failures > 0)
    {
        g_printerr ("FAILED: %d 处不一致（采样 %d，其中闰月 %d；末日样本 %04d-%02d-%02d）\n",
                    failures, samples, leap_samples, last_gy, last_gm, last_gd);
        return 1;
    }

    g_print ("OK: 农历运行时换算与寿星生成数据一致（实现验证通过；采样 %d 日，其中闰月 %d；扫描至 %04d-%02d-%02d）\n",
             samples, leap_samples, last_gy, last_gm, last_gd);
    return 0;
}
