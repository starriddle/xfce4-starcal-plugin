/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * tests/test-festival-data.c - 节日数据加载器无头单测（design.md §3.15）
 *
 * 覆盖：两级加载与同 id 覆盖、隐藏机制（精确/跨类型/年份粒度/通配/
 * enable 撤销/缺 enable 忽略）、custom 特殊源（最高优先/免疫/隐藏能力）、
 * 空类型规则、enabled=false、匹配模式（日期/区间/count 偏移/农历 count/
 * 星期第 N 个/农历闰月）、.template 永不解析、坏文件容错、热重载信号、
 * 源链解析与农历兜底、真实安装数据冒烟。
 */

#include <glib.h>
#include <glib/gi18n.h>
#include <locale.h>
#include <string.h>

#include "features/traditional/festival-data.h"
#include "features/traditional/chinese-lunar.h"
#include "config.h"

static gchar *sys_dir = NULL;
static gchar *usr_dir = NULL;
static gboolean locale_is_zh = FALSE;

static void
write_file (const gchar *dir, const gchar *name, const gchar *content)
{
    gchar *path = g_build_filename (dir, name, NULL);
    GError *error = NULL;

    if (!g_file_set_contents (path, content, -1, &error))
        g_error ("写夹具失败 %s: %s", path, error->message);
    g_free (path);
}

static const gchar *
expect_name (const gchar *zh, const gchar *en)
{
    return locale_is_zh ? zh : en;
}

static gboolean
hits_contain (GPtrArray *hits, const gchar *zh, const gchar *en)
{
    guint i;
    const gchar *want = expect_name (zh, en);

    for (i = 0; i < hits->len; i++)
    {
        CalFestivalItem *item = g_ptr_array_index (hits, i);

        if (g_strcmp0 (item->name, want) == 0)
            return TRUE;
    }
    return FALSE;
}

