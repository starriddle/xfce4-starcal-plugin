/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/worldclock/worldclock.c - 世界时钟数据层实现（design.md §3.20）
 */

#include "worldclock.h"
#include <string.h>

/* ── 条目：编解码 ─────────────────────────────────────────────── */

static void
free_entry (gpointer data)
{
    CalWorldclockEntry *entry = data;

    g_free (entry->name);
    g_free (entry->tz_id);
    g_slice_free (CalWorldclockEntry, entry);
}

void
cal_worldclock_entry_free (CalWorldclockEntry *entry)
{
    if (entry != NULL)
        free_entry (entry);
}

GPtrArray *
cal_worldclock_entries_new (void)
{
    return g_ptr_array_new_with_free_func (free_entry);
}

/* IANA 时区 id 校验：g_time_zone_new_identifier 对未知 id 返回 NULL（不回退） */
gboolean
cal_worldclock_tz_is_valid (const gchar *tz_id)
{
    GTimeZone *tz;
    gboolean valid;

    if (tz_id == NULL || *tz_id == '\0')
        return FALSE;
    tz = g_time_zone_new_identifier (tz_id);
    valid = tz != NULL;
    if (tz != NULL)
        g_time_zone_unref (tz);
    return valid;
}

GPtrArray *
cal_worldclock_entries_parse (const gchar *encoded)
{
    GPtrArray *entries = cal_worldclock_entries_new ();
    gchar **elems;
    gsize i;

    if (encoded == NULL || *encoded == '\0')
        return entries;

    /* 分隔符 = 换行符：XML 合法（\x1f 会被 xfconfd 序列化为 XML 1.0
     * 非法的 &#x1f;，致整个频道文件解析失败——批次 J 实测）；名称为
     * GtkEntry 单行输入天然不含换行，IANA id 亦不含。
     * 严格三段式（阶段 10 用户定夺，不做旧两段式兼容）：从右往左取
     * 结构字段——末段标志 "0"/"1"、倒数第二段时区、其余归名称（名称
     * 可含 "|"）；任一条件不满足即警告跳过 */
    elems = g_strsplit (encoded, "\n", -1);
    for (i = 0; elems[i] != NULL; i++)
    {
        const gchar *elem = elems[i];
        const gchar *flag_sep, *tz_sep;
        CalWorldclockEntry *entry;
        gchar *head, *name, *tz_id;
        gboolean enabled;

        flag_sep = strrchr (elem, '|');
        if (flag_sep == NULL
            || (g_strcmp0 (flag_sep + 1, "0") != 0
                && g_strcmp0 (flag_sep + 1, "1") != 0))
        {
            g_warning ("世界时钟条目缺启用标志段或标志非法，已忽略: \"%s\"", elem);
            continue;
        }
        enabled = flag_sep[1] == '1';

        head = g_strndup (elem, flag_sep - elem);
        tz_sep = strrchr (head, '|');
        if (tz_sep == NULL)
        {
            g_warning ("世界时钟条目缺时区段，已忽略: \"%s\"", elem);
            g_free (head);
            continue;
        }
        name = g_strndup (head, tz_sep - head);
        tz_id = g_strdup (tz_sep + 1);
        g_free (head);
        if (*name == '\0' || !cal_worldclock_tz_is_valid (tz_id))
        {
            g_warning ("世界时钟条目名称为空或时区无效，已忽略: \"%s\"", elem);
            g_free (name);
            g_free (tz_id);
            continue;
        }

        entry = g_slice_new0 (CalWorldclockEntry);
        entry->name = name;
        entry->tz_id = tz_id;
        entry->enabled = enabled;
        g_ptr_array_add (entries, entry);
    }
    g_strfreev (elems);
    return entries;
}

gchar *
cal_worldclock_entries_encode (GPtrArray *entries)
{
    GString *out;
    guint i;

    g_return_val_if_fail (entries != NULL, NULL);

    out = g_string_new (NULL);
    for (i = 0; i < entries->len; i++)
    {
        CalWorldclockEntry *entry = g_ptr_array_index (entries, i);

        if (i > 0)
            g_string_append_c (out, '\n');
        g_string_append_printf (out, "%s|%s|%d", entry->name, entry->tz_id,
                                entry->enabled ? 1 : 0);
    }
    return g_string_free (out, FALSE);
}

/* ── UTC 偏移量 ───────────────────────────────────────────────── */

gchar *
cal_worldclock_utc_offset_string (const gchar *tz_id, GDateTime *now)
{
    GTimeZone *tz;
    GDateTime *local_now = NULL;
    gint interval, offset, minutes;
    gchar *out;

    if (!cal_worldclock_tz_is_valid (tz_id))
        return NULL;

    if (now == NULL)
    {
        local_now = g_date_time_new_now_local ();
        now = local_now;
    }
    tz = g_time_zone_new_identifier (tz_id);
    if (tz == NULL)
        return NULL;
    /* 取该时刻所在区间（UNIVERSAL = 传入时刻为 Unix 秒，无歧义消解） */
    interval = g_time_zone_find_interval (tz, G_TIME_TYPE_UNIVERSAL,
                                          g_date_time_to_unix (now));
    offset = g_time_zone_get_offset (tz, interval);     /* 秒 */
    minutes = offset / 60;
    if (minutes < 0)
        out = g_strdup_printf ("UTC-%02d:%02d", -minutes / 60, -minutes % 60);
    else
        out = g_strdup_printf ("UTC+%02d:%02d", minutes / 60, minutes % 60);
    g_time_zone_unref (tz);
    g_clear_pointer (&local_now, g_date_time_unref);
    return out;
}

