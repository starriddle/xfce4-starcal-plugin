/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * tests/test-solar-terms.c - 节气数据测试（阶段 5 批次 A，design.md §3.21）
 *
 * 依据已安装的官方数据文件（香港天文台，2019–2028）验证：类别注册、
 * 锚点时刻、年内计数与间隔合理性、副行解析。读取 FESTIVAL_DATADIR
 * （未安装则跳过）；时刻键解析的单元测试在 test-festival-data.c。
 */

#include "features/traditional/festival-data.h"
#include <locale.h>
#include "config.h"

typedef struct
{
    gint year, month, day;
    const gchar *zh;            /* name[zh_CN]（测试以 zh 环境为准，见下） */
    gint hour, minute;
} SolarAnchor;

/* 官方锚点（CAS 官方日历，逐分钟；含 1821 表首与 2027 表末） */
static const SolarAnchor ANCHORS[] = {
    { 1821,  1,  5, "小寒", 21, 57 },
    { 2021,  1,  5, "小寒", 11, 23 },
    { 2026,  2,  4, "立春",  4,  2 },
    { 2026,  4,  5, "清明",  2, 40 },
    { 2026, 12, 22, "冬至",  4, 50 },
    { 2027,  2,  4, "立春",  9, 46 },
    { 2027, 12, 22, "冬至", 10, 42 },
};

/* 寿星锚点（chinese-solar-term-sx.conf，秒级；2024 小雪为与官方
 * ±31s 对照的边界条目——真值 :30 附近，寿星算到 :31） */
typedef struct
{
    gint year, month, day;
    const gchar *zh;
    gint hour, minute, second;
} SolarSxAnchor;

static const SolarSxAnchor SX_ANCHORS[] = {
    { 2024, 11, 22, "小雪",  3, 56, 31 },
    { 2027,  4,  5, "清明",  8, 17, 31 },
};

static gboolean locale_is_zh = FALSE;

/* 日命中里找中国节气（CAS）条目；无则 NULL（item 归 data 所有） */
static CalFestivalItem *
cas_item_on (CalFestivalData *data, gint y, gint m, gint d)
{
    GDateTime *day = g_date_time_new_local (y, m, d, 12, 0, 0);
    GPtrArray *hits = cal_festival_data_get_hits (data, day, NULL);
    CalFestivalItem *out = NULL;
    guint i;

    for (i = 0; i < hits->len && out == NULL; i++)
    {
        CalFestivalItem *item = g_ptr_array_index (hits, i);

        if (g_strcmp0 (item->type_id, "chinese-solar-term-cas") == 0)
            out = item;
    }
    g_ptr_array_unref (hits);
    g_date_time_unref (day);
    return out;
}