static CalFestivalData *
build_fixture (void)
{
    /* ── 系统级 ── */
    write_file (sys_dir, "type-a.conf",
        "[general]\n"
        "id = type-a\n"
        "name = Type A\n"
        "name[zh_CN] = 类型甲\n"
        "year = 2026\n"
        "\n"
        "[item/a1]\n"
        "name = A1\n"
        "name[zh_CN] = 甲一\n"
        "type = gregorian\n"
        "month = 3\n"
        "day = 8\n");

    /* 匹配形态专用类型（不被覆盖测试波及） */
    write_file (sys_dir, "type-m.conf",
        "[general]\n"
        "id = type-m\n"
        "name = Type M\n"
        "name[zh_CN] = 类型定\n"
        "\n"
        "[item/m1]\n"
        "name = M1\n"
        "name[zh_CN] = 除一\n"
        "type = lunar\n"
        "month = 1\n"
        "day = 1\n"
        "count = -1\n"
        "\n"
        "[item/m2]\n"
        "name = M2\n"
        "name[zh_CN] = 休段\n"
        "type = gregorian\n"
        "month = 5\n"
        "day = 1\n"
        "end-month = 5\n"
        "end-day = 3\n"
        "rest = true\n"
        "\n"
        "[item/m3]\n"
        "name = M3\n"
        "name[zh_CN] = 周定\n"
        "type = gregorian\n"
        "month = 5\n"
        "weekday = 0\n"
        "count = 2\n"
        "\n"
        "[item/m4]\n"
        "name = M4\n"
        "name[zh_CN] = 偏一\n"
        "type = gregorian\n"
        "month = 2\n"
        "day = 28\n"
        "count = 1\n"
        "\n"
        "[item/m5]\n"
        "name = M5\n"
        "name[zh_CN] = 闰五\n"
        "type = lunar\n"
        "month = 6\n"
        "leap = true\n"
        "day = 15\n"
        "\n"
        "[item/m6]\n"
        "name = M6\n"
        "name[zh_CN] = 停一\n"
        "type = gregorian\n"
        "month = 6\n"
        "day = 1\n"
        "enabled = false\n");

    write_file (sys_dir, "type-b.conf",
        "[general]\n"
        "id = type-b\n"
        "name = Type B\n"
        "name[zh_CN] = 类型乙\n"
        "\n"
        "[item/b1]\n"
        "name = B1\n"
        "name[zh_CN] = 乙一\n"
        "type = gregorian\n"
        "month = 3\n"
        "day = 8\n"
        "\n"
        "[item/b2]\n"
        "name = B2\n"
        "name[zh_CN] = 乙二\n"
        "type = gregorian\n"
        "year = 2026\n"
        "month = 9\n"
        "day = 1\n"
        "\n"
        "[item/b3]\n"
        "name = B3\n"
        "name[zh_CN] = 乙三\n"
        "type = gregorian\n"
        "year = 2027\n"
        "month = 9\n"
        "day = 1\n"
        "\n"
        "[item/b4]\n"
        "name = B4 ICU\n"
        "name[zh_CN] = 乙四 ICU\n"
        "type = icu:chinese\n"
        "month = 6\n"
        "day = 1\n");

    write_file (sys_dir, "type-empty.conf",
        "[general]\n"
        "id = type-empty\n"
        "name = Empty\n"
        "name[zh_CN] = 空类型\n");

    write_file (sys_dir, "custom.conf.template",
        "# 模板（不应被解析）\n"
        "[general]\n"
        "id = should-not-parse\n");

    write_file (sys_dir, "new-festivals.conf.template",
        "# 模板（不应被解析）\n"
        "[general]\n"
        "id = should-not-parse-3\n");

    /* ── 用户级 ── */
    write_file (usr_dir, "type-a.conf",
        "[general]\n"
        "id = type-a\n"
        "name = User A\n"
        "name[zh_CN] = 用户甲\n"
        "\n"
        "[item/a1]\n"
        "name = UserA1\n"
        "name[zh_CN] = 用户甲一\n"
        "type = gregorian\n"
        "month = 4\n"
        "day = 1\n");

    write_file (usr_dir, "type-c.conf",
        "[general]\n"
        "id = type-c\n"
        "name = Type C\n"
        "name[zh_CN] = 类型丙\n"
        "\n"
        "[item/c1]\n"
        "name = C1\n"
        "name[zh_CN] = 丙一\n"
        "type = gregorian\n"
        "month = 7\n"
        "day = 15\n"
        "\n"
        "[item/c2]\n"
        "name = C2\n"
        "name[zh_CN] = 丙二\n"
        "type = gregorian\n"
        "month = 8\n"
        "day = 1\n"
        "\n"
        "[item/c3]\n"
        "name = C3\n"
        "name[zh_CN] = 丙三\n"
        "type = gregorian\n"
        "month = 9\n"
        "day = 9\n");

    write_file (usr_dir, "user-hides.conf",
        "# 无 [general]：纯隐藏规则来源\n"
        "[type-c/c1]\n"
        "enable = false\n"
        "\n"
        "[b1]\n"
        "enable = false\n"
        "\n"
        "[type-b/b1]\n"
        "enable = true\n"
        "\n"
        "[type-b/b*]\n"
        "enable = false\n"
        "year = 2026\n"
        "\n"
        "[no-enable-section]\n");

    write_file (usr_dir, "custom.conf",
        "[item/my-1]\n"
        "name = My1\n"
        "name[zh_CN] = 我的\n"
        "type = gregorian\n"
        "month = 3\n"
        "day = 8\n"
        "\n"
        "[type-c/c2]\n"
        "enable = false\n");

    /* .template 后缀不被解析（内容若被解析会注册类型） */
    write_file (usr_dir, "notes.conf.template",
        "[general]\n"
        "id = should-not-parse-2\n"
        "\n"
        "[item/x]\n"
        "name = X\n"
        "type = gregorian\n"
        "month = 1\n"
        "day = 1\n");

    /* 坏文件：容错跳过 */
    write_file (usr_dir, "broken.conf", "这不是 ini 格式 {{{\n");

    return cal_festival_data_new_for_dir (sys_dir, usr_dir);
}

