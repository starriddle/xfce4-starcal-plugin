/*
 * tests/test-icu-backend.c - ICU 运行时后端测试（design.md §3.10）
 *
 * 覆盖：本机可用路径探测（libicui18n 存在）、chinese 后端与内置农历逐日
 * 交叉验证（两套独立实现，2025–2027 全部 1096 天）、buddhist 锚点
 * （BE 年 = 公历 + 543）、format_day/detail、降级路径（注入不存在的
 * soname → 可用性 FALSE、换算/格式化静默失败）、festival-data 注册联动
 * （icu: 条目可用时参与匹配、降级时静默跳过）。
 */

#include <glib.h>
#include <glib/gi18n.h>
#include <locale.h>
#include <string.h>

#include "features/traditional/icu-backend.h"
#include "features/traditional/chinese-lunar.h"
#include "features/traditional/festival-data.h"

static void
write_file (const gchar *dir, const gchar *name, const gchar *content)
{
    gchar *path = g_build_filename (dir, name, NULL);

    g_assert_true (g_file_set_contents (path, content, -1, NULL));
    g_free (path);
}

static void
expect_convert (const CalTradBackend *backend, gint y, gint m, gint d,
                gint ey, gint em, gint ed, gboolean eleap, const gchar *ctx)
{
    GDateTime *day = g_date_time_new_local (y, m, d, 12, 0, 0);
    CalTradDate out = { 0, };
    gboolean ok = backend->convert (backend, day, &out);

    if (!ok || out.year != ey || out.month != em || out.day != ed
        || out.leap_month != eleap)
    {
        g_printerr ("锚点失败[%s]: %04d-%02d-%02d → %s 期望=(%d, %d月%s, %d)\n",
                    ctx, y, m, d, ok ? "不符" : "失败",
                    ey, em, eleap ? "闰" : "", ed);
        g_assert_not_reached ();
    }
    g_date_time_unref (day);
}

static void
test_available_path (void)
{
    const CalTradBackend *chinese = cal_trad_backend_icu_chinese ();
    const CalTradBackend *buddhist = cal_trad_backend_icu_buddhist ();

    cal_trad_icu_init ();
    if (!cal_trad_icu_available ())
    {
        g_print ("（跳过：本机无 libicui18n，可用路径无法验证）\n");
        return;
    }

    /* chinese：春节/除夕/闰月锚点（与内置农历同约定） */
    expect_convert (chinese, 2026, 2, 17, 2026, 1, 1, FALSE, "2026 春节");
    expect_convert (chinese, 2026, 2, 16, 2025, 12, 29, FALSE, "2026 除夕");
    expect_convert (chinese, 2025, 7, 25, 2025, 6, 1, TRUE, "2025 闰六月初一");

    /* chinese 与内置农历逐日交叉验证（2025–2027 全部天数） */
    {
        CalTradBackend *builtin = (CalTradBackend *) cal_trad_backend_lunar_zh ();
        GDateTime *day = g_date_time_new_local (2025, 1, 1, 12, 0, 0);
        gint checked = 0;

        while (g_date_time_get_year (day) <= 2027)
        {
            CalTradDate a = { 0, }, b = { 0, };
            GDateTime *next;

            g_assert_true (builtin->convert (builtin, day, &a));
            g_assert_true (chinese->convert (chinese, day, &b));
            g_assert_cmpint (a.year, ==, b.year);
            g_assert_cmpint (a.month, ==, b.month);
            g_assert_cmpint (a.day, ==, b.day);
            g_assert_cmpint (a.leap_month, ==, b.leap_month);
            g_assert_cmpint (a.month_days, ==, b.month_days);
            checked++;

            next = g_date_time_add_days (day, 1);
            g_date_time_unref (day);
            day = next;
        }
        g_date_time_unref (day);
        g_print ("chinese vs 内置农历逐日一致（%d 天）\n", checked);
    }

    /* buddhist：BE 年 = 公历 + 543，月日同公历 */
    expect_convert (buddhist, 2026, 2, 17, 2026 + 543, 2, 17, FALSE, "buddhist 2569");
    expect_convert (buddhist, 1941, 12, 7, 1941 + 543, 12, 7, FALSE, "buddhist 2484");

    /* 文本：副行数字；详情非空 */
    {
        GDateTime *day = g_date_time_new_local (2026, 2, 17, 12, 0, 0);
        CalTradDate ld = { 0, };
        gchar *text;

        g_assert_true (chinese->convert (chinese, day, &ld));
        text = chinese->format_day (chinese, &ld);
        /* 2026-11-07 副行定制：初一 → 中文月名（与内置农历共用名称表） */
        g_assert_cmpstr (text, ==, "正月");
        g_free (text);
        text = chinese->format_detail (chinese, &ld);
        g_assert_nonnull (text);
        g_assert_true (*text != '\0');
        g_free (text);
        g_date_time_unref (day);
    }
}

static void
test_festival_integration (void)
{
    gchar *sys = g_dir_make_tmp ("cal-icu-sys-XXXXXX", NULL);
    gchar *usr = g_dir_make_tmp ("cal-icu-usr-XXXXXX", NULL);
    CalFestivalData *own;
    GDateTime *day;
    GPtrArray *hits;

    write_file (sys, "icu-type.conf",
        "[general]\n"
        "id = icu-test-type\n"
        "name = ICU Test\n"
        "\n"
        "[item/bs-1]\n"
        "name = BS\n"
        "name[zh_CN] = 佛历节\n"
        "type = icu:buddhist\n"
        "month = 2\n"
        "day = 17\n");

    /* 独立 data 实例 + 手动注册（模拟 init 的注册动作）验证联动 */
    own = cal_festival_data_new_for_dir (sys, usr);

    /* 注册前：icu:buddhist 条目静默跳过 */
    day = g_date_time_new_local (2026, 2, 17, 12, 0, 0);
    hits = cal_festival_data_get_hits (own, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);

    if (cal_trad_icu_available ())
        cal_festival_data_add_calendar (own, "icu:buddhist",
                                        cal_trad_icu_convert_buddhist);
    /* 注册后：佛历 2/17 = 公历 2/17 命中 */
    hits = cal_festival_data_get_hits (own, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    g_object_unref (own);
    g_free (sys);
    g_free (usr);
}

static void
test_degraded_path (void)
{
    const gchar *impossible[] = { "libicui18n-does-not-exist.so.99", NULL };
    const CalTradBackend *chinese = cal_trad_backend_icu_chinese ();
    GDateTime *day;
    CalTradDate out = { 0, };

    /* 注入不可加载 soname → 降级 */
    g_assert_false (cal_trad_icu_probe (impossible));
    g_assert_false (cal_trad_icu_available ());

    day = g_date_time_new_local (2026, 2, 17, 12, 0, 0);
    g_assert_false (chinese->convert (chinese, day, &out));
    g_assert_null (chinese->format_detail (chinese, &out));
    g_date_time_unref (day);

    /* 恢复本机默认探测（后续测试/真实运行不受影响） */
    cal_trad_icu_probe (cal_trad_icu_default_candidates ());
}

int
main (void)
{
    setlocale (LC_ALL, "");

    test_available_path ();
    test_festival_integration ();
    test_degraded_path ();

    g_print ("OK: ICU 后端测试全部通过\n");
    return 0;
}
