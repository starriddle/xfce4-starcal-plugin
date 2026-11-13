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

/* 官方锚点（香港天文台 24SolarTerms_2021/2026.xml，逐分钟） */
static const SolarAnchor ANCHORS[] = {
    { 2021,  1,  5, "小寒", 11, 23 },
    { 2026,  2,  4, "立春",  4,  2 },
    { 2026,  4,  5, "清明",  2, 40 },
    { 2026, 12, 22, "冬至",  4, 50 },
};

static gboolean locale_is_zh = FALSE;

int
main (void)
{
    const gchar *loc;
    CalFestivalData *data;
    gchar *usr_dir;
    gint a;

    setlocale (LC_ALL, "");
    loc = setlocale (LC_MESSAGES, NULL);
    locale_is_zh = (loc != NULL && g_str_has_prefix (loc, "zh"));

    if (!g_file_test (FESTIVAL_DATADIR, G_FILE_TEST_IS_DIR))
    {
        g_print ("（跳过：真实数据目录未安装）\n");
        return 0;
    }

    usr_dir = g_dir_make_tmp ("cal-solar-usr-XXXXXX", NULL);
    data = cal_festival_data_new_for_dir (FESTIVAL_DATADIR, usr_dir);

    /* 类别注册 */
    {
        GPtrArray *cats = cal_festival_data_get_categories (data);
        gboolean has_solar = FALSE;
        guint i;

        for (i = 0; i < cats->len; i++)
        {
            CalFestivalCategory *cat = g_ptr_array_index (cats, i);

            if (g_strcmp0 (cat->type_id, "chinese-solar-term-hko") == 0)
                has_solar = TRUE;
        }
        g_ptr_array_unref (cats);
        if (!has_solar)
            g_error ("类别 chinese-solar-term-hko 未注册（数据文件未安装或解析失败）");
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

            if (g_strcmp0 (item->type_id, "chinese-solar-term-hko") != 0)
                continue;
            found = TRUE;
            g_assert_true (item->has_time);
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

    /* 2026 年内计数（24）与间隔合理性（14–16 天） */
    {
        gint64 prev_unix = 0;
        gint count = 0;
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

                if (g_strcmp0 (item->type_id, "chinese-solar-term-hko") != 0)
                    continue;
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
            g_ptr_array_unref (hits);
            g_date_time_unref (cur);
            g_date_time_unref (day);
        }
        g_assert_cmpint (count, ==, 24);
    }

    /* 副行解析：节气日源链命中 = 节气名（sname 回退 name） */
    {
        GDateTime *day = g_date_time_new_local (2026, 4, 5, 12, 0, 0);
        gchar *text = cal_festival_data_resolve_day_text (data, day,
                                                          NULL, NULL);

        g_assert_nonnull (text);
        g_assert_cmpstr (text, ==, locale_is_zh ? "清明" : text);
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

            if (g_strcmp0 (item->type_id, "chinese-solar-term-hko") == 0)
                solar = item;
        }
        g_assert_true (solar != NULL && solar->has_time
                       && !solar->has_second);
        line = cal_festival_data_format_line ("节气", solar);
        g_assert_cmpstr (line, ==,
                         locale_is_zh ? "节气 · 清明 (02:40)"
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
            line = cal_festival_data_format_line ("Solar Terms", &fake);
            g_assert_cmpstr (line, ==,
                             "Solar Terms · Start of Spring (04:02:08)");
            g_free (line);
        }
        g_ptr_array_unref (hits);
        g_date_time_unref (day);
    }

    g_object_unref (data);
    g_free (usr_dir);
    g_print ("OK: 节气数据测试通过（锚点 4/计数 24/间隔/副行/行格式，locale %s）\n",
             locale_is_zh ? "zh_CN" : "C");
    return 0;
}