static void
test_categories (CalFestivalData *data)
{
    GPtrArray *cats = cal_festival_data_get_categories (data);
    gboolean has_a = FALSE, has_b = FALSE, has_c = FALSE, has_m = FALSE;
    gboolean no_empty = TRUE;
    guint i;

    for (i = 0; i < cats->len; i++)
    {
        CalFestivalCategory *cat = g_ptr_array_index (cats, i);

        if (g_strcmp0 (cat->type_id, "type-a") == 0)
        {
            has_a = TRUE;
            /* 用户文件同 id 覆盖系统：显示名取用户定义 */
            g_assert_cmpstr (cat->display_name, ==, expect_name ("用户甲", "User A"));
        }
        else if (g_strcmp0 (cat->type_id, "type-b") == 0)
            has_b = TRUE;
        else if (g_strcmp0 (cat->type_id, "type-c") == 0)
            has_c = TRUE;
        else if (g_strcmp0 (cat->type_id, "type-m") == 0)
            has_m = TRUE;
        else if (g_strcmp0 (cat->type_id, "type-empty") == 0)
            no_empty = FALSE;           /* 空类型不入列表 */
        else if (g_strcmp0 (cat->type_id, "custom") == 0)
            no_empty = FALSE;           /* custom 不入列表 */
        else if (g_strcmp0 (cat->type_id, "should-not-parse") == 0
                 || g_strcmp0 (cat->type_id, "should-not-parse-2") == 0)
            no_empty = FALSE;           /* .template 永不解析 */
    }
    g_assert_true (has_a && has_b && has_c && has_m && no_empty);
    g_assert_cmpuint (cats->len, ==, 4);
    g_ptr_array_unref (cats);
}

