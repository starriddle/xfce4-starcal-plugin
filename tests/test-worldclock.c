/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * tests/test-worldclock.c - 世界时钟数据层单测（阶段 4 批次 A，design.md §3.20）
 *
 * 覆盖：条目编解码往返（含名称带 "|"、启停标志）、严格三段式解析
 * （两段式/非法元素跳过——阶段 10 用户定夺不做旧格式兼容）、时区校验、
 * UTC 偏移量格式化、zone.tab 候选表解析与缺失回退。无头运行。
 */

#include "features/worldclock/worldclock.h"

/* 预期警告的吞掉处理器（entries-invalid-skipped 用） */
static void
swallow_warning (const gchar *domain, GLogLevelFlags level,
                 const gchar *message, gpointer data)
{
    (void) domain; (void) level; (void) message; (void) data;
}

/* ── 条目编解码（批次 J 单字符串 + 阶段 10 统一三段式） ────────── */

static void
test_entries_roundtrip (void)
{
    GPtrArray *entries;
    gchar *encoded;

    entries = cal_worldclock_entries_parse (
        "东京|Asia/Tokyo|1\n纽约|America/New_York|1\n尼泊尔|Asia/Kathmandu|1");
    g_assert_cmpuint (entries->len, ==, 3);
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (entries, 0))->name, ==, "东京");
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (entries, 0))->tz_id, ==, "Asia/Tokyo");
    g_assert_true (((CalWorldclockEntry *) g_ptr_array_index (entries, 0))->enabled);
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (entries, 2))->tz_id, ==, "Asia/Kathmandu");

    encoded = cal_worldclock_entries_encode (entries);
    g_assert_cmpstr (encoded, ==,
        "东京|Asia/Tokyo|1\n纽约|America/New_York|1\n尼泊尔|Asia/Kathmandu|1");
    g_free (encoded);
    g_ptr_array_unref (entries);

    /* 空串/NULL = 无条目 */
    entries = cal_worldclock_entries_parse ("");
    g_assert_cmpuint (entries->len, ==, 0);
    g_ptr_array_unref (entries);
    entries = cal_worldclock_entries_parse (NULL);
    g_assert_cmpuint (entries->len, ==, 0);
    g_ptr_array_unref (entries);
}

/* 启停标志：0/1 逐条保留，往返不变（阶段 10 勾选化载体） */
static void
test_entries_flags (void)
{
    GPtrArray *entries;
    gchar *encoded;

    entries = cal_worldclock_entries_parse (
        "上海|Asia/Shanghai|1\n东京|Asia/Tokyo|1\n纽约|America/New_York|0");
    g_assert_cmpuint (entries->len, ==, 3);
    g_assert_true (((CalWorldclockEntry *) g_ptr_array_index (entries, 0))->enabled);
    g_assert_true (((CalWorldclockEntry *) g_ptr_array_index (entries, 1))->enabled);
    g_assert_false (((CalWorldclockEntry *) g_ptr_array_index (entries, 2))->enabled);

    encoded = cal_worldclock_entries_encode (entries);
    g_assert_cmpstr (encoded, ==,
        "上海|Asia/Shanghai|1\n东京|Asia/Tokyo|1\n纽约|America/New_York|0");
    g_free (encoded);
    g_ptr_array_unref (entries);
}

/* 名称含 "|"：从右取两段结构字段（标志段、时区段），名称原样保留 */
static void
test_entries_name_with_pipe (void)
{
    GPtrArray *entries = cal_worldclock_entries_new ();
    CalWorldclockEntry *e = g_slice_new0 (CalWorldclockEntry);
    gchar *encoded;
    GPtrArray *back;

    e->name = g_strdup ("a|b|城");
    e->tz_id = g_strdup ("Asia/Tokyo");
    e->enabled = TRUE;
    g_ptr_array_add (entries, e);
    encoded = cal_worldclock_entries_encode (entries);
    g_assert_cmpstr (encoded, ==, "a|b|城|Asia/Tokyo|1");

    back = cal_worldclock_entries_parse (encoded);
    g_assert_cmpuint (back->len, ==, 1);
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (back, 0))->name, ==, "a|b|城");
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (back, 0))->tz_id, ==, "Asia/Tokyo");
    g_assert_true (((CalWorldclockEntry *) g_ptr_array_index (back, 0))->enabled);

    /* 名称本身形似标志段也不歧义：东京|1|Asia/Tokyo|1 → 名称 "东京|1" */
    g_ptr_array_unref (back);
    back = cal_worldclock_entries_parse ("东京|1|Asia/Tokyo|1");
    g_assert_cmpuint (back->len, ==, 1);
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (back, 0))->name, ==, "东京|1");
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (back, 0))->tz_id, ==, "Asia/Tokyo");
    g_assert_true (((CalWorldclockEntry *) g_ptr_array_index (back, 0))->enabled);
    g_ptr_array_unref (back);
    g_free (encoded);
    g_ptr_array_unref (entries);
}

/* 非法元素警告并跳过（阶段 10 严格三段式：旧两段式一并不兼容）：
 * 缺分隔、缺标志段、标志非法、空名、空时区、未知时区（警告预期内，
 * 由 handler 吞掉） */