int
main (void)
{
    const gchar *loc;
    const gchar *extra;
    CalFestivalData *data;
    gchar *usr_dir;
    gint a;

    setlocale (LC_ALL, "");
    loc = setlocale (LC_MESSAGES, NULL);
    locale_is_zh = (loc != NULL && g_str_has_prefix (loc, "zh"));

    /* 批次 F3：节气源改内置编译表（不依赖任何数据文件/目录）；
     * FESTIVAL_EXTRA_DIR 仅供其余节日类别的装载 */
    extra = g_getenv ("FESTIVAL_EXTRA_DIR");
    if (extra == NULL || !g_file_test (extra, G_FILE_TEST_IS_DIR))
    {
        g_print ("（跳过：扩展节气数据目录未提供）\n");
        return 0;
    }

    usr_dir = g_dir_make_tmp ("cal-solar-usr-XXXXXX", NULL);
    data = cal_festival_data_new_for_dir (extra, usr_dir);

    /* 类别注册（批次 F3：双内置——寿星节气/中国节气；HKO 已移除） */
    {
        GPtrArray *cats = cal_festival_data_get_categories (data);
        gboolean has_cas = FALSE, has_sx = FALSE;
        guint i;

        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);

            if (g_strcmp0 (cat->type_id, "chinese-solar-term-cas") == 0)
                has_cas = TRUE;
            if (g_strcmp0 (cat->type_id, "chinese-solar-term-sx") == 0)
                has_sx = TRUE;
        }
        g_ptr_array_unref (cats);
        if (!has_cas)
            g_error ("类别 chinese-solar-term-cas 未注册");
        if (!has_sx)
            g_error ("类别 chinese-solar-term-sx 未注册");
    }

    /* 锚点：日期 + 时刻 + 名称 */
    for (a = 0; a < (gint) G_N_ELEMENTS (ANCHORS); a++)
    {
        const SolarAnchor *an = &ANCHORS[a];
        GDateTime *day = g_date_time_new_local (an->year, an->month,
                                                an->day, 12, 0, 0);
        GPtrArray *hits = cal_festival_data_get_hits (data, day, NULL);
        gboolean found = FALSE;
        guint i;

        for (i = 0; i < hits->len && !found; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);

            if (g_strcmp0 (item->type_id, "chinese-solar-term-cas") != 0)
                continue;
            found = TRUE;
            g_assert_true (item->has_time && !item->has_second);
            g_assert_cmpint (item->hour, ==, an->hour);
            g_assert_cmpint (item->minute, ==, an->minute);
            g_assert_true (g_strcmp0 (item->name,
                                      locale_is_zh ? an->zh
                                                   : item->name) == 0);
        }
        g_ptr_array_unref (hits);
        g_date_time_unref (day);
        if (!found)
            g_error ("锚点未命中：%04d-%02d-%02d %s",
                     an->year, an->month, an->day, an->zh);
    }

    /* 寿星锚点：日期 + 秒级时刻（has_second 必须为真） */
    for (a = 0; a < (gint) G_N_ELEMENTS (SX_ANCHORS); a++)
    {
        const SolarSxAnchor *an = &SX_ANCHORS[a];
        GDateTime *day = g_date_time_new_local (an->year, an->month,
                                                an->day, 12, 0, 0);
        GPtrArray *hits = cal_festival_data_get_hits (data, day, NULL);
        gboolean found = FALSE;
        guint i;

        for (i = 0; i < hits->len && !found; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);

            if (g_strcmp0 (item->type_id, "chinese-solar-term-sx") != 0)
                continue;
            found = TRUE;
            g_assert_true (item->has_time && item->has_second);
            g_assert_cmpint (item->hour, ==, an->hour);
            g_assert_cmpint (item->minute, ==, an->minute);
            g_assert_cmpint (item->second, ==, an->second);
        }
        g_ptr_array_unref (hits);
        g_date_time_unref (day);
        if (!found)
            g_error ("寿星锚点未命中：%04d-%02d-%02d %s",
                     an->year, an->month, an->day, an->zh);
    }

    /* 2026 年内计数（双内置各 24）与间隔合理性（14–16 天） */
    {
        gint64 prev_unix = 0;
        gint count = 0, count_sx = 0;
        gint d;

        for (d = 1; d <= 365; d++)
        {
            GDateTime *day = g_date_time_new_local (2026, 1, 1, 12, 0, 0);
            GDateTime *cur = g_date_time_add_days (day, d - 1);
            GPtrArray *hits = cal_festival_data_get_hits (data, cur, NULL);
            guint i;

            for (i = 0; i < hits->len; i++)
            {
                CalFestivalItem *item = g_ptr_array_index (hits, i);

                if (g_strcmp0 (item->type_id, "chinese-solar-term-cas") == 0)
                {
                    count++;
                    if (prev_unix != 0)
                    {
                        gint64 gap = (g_date_time_to_unix (cur) - prev_unix)
                                     / 86400;

                        g_assert_cmpint (gap, >=, 14);
                        g_assert_cmpint (gap, <=, 16);
                    }
                    prev_unix = g_date_time_to_unix (cur);
                }
                else if (g_strcmp0 (item->type_id,
                                    "chinese-solar-term-sx") == 0)
                {
                    count_sx++;
                }
            }
            g_ptr_array_unref (hits);
            g_date_time_unref (cur);
            g_date_time_unref (day);
        }
        g_assert_cmpint (count, ==, 24);
        g_assert_cmpint (count_sx, ==, 24);
    }

    /* 寿星全量边界：763 起点（小寒）/ 2056 终点（冬至）条目存在
     * （批次 F2 范围 = 三库共识窗口 763–2056，2026-11-30 用户定稿） */
    {
        const gint bounds[2][3] = { { 763, 1, 5 }, { 2056, 12, 21 } };
        gint b;

        for (b = 0; b < 2; b++)
        {
            GDateTime *day = g_date_time_new_local (bounds[b][0],
                                                    bounds[b][1],
                                                    bounds[b][2], 12, 0, 0);
            GPtrArray *hits = cal_festival_data_get_hits (data, day, NULL);
            gboolean found = FALSE;
            guint i;

            for (i = 0; i < hits->len && !found; i++)
            {
                CalFestivalItem *item = g_ptr_array_index (hits, i);

                if (g_strcmp0 (item->type_id, "chinese-solar-term-sx") == 0)
                    found = TRUE;
            }
            g_ptr_array_unref (hits);
            g_date_time_unref (day);
            if (!found)
                g_error ("寿星全量边界缺失：%04d-%02d-%02d",
                         bounds[b][0], bounds[b][1], bounds[b][2]);
        }
    }

    /* 副行解析：节气日源链命中 = 节气名（sname 回退 name） */
    {
        GDateTime *day = g_date_time_new_local (2026, 4, 5, 12, 0, 0);
        gchar *text = cal_festival_data_resolve_day_text (data, day,
                                                          NULL, NULL);

        g_assert_nonnull (text);
        /* 批次 F3：HKO 移除后副行由 traditional-festival conf 的清明节命中 */
        g_assert_cmpstr (text, ==, locale_is_zh ? "清明节" : text);
        g_free (text);
        g_date_time_unref (day);
    }

    /* festival-info 行格式化（design.md §3.21）：无 second 键 → HH:MM */
    {
        GDateTime *day = g_date_time_new_local (2026, 4, 5, 12, 0, 0);
        GPtrArray *hits = cal_festival_data_get_hits (data, day, NULL);
        CalFestivalItem *solar = NULL;
        guint i;
        gchar *line;

        for (i = 0; i < hits->len && solar == NULL; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);

            if (g_strcmp0 (item->type_id, "chinese-solar-term-cas") == 0)
                solar = item;
        }
        g_assert_true (solar != NULL && solar->has_time
                       && !solar->has_second);
        line = cal_festival_data_format_line ("节气", solar,
                                              "%F・%N%l [%l%T%r]%r");
        g_assert_cmpstr (line, ==,
                         locale_is_zh ? "节气・清明 [02:40]"
                                      : line);
        g_free (line);

        /* 带 second 键 → HH:MM:SS（合成条目，模拟未来带秒数据） */
        {
            CalFestivalItem fake = *solar;

            fake.name = (gchar *) "Start of Spring";
            fake.has_second = TRUE;
            fake.hour = 4;
            fake.minute = 2;
            fake.second = 8;
            line = cal_festival_data_format_line ("Solar Terms", &fake,
                                              "%F・%N%l [%l%T%r]%r");
            g_assert_cmpstr (line, ==,
                             "Solar Terms・Start of Spring [04:02:08]");
            g_free (line);

            /* 无时刻条目：%T 为空 → %l/%r 条件组全隐（条件组改版语义） */
            {
                CalFestivalItem plain = *solar;

                plain.name = (gchar *) "Pure Term";
                plain.has_time = FALSE;
                line = cal_festival_data_format_line ("Solar Terms", &plain,
                                                      "%F・%N%l [%l%T%r]%r");
                g_assert_cmpstr (line, ==, "Solar Terms・Pure Term");
                g_free (line);
            }
        }
        g_ptr_array_unref (hits);
        g_date_time_unref (day);
    }

    /* 旧历书日期注记（CAS 脚注 33 处）：字段解码 + 新格式标签 +
     * 条件组显隐 + 1844 标记错位按注记正文归芒种 + 跨行注记 */
    {
        CalFestivalItem *item;

        /* 1826 小满：现代 05-22 00:01，旧历书 05-21 */
        item = cas_item_on (data, 1826, 5, 22);
        g_assert_nonnull (item);
        g_assert_true (item->has_time && !item->has_second);
        g_assert_true (item->has_old_date);
        g_assert_cmpint (item->old_month, ==, 5);
        g_assert_cmpint (item->old_day, ==, 21);
        {
            gchar *line = cal_festival_data_format_line (
                "T", item, "%T|%O");

            g_assert_cmpstr (line, ==, "00:01|05-21");
            g_free (line);
            line = cal_festival_data_format_line (
                "T", item, "x%l（旧历书 %l%O%r）%r");
            g_assert_cmpstr (line, ==, "x（旧历书 05-21）");
            g_free (line);

            /* 带秒条目：%T 仍按既有语义带 SS（移除独立秒标签） */
            {
                CalFestivalItem fake = *item;

                fake.has_second = TRUE;
                fake.second = 8;
                line = cal_festival_data_format_line (
                    "T", &fake, "%T");
                g_assert_cmpstr (line, ==, "00:01:08");
                g_free (line);
            }
        }

        /* 1844：PDF 标记打在小满但注记正文为芒种 → 归 1844 芒种 06-06，
         * 小满无注记 */
        item = cas_item_on (data, 1844, 6, 5);
        g_assert_nonnull (item);
        g_assert_true (item->has_old_date);
        g_assert_cmpint (item->old_month, ==, 6);
        g_assert_cmpint (item->old_day, ==, 6);
        item = cas_item_on (data, 1844, 5, 21);
        g_assert_nonnull (item);
        g_assert_false (item->has_old_date);

        /* 跨行脚注标记（1824 立秋旧历 08-08） */
        item = cas_item_on (data, 1824, 8, 7);
        g_assert_nonnull (item);
        g_assert_true (item->has_old_date);
        g_assert_cmpint (item->old_month, ==, 8);
        g_assert_cmpint (item->old_day, ==, 8);

        /* 无注记条目：旧历书标签为空 → 条件组整组隐藏 */
        item = cas_item_on (data, 2026, 4, 5);
        g_assert_nonnull (item);
        g_assert_false (item->has_old_date);
        {
            gchar *line = cal_festival_data_format_line (
                "T", item, "%T|%O");

            g_assert_cmpstr (line, ==, "02:40|");
            g_free (line);
            line = cal_festival_data_format_line (
                "T", item, "x%l（%l%O%r）%r");
            g_assert_cmpstr (line, ==, "x");
            g_free (line);
        }
    }

    g_object_unref (data);
    g_free (usr_dir);
    g_print ("OK: 节气数据测试通过（双源：中国节气锚点 7/寿星锚点 2+边界 2/计数各 24/间隔/副行/旧历书注记/行格式，locale %s）\n",
             locale_is_zh ? "zh_CN" : "C");
    return 0;
}
