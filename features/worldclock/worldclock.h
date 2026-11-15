/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/worldclock/worldclock.h - 世界时钟数据层（design.md §3.20，阶段 4）
 *
 * 条目 = {自定义名称, IANA 时区 id, 启用标志}；持久化为**单个字符串**
 * （批次 J：字符串数组在 xfconfd 侧触发 "Got G_TYPE_STRV. Shouldn't
 * happen anymore"——数组路径不被支持且曾拖垮会话；改为统一单字符串
 * 模式）。统一编码（阶段 10，键 /worldclock-cities，settings-store.h
 * 总表）：元素 "名称|时区|1/0"，元素间以换行符分隔（\x1f 会被 xfconfd
 * 序列化为 XML 1.0 非法的 &#x1f;，实测致整个频道文件解析失败）；
 * 启用组在前、停用组在后。
 *
 * 严格三段式解析（阶段 10 用户定夺，不做旧两段式兼容）：从右往左取
 * 结构字段——末段必须恰为 "0"/"1"（启用标志），倒数第二段 = 时区，
 * 其余全归名称（名称可含 "|"，如 "东京|1|Asia/Tokyo|1" → 名称
 * "东京|1"）；段数不足/标志非法/名称空/时区无效 → 警告并跳过该元素，
 * 绝不中断。时区校验 = g_time_zone_new_identifier（未知 id → NULL →
 * 无效，不回退）。候选表来自 /usr/share/zoneinfo/zone.tab（缺则
 * zone1970.tab，再缺则内置常用表）；tzdata 为 GTimeZone 既有运行时
 * 依赖，无新增系统包。
 */

#ifndef __CAL_WORLDCLOCK_H__
#define __CAL_WORLDCLOCK_H__

#include <glib.h>
#include <gio/gio.h>

G_BEGIN_DECLS

/* 世界时钟条目 */
typedef struct
{
    gchar *name;        /* 自定义显示名（弹窗模块用；可含 "|"） */
    gchar *tz_id;       /* IANA 时区 id（已通过校验） */
    gboolean enabled;   /* 启用标志（FALSE = 保留配置不显示） */
} CalWorldclockEntry;

/* 时区候选表条目（添加对话框的区域/城市双下拉用） */
typedef struct
{
    gchar *tz_id;       /* 完整 IANA id（如 America/Argentina/Buenos_Aires） */
    gchar *region;      /* 顶层区域（首个 '/' 之前） */
    gchar *city;        /* 区域内显示名（去区域前缀、'_'→空格；三级 id 保留子路径） */
} CalWorldclockZone;

void
cal_worldclock_entry_free (CalWorldclockEntry *entry);

/* 空条目数组（已挂 free func；调用方 g_ptr_array_unref） */
GPtrArray *
cal_worldclock_entries_new (void);

/*
 * 持久化串 → 条目数组（new 出的数组挂 free func）。严格三段式解析
 * （见文件头），非法元素警告并跳过，绝不中断；NULL/空串 = 无条目。
 */
GPtrArray *
cal_worldclock_entries_parse (const gchar *encoded);

/* 条目数组 → 持久化串（恒写标志段；g_free 释放；空数组 → ""） */
gchar *
cal_worldclock_entries_encode (GPtrArray *entries);

/* IANA 时区 id 校验（NULL/空/未知 id → FALSE） */
gboolean
cal_worldclock_tz_is_valid (const gchar *tz_id);

/*
 * UTC 偏移量显示串 "UTC±HH:MM"（按 now 时刻取生效偏移，DST 感知）；
 * now 为 NULL = 当前时刻。无效时区返回 NULL。调用方 g_free。
 */
gchar *
cal_worldclock_utc_offset_string (const gchar *tz_id, GDateTime *now);

/*
 * 载入时区候选表：/usr/share/zoneinfo/zone.tab 优先（缺失则 zone1970.tab），
 * 两者皆缺/解析为空 → 内置常用表。返回 GPtrArray(CalWorldclockZone*)，
 * 调用方 g_ptr_array_unref；tz id 无重复。
 */
GPtrArray *
cal_worldclock_load_zone_table (void);

/* 候选表的区域去重列表（排序；g_strfreev 释放） */
gchar **
cal_worldclock_zones_regions (GPtrArray *zones);

G_END_DECLS

#endif /* !__CAL_WORLDCLOCK_H__ */