static void
test_entries_invalid_skipped (void)
{
    GPtrArray *entries;
    guint handler;

    handler = g_log_set_handler (NULL, G_LOG_LEVEL_WARNING,
                                 swallow_warning, NULL);
    entries = cal_worldclock_entries_parse (
        "没有分隔符\n|Asia/Tokyo|1\n名||1\n名|Mars/Olympus|1\n"
        "东京|Asia/Tokyo\n东京|Asia/Tokyo|2\n东京|Asia/Tokyo|1");
    g_log_remove_handler (NULL, handler);

    g_assert_cmpuint (entries->len, ==, 1);
    g_assert_cmpstr (((CalWorldclockEntry *) g_ptr_array_index (entries, 0))->tz_id, ==, "Asia/Tokyo");
    g_ptr_array_unref (entries);
}

/* ── 时区校验 ─────────────────────────────────────────────────── */

static void
test_tz_valid (void)
{
    g_assert_true (cal_worldclock_tz_is_valid ("Asia/Shanghai"));
    g_assert_true (cal_worldclock_tz_is_valid ("UTC"));
    g_assert_true (cal_worldclock_tz_is_valid ("Etc/UTC"));
    g_assert_true (cal_worldclock_tz_is_valid ("America/Argentina/Buenos_Aires"));
    g_assert_false (cal_worldclock_tz_is_valid ("Mars/Olympus"));
    g_assert_false (cal_worldclock_tz_is_valid (""));
    g_assert_false (cal_worldclock_tz_is_valid (NULL));
}

/* ── UTC 偏移量 ───────────────────────────────────────────────── */

static void
test_utc_offset (void)
{
    gchar *s;

    /* 加德满都 +05:45 无 DST，任意时刻恒定 */
    s = cal_worldclock_utc_offset_string ("Asia/Kathmandu", NULL);
    g_assert_cmpstr (s, ==, "UTC+05:45");
    g_free (s);

    /* 上海 +08:00 无 DST */
    s = cal_worldclock_utc_offset_string ("Asia/Shanghai", NULL);
    g_assert_cmpstr (s, ==, "UTC+08:00");
    g_free (s);

    /* 负偏移（纽约有 DST，只验格式与符号） */
    s = cal_worldclock_utc_offset_string ("America/New_York", NULL);
    g_assert_true (g_str_has_prefix (s, "UTC-"));
    g_assert_cmpuint (strlen (s), ==, strlen ("UTC-05:00"));
    g_free (s);

    /* 无效时区 → NULL */
    s = cal_worldclock_utc_offset_string ("Mars/Olympus", NULL);
    g_assert_true (s == NULL);
}

/* ── 候选表 ───────────────────────────────────────────────────── */

static void
test_zone_table (void)
{
    GPtrArray *zones = cal_worldclock_load_zone_table ();
    gboolean has_shanghai = FALSE, has_buenos = FALSE;
    gchar **regions;
    gboolean has_asia = FALSE, has_america = FALSE;
    gsize i;

    /* zone.tab 正常存在 → 全量；缺失 → 内置兜底：两条路径都应含上海 */
    g_assert_cmpuint (zones->len, >, 0);
    for (i = 0; i < zones->len; i++)
    {
        CalWorldclockZone *z = g_ptr_array_index (zones, i);

        if (g_strcmp0 (z->tz_id, "Asia/Shanghai") == 0)
        {
            has_shanghai = TRUE;
            g_assert_cmpstr (z->region, ==, "Asia");
            g_assert_cmpstr (z->city, ==, "Shanghai");
        }
        if (g_strcmp0 (z->tz_id, "America/Argentina/Buenos_Aires") == 0)
        {
            has_buenos = TRUE;      /* 三级 id：区域 America、城市带子路径 */
            g_assert_cmpstr (z->region, ==, "America");
            g_assert_cmpstr (z->city, ==, "Argentina/Buenos Aires");
        }
    }
    g_assert_true (has_shanghai);
    g_assert_true (has_buenos || g_file_test ("/usr/share/zoneinfo/zone.tab",
                                              G_FILE_TEST_IS_REGULAR));

    /* 区域去重列表 */
    regions = cal_worldclock_zones_regions (zones);
    for (i = 0; regions[i] != NULL; i++)
    {
        if (g_strcmp0 (regions[i], "Asia") == 0)
            has_asia = TRUE;
        if (g_strcmp0 (regions[i], "America") == 0)
            has_america = TRUE;
        /* 已排序：相邻不重复 */
        if (i > 0)
            g_assert_cmpstr (regions[i - 1], !=, regions[i]);
    }
    g_assert_true (has_asia);
    g_assert_true (has_america);
    g_strfreev (regions);
    g_ptr_array_unref (zones);
}

int
main (int argc, char *argv[])
{
    g_test_init (&argc, &argv, NULL);
    /* g_test 默认把 WARNING 也设为致命；非法条目用例预期告警，
     * 降回默认致命掩码（ERROR/CRITICAL 仍致命），告警由用例内 handler 控制 */
    g_log_set_always_fatal (G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL);
    g_test_add_func ("/worldclock/entries-roundtrip", test_entries_roundtrip);
    g_test_add_func ("/worldclock/entries-flags", test_entries_flags);
    g_test_add_func ("/worldclock/entries-name-with-pipe", test_entries_name_with_pipe);
    g_test_add_func ("/worldclock/entries-invalid-skipped", test_entries_invalid_skipped);
    g_test_add_func ("/worldclock/tz-valid", test_tz_valid);
    g_test_add_func ("/worldclock/utc-offset", test_utc_offset);
    g_test_add_func ("/worldclock/zone-table", test_zone_table);
    return g_test_run ();
}