/* ── 时区候选表 ───────────────────────────────────────────────── */

static CalWorldclockZone *
zone_new_take (gchar *tz_id)      /* 接管 id；region/city 由 id 推导 */
{
    CalWorldclockZone *zone = g_slice_new0 (CalWorldclockZone);
    const gchar *slash = strchr (tz_id, '/');

    zone->tz_id = tz_id;
    if (slash != NULL)
    {
        zone->region = g_strndup (tz_id, slash - tz_id);
        zone->city = g_strdup (slash + 1);
        g_strdelimit (zone->city, "_", ' ');
    }
    else
    {
        /* 无区域前缀的 id（候选表中不出现；占位防 NULL） */
        zone->region = g_strdup (tz_id);
        zone->city = g_strdup (tz_id);
    }
    return zone;
}

static void
free_zone (gpointer data)
{
    CalWorldclockZone *zone = data;

    g_free (zone->tz_id);
    g_free (zone->region);
    g_free (zone->city);
    g_slice_free (CalWorldclockZone, zone);
}

/* zone 表文件解析：行 = CC \t 坐标 \t TZ [\t 注释]，'#' 开头为注释 */
static void
parse_zone_table_text (GPtrArray *zones, const gchar *contents)
{
    gchar **lines = g_strsplit (contents, "\n", -1);
    gsize i;

    for (i = 0; lines[i] != NULL; i++)
    {
        gchar **fields;
        gchar *tz_id;

        if (lines[i][0] == '\0' || lines[i][0] == '#')
            continue;
        fields = g_strsplit (lines[i], "\t", -1);
        if (g_strv_length (fields) >= 3 && fields[2][0] != '\0')
        {
            tz_id = g_strdup (g_strstrip (fields[2]));
            if (strchr (tz_id, '/') != NULL)
            {
                guint j;
                gboolean dup = FALSE;

                /* tz id 无重复（zone1970.tab 多国行同 id 会出现两次） */
                for (j = 0; j < zones->len && !dup; j++)
                {
                    CalWorldclockZone *z = g_ptr_array_index (zones, j);

                    dup = g_strcmp0 (z->tz_id, tz_id) == 0;
                }
                if (!dup)
                    g_ptr_array_add (zones, zone_new_take (tz_id));
                else
                    g_free (tz_id);
            }
            else
                g_free (tz_id);
        }
        g_strfreev (fields);
    }
    g_strfreev (lines);
}

static const gchar *ZONE_DIR = "/usr/share/zoneinfo";
static const gchar *ZONE_TABLE_FILES[] = { "zone.tab", "zone1970.tab" };

/* 内置常用表（zone.tab/zone1970.tab 均缺失时的兜底，design.md §3.20） */
static const gchar *BUILTIN_ZONES[] =
{
    "Etc/UTC",
    "Asia/Shanghai", "Asia/Hong_Kong", "Asia/Taipei", "Asia/Tokyo",
    "Asia/Seoul", "Asia/Singapore", "Asia/Bangkok", "Asia/Dubai",
    "Asia/Kolkata", "Asia/Kathmandu",
    "Europe/London", "Europe/Paris", "Europe/Berlin", "Europe/Moscow",
    "America/New_York", "America/Chicago", "America/Los_Angeles",
    "America/Sao_Paulo",
    "Australia/Sydney", "Pacific/Auckland",
    NULL,
};

GPtrArray *
cal_worldclock_load_zone_table (void)
{
    GPtrArray *zones = g_ptr_array_new_with_free_func (free_zone);
    gsize i;

    for (i = 0; i < G_N_ELEMENTS (ZONE_TABLE_FILES); i++)
    {
        gchar *path = g_build_filename (ZONE_DIR, ZONE_TABLE_FILES[i], NULL);
        gchar *contents = NULL;

        if (g_file_get_contents (path, &contents, NULL, NULL))
        {
            parse_zone_table_text (zones, contents);
            g_free (contents);
        }
        g_free (path);
        if (zones->len > 0)
            return zones;
    }

    /* 两个表文件皆缺/为空 → 内置常用表 */
    for (i = 0; BUILTIN_ZONES[i] != NULL; i++)
        g_ptr_array_add (zones, zone_new_take (g_strdup (BUILTIN_ZONES[i])));
    return zones;
}

/* g_ptr_array_sort 的实参是"元素指针"的指针（数组存 gchar*） */
static gint
strcmp_by_ref (gconstpointer a, gconstpointer b)
{
    return g_strcmp0 (*(gchar * const *) a, *(gchar * const *) b);
}

gchar **
cal_worldclock_zones_regions (GPtrArray *zones)
{
    GPtrArray *regions;
    guint i;
    gchar **out;

    g_return_val_if_fail (zones != NULL, NULL);

    regions = g_ptr_array_new ();
    for (i = 0; i < zones->len; i++)
    {
        CalWorldclockZone *zone = g_ptr_array_index (zones, i);
        gboolean have = FALSE;
        guint j;

        for (j = 0; j < regions->len && !have; j++)
            have = g_strcmp0 (g_ptr_array_index (regions, j),
                              zone->region) == 0;
        if (!have)
            g_ptr_array_add (regions, zone->region);
    }

    /* 借用 zone->region 指针排序后拷出 */
    g_ptr_array_sort (regions, strcmp_by_ref);
    out = g_new0 (gchar *, regions->len + 1);
    for (i = 0; i < regions->len; i++)
        out[i] = g_strdup (g_ptr_array_index (regions, i));
    g_ptr_array_unref (regions);
    return out;
}
