/*
 * tests/test-lunar-icu.c - 内置农历 vs ICU chinese 历法一致性测试（design.md §3.18）
 *
 * 采样（约 1900–2100 全公历日逐日换算后筛选）：
 *   - 每个农历月的初一并、十五并；
 *   - 每个农历年的末日（腊月末，含闰腊月形态）；
 * 全部与 ICU chinese 历法（权威 oracle）比对 year/month/day/leap_month。
 * 另含已知日期锚点（2025-01-29、2026-02-17 春节正日、2026-02-16 除夕、
 * 2023/2025 闰月样本、干支生肖文本、范围外静默失败）。
 *
 * ICU 字段语义（生成器同款）：EXTENDED_YEAR = 正月初一所在公历年；
 * MONTH = 月号-1（闰月与基础月共用月号，IS_LEAP 区分）。
 * 测试不安装、不进插件 .so，仅 meson test 运行。
 */

#include <glib.h>
#include <glib/gi18n.h>
#include <stdio.h>
#include <unicode/ucal.h>

#include "features/traditional/chinese-lunar.h"

static UCalendar *oracle = NULL;
static gint failures = 0;
static gint samples = 0;
static gint leap_samples = 0;

static UCalendar *
open_oracle (void)
{
    UErrorCode ec = U_ZERO_ERROR;
    static const UChar utc[] = { 'U', 'T', 'C', 0 };

    UCalendar *cal = ucal_open (utc, 3, "en_US@calendar=chinese",
                                UCAL_TRADITIONAL, &ec);
    if (U_FAILURE (ec))
        g_error ("打开 ICU chinese 历法失败: %s", u_errorName (ec));
    return cal;
}

/* ICU 权威读数（月号已还原为 1 基） */
static void
oracle_query (gint y, gint m, gint d,
              gint *year, gint *month_no, gint *is_leap, gint *dom)
{
    UErrorCode ec = U_ZERO_ERROR;
    GDateTime *dt = g_date_time_new_utc (y, m, d, 12, 0, 0);

    ucal_setMillis (oracle, (UDate) (g_date_time_to_unix (dt) * G_GINT64_CONSTANT (1000)), &ec);
    g_date_time_unref (dt);
    if (U_FAILURE (ec))
        g_error ("ucal_setMillis(%d-%d-%d) 失败: %s", y, m, d, u_errorName (ec));

    *year = (gint) ucal_get (oracle, UCAL_EXTENDED_YEAR, &ec);
    *month_no = (gint) ucal_get (oracle, UCAL_MONTH, &ec) + 1;
    *is_leap = (gint) ucal_get (oracle, UCAL_IS_LEAP_MONTH, &ec);
    *dom = (gint) ucal_get (oracle, UCAL_DAY_OF_MONTH, &ec);
}

static void
compare_sample (gint gy, gint gm, gint gd, const CalTradDate *mine)
{
    gint oy, omn, oleap, odom;

    oracle_query (gy, gm, gd, &oy, &omn, &oleap, &odom);
    samples++;
    if (mine->leap_month)
        leap_samples++;

    if (mine->year != oy || mine->month != omn || mine->day != odom
        || mine->leap_month != (oleap != 0))
    {
        failures++;
        g_printerr ("不一致: 公历 %04d-%02d-%02d  内置=(%d, %d月%s, %d)  "
                    "ICU=(%d, %d月%s, %d)\n",
                    gy, gm, gd,
                    mine->year, mine->month,
                    mine->leap_month ? "闰" : "", mine->day,
                    oy, omn, oleap ? "闰" : "", odom);
    }
}

static void
expect_anchor (gint gy, gint gm, gint gd,
               gint year, gint month, gint day, gboolean leap,
               const gchar *context)
{
    CalTradBackend *backend = (CalTradBackend *) cal_trad_backend_lunar_zh ();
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
    CalTradBackend *backend = (CalTradBackend *) cal_trad_backend_lunar_zh ();
    GDate *day = g_date_new_dmy (31, G_DATE_JANUARY, 1900);
    gint   last_gy = 0, last_gm = 0, last_gd = 0;

    oracle = open_oracle ();

    /* 逐公历日换算，按采样条件比对（1900-01-31 .. 2100-12-31） */
    while (g_date_get_year (day) <= 2100)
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
            /* 表范围内不得失败（2100-12-31 落在农历 2100 年内） */
            failures++;
            g_printerr ("换算失败: %04d-%02d-%02d（表范围内不应发生）\n", gy, gm, gd);
        }
        else if (mine.day == 1 || mine.day == 15
                 || (mine.month == 12 && mine.day == mine.month_days))
        {
            compare_sample (gy, gm, gd, &mine);
        }

        last_gy = gy; last_gm = gm; last_gd = gd;
        g_date_add_days (day, 1);
    }
    g_date_free (day);

    /* 已知日期锚点（design.md §3.18 + 用户数据） */
    expect_anchor (2025, 1, 29, 2025, 1, 1, FALSE, "2025 春节");
    expect_anchor (2026, 2, 17, 2026, 1, 1, FALSE, "2026 春节");
    expect_anchor (2026, 2, 16, 2025, 12, 29, FALSE, "2026 除夕（腊月小）");
    expect_anchor (2023, 3, 22, 2023, 2, 1, TRUE, "2023 闰二月初一");
    expect_anchor (2025, 7, 25, 2025, 6, 1, TRUE, "2025 闰六月初一");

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

    /* 范围外静默失败（design.md §3.17） */
    {
        GDateTime *dt = g_date_time_new_local (1899, 12, 31, 12, 0, 0);
        CalTradDate out = { 0, };

        if (backend->convert (backend, dt, &out))
        {
            failures++;
            g_printerr ("范围外(1899-12-31)应返回 FALSE\n");
        }
        g_date_time_unref (dt);

        dt = g_date_time_new_local (2101, 6, 1, 12, 0, 0);
        if (backend->convert (backend, dt, &out))
        {
            failures++;
            g_printerr ("范围外(2101-06-01)应返回 FALSE\n");
        }
        g_date_time_unref (dt);
    }

    if (failures > 0)
    {
        g_printerr ("FAILED: %d 处不一致（采样 %d，其中闰月 %d；末日样本 %04d-%02d-%02d）\n",
                    failures, samples, leap_samples, last_gy, last_gm, last_gd);
        return 1;
    }

    g_print ("OK: 内置农历与 ICU chinese 一致（采样 %d 日，其中闰月 %d；扫描至 %04d-%02d-%02d）\n",
             samples, leap_samples, last_gy, last_gm, last_gd);
    return 0;
}