static void
test_override_and_hides (CalFestivalData *data)
{
    GDateTime *day;
    GPtrArray *hits;

    /* 3/8：custom 最高优先 + b1 被 [b1] 隐藏后又被 [type-b/b1] 恢复 */
    day = g_date_time_new_local (2026, 3, 8, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 2);
    g_assert_true (hits_contain (hits, "我的", "My1"));
    g_assert_true (hits_contain (hits, "乙一", "B1"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 4/1：系统 type-a 被用户 type-a 整类型替换（a1 移至 4/1，a2–a5 消失） */
    day = g_date_time_new_local (2026, 4, 1, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_true (hits_contain (hits, "用户甲一", "UserA1"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 5/2：系统 type-a 区间条目已随覆盖消失；type-m 的每年区间条目命中 */
    day = g_date_time_new_local (2026, 5, 2, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_true (hits_contain (hits, "休段", "M2"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 7/15：c1 被 [type-c/c1] 隐藏；c2 被 custom.conf 的隐藏节隐藏 */
    day = g_date_time_new_local (2026, 7, 15, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 8/1：c2 被隐藏 → 无命中 */
    day = g_date_time_new_local (2026, 8, 1, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 9/1：通配 [type-b/b*] year=2026 只隐藏 2026 年（b2），2027 b3 保留 */
    day = g_date_time_new_local (2026, 9, 1, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);        /* b2 隐藏；b4 ICU 未注册不显示 */
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    day = g_date_time_new_local (2027, 9, 1, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_true (hits_contain (hits, "乙三", "B3"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);
}

static void
test_matching (CalFestivalData *data)
{
    GDateTime *day;
    GPtrArray *hits;

    /* 农历 count=-1（除夕）：2026-02-16 次日为正月初一 */
    day = g_date_time_new_local (2026, 2, 16, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_true (hits_contain (hits, "除一", "M1"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 除夕前一天（2/15）不命中 */
    day = g_date_time_new_local (2026, 2, 15, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 星期模式：2026-05-10 为 5 月第 2 个周日；5/3 是第 1 个不命中 */
    day = g_date_time_new_local (2026, 5, 10, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_true (hits_contain (hits, "周定", "M3"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 5/3：m3 星期条件不满足（第 1 个周日），但 m2 区间末日命中 */
    day = g_date_time_new_local (2026, 5, 3, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_true (hits_contain (hits, "休段", "M2"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* count 正偏移：2/28 + 1 天 = 3/1（2026 非闰年） */
    day = g_date_time_new_local (2026, 3, 1, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);        /* 仅 M4（My1 在 3/8） */
    g_assert_true (hits_contain (hits, "偏一", "M4"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 农历闰月条目：2025-08-08 = 乙巳年闰六月十五命中；次日不命中 */
    day = g_date_time_new_local (2025, 8, 8, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_true (hits_contain (hits, "闰五", "M5"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    day = g_date_time_new_local (2025, 8, 9, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* enabled=false（m6）不命中 */
    day = g_date_time_new_local (2026, 6, 1, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);
}

static void
test_priority_and_resolve (CalFestivalData *data)
{
    CalTradBackend *lunar = (CalTradBackend *) cal_trad_backend_chinese_lunar ();
    GDateTime *day;
    gchar *text;

    /* 源链：custom 命中优先于类别 */
    day = g_date_time_new_local (2026, 3, 8, 12, 0, 0);
    text = cal_festival_data_resolve_day_text (data, day, NULL, lunar);
    g_assert_cmpstr (text, ==, expect_name ("我的", "My1"));
    g_free (text);
    g_date_time_unref (day);

    /* 无命中 + 兜底：返回农历日名（与内置后端自算一致） */
    day = g_date_time_new_local (2026, 6, 10, 12, 0, 0);
    {
        CalTradDate ld = { 0, };
        gchar *expect = NULL;

        g_assert_true (lunar->convert (lunar, day, &ld));
        expect = lunar->format_day (lunar, &ld);
        text = cal_festival_data_resolve_day_text (data, day, NULL, lunar);
        g_assert_cmpstr (text, ==, expect);
        g_free (expect);
        g_free (text);
    }
    g_date_time_unref (day);

    /* 无命中 + 无兜底：NULL */
    day = g_date_time_new_local (2026, 6, 10, 12, 0, 0);
    text = cal_festival_data_resolve_day_text (data, day, NULL, NULL);
    g_assert_null (text);
    g_date_time_unref (day);

    /* 启用顺序过滤：custom 恒参与且恒最前（不受该列表约束），仅类别被过滤 */
    day = g_date_time_new_local (2026, 3, 8, 12, 0, 0);
    {
        const gchar *order[] = { "type-b", NULL };

        text = cal_festival_data_resolve_day_text (data, day, order, NULL);
        g_assert_cmpstr (text, ==, expect_name ("我的", "My1"));
        g_free (text);
    }
    g_date_time_unref (day);

    /* 类别过滤生效：仅启用 type-b 时，7/15（c1 已隐藏）与 9/9（c3）——
     * 9/9 只在 type-c，未启用则无命中 */
    day = g_date_time_new_local (2026, 9, 9, 12, 0, 0);
    {
        const gchar *order[] = { "type-b", NULL };

        text = cal_festival_data_resolve_day_text (data, day, order, NULL);
        g_assert_null (text);
    }
    g_date_time_unref (day);
    day = g_date_time_new_local (2026, 9, 9, 12, 0, 0);
    {
        const gchar *order[] = { "type-c", NULL };

        text = cal_festival_data_resolve_day_text (data, day, order, NULL);
        g_assert_cmpstr (text, ==, expect_name ("丙三", "C3"));
        g_free (text);
    }
    g_date_time_unref (day);

    /* custom 免疫隐藏与启用过滤：即便 order 未含任何类型，custom 仍命中 */
    day = g_date_time_new_local (2026, 3, 8, 12, 0, 0);
    {
        const gchar *order[] = { NULL };

        text = cal_festival_data_resolve_day_text (data, day, order, NULL);
        g_assert_cmpstr (text, ==, expect_name ("我的", "My1"));
        g_free (text);
    }
    g_date_time_unref (day);
}

static gint reloaded_count = 0;

static void
on_reloaded (CalFestivalData *data, gpointer user_data)
{
    (void) data; (void) user_data;
    reloaded_count++;
}

static void
test_reload_and_templates (CalFestivalData *data)
{
    gchar *tpl1 = g_build_filename (usr_dir, "custom.conf.template", NULL);
    gchar *tpl2 = g_build_filename (usr_dir, "new-festivals.conf.template", NULL);

    /* 首次运行：模板复制到用户目录 */
    g_assert_true (g_file_test (tpl1, G_FILE_TEST_IS_REGULAR));
    g_assert_true (g_file_test (tpl2, G_FILE_TEST_IS_REGULAR));
    g_free (tpl1);
    g_free (tpl2);

    /* 热重载：手动触发（GFileMonitor 路径经防抖汇入同一 reload） */
    g_signal_connect (data, CAL_FESTIVAL_DATA_SIGNAL_RELOADED,
                      G_CALLBACK (on_reloaded), NULL);
    write_file (usr_dir, "added.conf",
        "[general]\n"
        "id = type-added\n"
        "name = Added\n"
        "\n"
        "[item/new-1]\n"
        "name = New1\n"
        "type = gregorian\n"
        "month = 12\n"
        "day = 24\n");
    cal_festival_data_reload (data);
    g_assert_cmpint (reloaded_count, ==, 1);

    {
        GDateTime *day = g_date_time_new_local (2026, 12, 24, 12, 0, 0);
        GPtrArray *hits = cal_festival_data_get_hits (data, day, NULL);

        g_assert_cmpuint (hits->len, ==, 1);
        g_assert_true (hits_contain (hits, "New1", "New1"));
        g_ptr_array_unref (hits);
        g_date_time_unref (day);
    }

    /* 升级/重载不覆盖已有模板 */
    write_file (usr_dir, "custom.conf.template", "# 用户已修改\n");
    cal_festival_data_reload (data);
    g_assert_cmpint (reloaded_count, ==, 2);
    {
        gchar *content = NULL;
        gsize len = 0;

        g_assert_true (g_file_get_contents (
            g_strconcat (usr_dir, "/custom.conf.template", NULL),
            &content, &len, NULL));
        g_assert_true (g_str_has_prefix (content, "# 用户已修改"));
        g_free (content);
    }
}

/* 真实内置数据（FESTIVAL_DATADIR）：阶段 9 起内置只剩国际日 + 模板，
 * 中文节日/节气/法定假日为扩展数据（data/festivals-extra/，不安装） */
static void
test_real_builtin_data (void)
{
    CalFestivalData *data;
    GPtrArray *cats;
    GDateTime *day;
    gboolean has_international = FALSE;
    gboolean has_chinese = FALSE;
    guint i;

    if (!g_file_test (FESTIVAL_DATADIR, G_FILE_TEST_IS_DIR))
    {
        g_print ("（跳过：真实数据目录未安装）\n");
        return;
    }

    {
        gchar *clean_usr = g_dir_make_tmp ("cal-fest-real-usr-XXXXXX", NULL);

        data = cal_festival_data_new_for_dir (FESTIVAL_DATADIR, clean_usr);
        g_free (clean_usr);
    }

    cats = cal_festival_data_get_categories (data);
    for (i = 0; i < cats->len; i++)
    {
        CalFestivalCategory *cat = g_ptr_array_index (cats, i);

        if (g_strcmp0 (cat->type_id, "international-days") == 0)
            has_international = TRUE;
        else if (g_str_has_prefix (cat->type_id, "chinese-"))
            has_chinese = TRUE;                 /* 阶段 9 起不得再内置 */
    }
    g_ptr_array_unref (cats);
    g_assert_true (has_international);
    g_assert_false (has_chinese);

    /* 2026-03-22 世界水日：副行/tooltip 简称 = sname（国际日仍内置；
     * zh locale 取 [zh_CN] 文字简称，C locale 取裸键 emoji） */
    day = g_date_time_new_local (2026, 3, 22, 12, 0, 0);
    {
        gchar *text = cal_festival_data_resolve_day_text (data, day, NULL, NULL);

        g_assert_cmpstr (text, ==, expect_name ("水日", "💧"));
        g_free (text);
    }
    g_date_time_unref (day);

    g_object_unref (data);
}

/* 真实扩展数据（data/festivals-extra/，源码树经 FESTIVAL_EXTRA_DIR 注入）：
 * 等价于用户把扩展文件装进用户目录后的加载结果 */
static void
test_real_extension_data (void)
{
    const gchar *extra = g_getenv ("FESTIVAL_EXTRA_DIR");
    CalFestivalData *data;
    GPtrArray *cats;
    GDateTime *day;
    GPtrArray *hits;
    gboolean has_traditional = FALSE, has_modern = FALSE, has_statutory = FALSE;
    guint i;

    if (extra == NULL || !g_file_test (extra, G_FILE_TEST_IS_DIR))
    {
        g_print ("（跳过：扩展数据目录未提供）\n");
        return;
    }

    {
        gchar *clean_usr = g_dir_make_tmp ("cal-fest-ext-usr-XXXXXX", NULL);

        data = cal_festival_data_new_for_dir (extra, clean_usr);
        g_free (clean_usr);
    }

    cats = cal_festival_data_get_categories (data);
    for (i = 0; i < cats->len; i++)
    {
        CalFestivalCategory *cat = g_ptr_array_index (cats, i);

        if (g_strcmp0 (cat->type_id, "chinese-traditional-festival") == 0)
            has_traditional = TRUE;
        else if (g_strcmp0 (cat->type_id, "chinese-modern-observance") == 0)
            has_modern = TRUE;
        else if (g_strcmp0 (cat->type_id, "chinese-statutory-holidays") == 0)
            has_statutory = TRUE;               /* 两年文件合并为一类 */
    }
    g_ptr_array_unref (cats);
    g_assert_true (has_traditional && has_modern && has_statutory);

    /* 2026-02-17：春节正日——传统节日与法定 spring-2 双源同名命中 */
    day = g_date_time_new_local (2026, 2, 17, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_true (hits_contain (hits, "春节", "Spring Festival"));
    g_assert_true (cal_festival_data_has_custom (data) == FALSE);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 2026-02-18：春节休息段（spring-rest-2 起点）；2026-02-14 调休上班 */
    day = g_date_time_new_local (2026, 2, 18, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_true (hits_contain (hits, "休息", "Rest"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 2026-02-14：调休上班日（周六，rest=false） */
    day = g_date_time_new_local (2026, 2, 14, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_true (hits_contain (hits, "上班", "Work"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* 农历节日：传统中秋（农历八月十五）与法定 zhongqiu-1（9/25）应为同一天；
     * 用内置换算从 2026 春节（2/17，用户确认数据）正向扫描求八月十五公历日 */
    {
        CalTradBackend *lunar = (CalTradBackend *) cal_trad_backend_chinese_lunar ();
        GDateTime *probe = g_date_time_new_local (2026, 2, 17, 12, 0, 0);
        gint found_m = 0, found_d = 0;
        guint step;

        for (step = 0; step < 400; step++)
        {
            CalTradDate ld = { 0, };
            GDateTime *next = g_date_time_add_days (probe, 1);

            g_date_time_unref (probe);
            probe = next;
            if (lunar->convert (lunar, probe, &ld)
                && !ld.leap_month && ld.month == 8 && ld.day == 15)
            {
                found_m = g_date_time_get_month (probe);
                found_d = g_date_time_get_day_of_month (probe);
                break;
            }
        }
        g_assert_cmpuint (found_m, ==, 9);
        g_assert_cmpuint (found_d, ==, 25);     /* 丙午年八月十五 = 2026-09-25 */

        day = g_date_time_new_local (2026, found_m, found_d, 12, 0, 0);
        hits = cal_festival_data_get_hits (data, day, NULL);
        g_assert_true (hits_contain (hits, "中秋节", "Mid-Autumn Festival"));   /* 传统 + 法定两源 */
        g_ptr_array_unref (hits);
        g_date_time_unref (day);
        g_date_time_unref (probe);
    }

    g_object_unref (data);
}

/* ── 批次 A：sname 简称键（design.md §3.15） ──────────────────── */

static void
test_sname_resolution (void)
{
    gchar *base = g_dir_make_tmp ("cal-fest-sname-XXXXXX", NULL);
    gchar *sys_dir = g_build_filename (base, "sys", NULL);
    gchar *usr_dir = g_build_filename (base, "usr", NULL);
    CalFestivalData *data;
    GDateTime *day;
    GPtrArray *hits;
    gchar *text;

    g_mkdir_with_parents (sys_dir, 0755);
    write_file (sys_dir, "sname-type.conf",
        "[general]\n"
        "id = sname-type\n"
        "name = Sname Type\n"
        "name[zh_CN] = 简称类型\n"
        "\n"
        "[item/s1]\n"
        "name = Long Name One\n"
        "name[zh_CN] = 长名称一号\n"
        "sname = Short One\n"
        "sname[zh_CN] = 简一号\n"
        "type = gregorian\n"
        "month = 7\n"
        "day = 1\n"
        "\n"
        "[item/s2]\n"
        "name = Long Name Two\n"
        "name[zh_CN] = 长名称二号\n"
        "type = gregorian\n"
        "month = 7\n"
        "day = 2\n"
        "\n"
        "[item/s3]\n"
        "name = Long Name Three\n"
        "name[zh_CN] = 长名称三号\n"
        "sname[zh_CN] = 简三号\n"
        "type = gregorian\n"
        "month = 7\n"
        "day = 3\n");

    data = cal_festival_data_new_for_dir (sys_dir, usr_dir);

    /* s1：有裸键 sname 与本地化键，按 locale 取（C → 裸键，zh → [zh_CN]） */
    day = g_date_time_new_local (2026, 7, 1, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    {
        CalFestivalItem *item = g_ptr_array_index (hits, 0);

        g_assert_cmpstr (item->sname, ==, expect_name ("简一号", "Short One"));
        /* festival-info 模块仍用 name 全名：不受 sname 影响 */
        g_assert_cmpstr (item->name, ==, expect_name ("长名称一号", "Long Name One"));
    }
    g_ptr_array_unref (hits);
    /* 副行解析 = 简称 */
    text = cal_festival_data_resolve_day_text (data, day, NULL, NULL);
    g_assert_cmpstr (text, ==, expect_name ("简一号", "Short One"));
    g_free (text);
    g_date_time_unref (day);

    /* s2：无 sname 键 → 回退 name */
    day = g_date_time_new_local (2026, 7, 2, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_cmpstr (((CalFestivalItem *) g_ptr_array_index (hits, 0))->sname,
                     ==, expect_name ("长名称二号", "Long Name Two"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* s3：仅有 sname[zh_CN]——zh 取本地化值；C 无裸键 → 回退 name */
    day = g_date_time_new_local (2026, 7, 3, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    g_assert_cmpstr (((CalFestivalItem *) g_ptr_array_index (hits, 0))->sname,
                     ==, expect_name ("简三号", "Long Name Three"));
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    g_object_unref (data);
    g_free (sys_dir);
    g_free (usr_dir);
    g_free (base);
}

/* ── 批次 A：用户数据目录一次性迁移（design.md §3.15） ────────── */

static void
test_user_dir_migration (void)
{
    gchar *base = g_dir_make_tmp ("cal-fest-mig-XXXXXX", NULL);
    gchar *old_dir = g_build_filename (base, "old", "festivals", NULL);
    gchar *new_dir = g_build_filename (base, "new", "festivals", NULL);
    gchar *src;

    /* 旧目录不存在：不迁移 */
    g_assert_false (cal_festival_data_migrate_user_dir (old_dir, new_dir));

    /* 旧目录存在 + 新目录缺失：整体移动（含用户文件） */
    g_mkdir_with_parents (old_dir, 0755);
    write_file (old_dir, "my.conf",
        "[general]\n"
        "id = my\n"
        "name = My\n"
        "\n"
        "[item/x1]\n"
        "name = X1\n"
        "name[zh_CN] = 某条\n"
        "type = gregorian\n"
        "month = 5\n"
        "day = 1\n");
    g_assert_true (cal_festival_data_migrate_user_dir (old_dir, new_dir));
    g_assert_false (g_file_test (old_dir, G_FILE_TEST_EXISTS));
    g_assert_true (g_file_test (new_dir, G_FILE_TEST_IS_DIR));
    src = g_build_filename (new_dir, "my.conf", NULL);
    g_assert_true (g_file_test (src, G_FILE_TEST_IS_REGULAR));
    g_free (src);

    /* 新目录已存在：绝不覆盖，旧目录原样保留 */
    write_file (new_dir, "keep.conf", "# 保留\n");
    g_mkdir_with_parents (old_dir, 0755);
    write_file (old_dir, "other.conf", "# other\n");
    g_assert_false (cal_festival_data_migrate_user_dir (old_dir, new_dir));
    src = g_build_filename (old_dir, "other.conf", NULL);
    g_assert_true (g_file_test (src, G_FILE_TEST_IS_REGULAR));
    g_free (src);
    src = g_build_filename (new_dir, "keep.conf", NULL);
    g_assert_true (g_file_test (src, G_FILE_TEST_IS_REGULAR));
    g_free (src);

    g_free (old_dir);
    g_free (new_dir);
    g_free (base);
}

/* ── 阶段 5 批次 A：时刻键 hour/minute/second（design.md §3.15） ─── */

/* 预期警告吞掉处理器（非法键用例） */
static void
swallow_warning_handler (const gchar *domain, GLogLevelFlags level,
                         const gchar *message, gpointer data)
{
    (void) domain; (void) level; (void) message; (void) data;
}

static void
test_time_keys (void)
{
    gchar *base = g_dir_make_tmp ("cal-fest-time-XXXXXX", NULL);
    gchar *sys_dir = g_build_filename (base, "sys", NULL);
    gchar *usr_dir = g_build_filename (base, "usr", NULL);
    CalFestivalData *data;
    GDateTime *day;
    GPtrArray *hits;
    CalFestivalItem *item;
    guint handler;

    g_mkdir_with_parents (sys_dir, 0755);
    write_file (sys_dir, "time-type.conf",
        "[general]\n"
        "id = time-type\n"
        "name = Time Type\n"
        "name[zh_CN] = 时刻类型\n"
        "\n"
        "[item/t1]\n"
        "name = Full\n"
        "name[zh_CN] = 全键\n"
        "type = gregorian\n"
        "year = 2026\n"
        "month = 2\n"
        "day = 4\n"
        "hour = 4\n"
        "minute = 27\n"
        "second = 36\n"
        "\n"
        "[item/t2]\n"
        "name = Hour Only\n"
        "name[zh_CN] = 仅时\n"
        "type = gregorian\n"
        "year = 2026\n"
        "month = 2\n"
        "day = 5\n"
        "hour = 9\n"
        "\n"
        "[item/t3]\n"
        "name = Hour Second\n"
        "name[zh_CN] = 时秒缺分\n"
        "type = gregorian\n"
        "year = 2026\n"
        "month = 2\n"
        "day = 6\n"
        "hour = 8\n"
        "second = 5\n"
        "\n"
        "[item/t4]\n"
        "name = Minute Alone\n"
        "name[zh_CN] = 分无时\n"
        "type = gregorian\n"
        "year = 2026\n"
        "month = 2\n"
        "day = 7\n"
        "minute = 10\n"
        "\n"
        "[item/t5]\n"
        "name = Bad Hour\n"
        "name[zh_CN] = 时越界\n"
        "type = gregorian\n"
        "year = 2026\n"
        "month = 2\n"
        "day = 8\n"
        "hour = 24\n");

    handler = g_log_set_handler (NULL, G_LOG_LEVEL_WARNING,
                                 swallow_warning_handler, NULL);
    data = cal_festival_data_new_for_dir (sys_dir, usr_dir);
    g_log_remove_handler (NULL, handler);

    /* t1：全键 */
    day = g_date_time_new_local (2026, 2, 4, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    item = g_ptr_array_index (hits, 0);
    g_assert_true (item->has_time);
    g_assert_cmpint (item->hour, ==, 4);
    g_assert_cmpint (item->minute, ==, 27);
    g_assert_cmpint (item->second, ==, 36);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* t2：仅 hour → minute/second 缺省 0 */
    day = g_date_time_new_local (2026, 2, 5, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    item = g_ptr_array_index (hits, 0);
    g_assert_true (item->has_time);
    g_assert_cmpint (item->hour, ==, 9);
    g_assert_cmpint (item->minute, ==, 0);
    g_assert_cmpint (item->second, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* t3：hour+second（无 minute）→ minute 补 0，合法 */
    day = g_date_time_new_local (2026, 2, 6, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 1);
    item = g_ptr_array_index (hits, 0);
    g_assert_true (item->has_time);
    g_assert_cmpint (item->minute, ==, 0);
    g_assert_cmpint (item->second, ==, 5);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    /* t4：minute 无 hour → 条目剔除；t5：hour=24 越界 → 条目剔除 */
    day = g_date_time_new_local (2026, 2, 7, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);
    day = g_date_time_new_local (2026, 2, 8, 12, 0, 0);
    hits = cal_festival_data_get_hits (data, day, NULL);
    g_assert_cmpuint (hits->len, ==, 0);
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    g_object_unref (data);
    g_free (sys_dir);
    g_free (usr_dir);
    g_free (base);
}

int
main (void)
{
    CalFestivalData *data;
    const gchar *loc;

    setlocale (LC_ALL, "");
    loc = setlocale (LC_MESSAGES, NULL);
    locale_is_zh = (loc != NULL && g_str_has_prefix (loc, "zh"));

    sys_dir = g_dir_make_tmp ("cal-fest-sys-XXXXXX", NULL);
    usr_dir = g_dir_make_tmp ("cal-fest-usr-XXXXXX", NULL);
    g_assert_true (sys_dir != NULL && usr_dir != NULL);

    data = build_fixture ();

    g_assert_true (CAL_IS_FESTIVAL_DATA (data));
    g_assert_true (cal_festival_data_has_custom (data));

    test_categories (data);
    test_override_and_hides (data);
    test_matching (data);
    test_priority_and_resolve (data);
    test_reload_and_templates (data);

    g_object_unref (data);
    test_sname_resolution ();
    test_time_keys ();
    test_user_dir_migration ();
    test_real_builtin_data ();
    test_real_extension_data ();

    g_print ("OK: festival-data 全部用例通过（locale %s）\n",
             locale_is_zh ? "zh_CN" : (loc != NULL ? loc : "C"));

    g_free (sys_dir);
    g_free (usr_dir);
    return 0;
}
