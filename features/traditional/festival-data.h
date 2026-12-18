/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/traditional/festival-data.h - 节日数据动态加载器（design.md §3.15）
 *
 * KeyFile 格式外部数据文件的两级加载（系统 $datadir/.../festivals + 用户
 * XDG_DATA_HOME/.../festivals）：[general] 类型定义、[item/<id>] 条目、
 * 隐藏节（精确/跨类型/年份粒度/尾部通配）；custom.conf 特殊源（固定最高
 * 优先、免疫隐藏、不进类型列表）；首次运行生成 .template 模板；
 * GFileMonitor 热重载；格式错误文件警告+跳过，绝不影响运行。
 */

#ifndef __CAL_FESTIVAL_DATA_H__
#define __CAL_FESTIVAL_DATA_H__

#include <gio/gio.h>
#include <glib-object.h>
#include "trad-backend.h"

G_BEGIN_DECLS

/* 条目引用的历法（icu:* 由批次 C 注册后生效，未注册历法条目静默跳过） */
typedef enum
{
    CAL_FESTIVAL_CAL_GREGORIAN,
    CAL_FESTIVAL_CAL_LUNAR,
    CAL_FESTIVAL_CAL_ICU
} CalFestivalCalendar;

typedef struct
{
    gchar *item_id;        /* 节内 id（单文件唯一；跨文件身份 = <type_id>/<item_id>） */
    gchar *type_id;        /* 所属类型 id（custom 条目为 "custom"） */
    gchar *name;           /* 按 locale 解析的显示名（数据文件 v1 不走 gettext） */
    gchar *sname;          /* 简称（2026-11-08 新增 sname 键，locale 同 name）；
                            * 仅月历副行与网格 tooltip 节日行使用，festival-info
                            * 模块仍用 name；无 sname 键 = 加载期回退 name（恒非空） */
    CalFestivalCalendar calendar;
    gchar *icu_calendar;   /* calendar == ICU 时的历法名（如 "chinese"） */
    gint   year;           /* 生效年份：0 = 每年；>0 = 仅该公历年（条目 year 或 [general].year 继承） */
    gint   month, day;     /* 日期模式基准（lunar 为农历月日） */
    gboolean has_range;    /* end-month/end-day 闭区间（一条表达连休等多天） */
    gint   end_month, end_day;
    gboolean has_weekday;  /* 星期模式（weekday 键存在；day 键存在时日期模式优先） */
    gint   weekday;        /* 0=周日 .. 6=周六（与 week-start 同一刻度） */
    gint   count;          /* 日期模式=天偏移（默认 0，正=向后 N 天，负=向前）；
                            * 星期模式=第 N 个（默认 0=每次，负=倒数第 N 个） */
    gboolean leap;         /* 农历闰月条目 */
    gint   rest;           /* -1 未指定 / 0 调休上班（班） / 1 休息（休） */
    gboolean has_time;     /* 带时刻条目（2026-11-09：hour 键存在；日期匹配
                            * 仍按整天，时刻仅用于 festival-info 显示） */
    gboolean has_second;   /* second 键存在（显示 HH:MM:SS；否则 HH:MM） */
    gint   hour, minute, second;  /* has_time 时的时/分/秒（minute/second
                            * 键缺省补 0；仅 hour 键亦合法） */
    gboolean has_old_date; /* 旧历书日期注记（CAS 节气脚注；无注记 FALSE） */
    gint   old_month, old_day;    /* has_old_date 时的旧历书月/日 */
    gboolean is_custom;    /* custom.conf 条目 */
    gchar *desc;           /* 可选条目描述（locale 键 desc/desc[zh_CN]） */
} CalFestivalItem;

typedef struct
{
    gchar *type_id;
    gchar *display_name;   /* 按 locale 解析 */
    gchar *desc;           /* 可选描述（年度范围；类别列显示"名称（描述）"） */
} CalFestivalCategory;

/* 类别快照元素释放 */
void
cal_festival_category_free (CalFestivalCategory *cat);

#define CAL_TYPE_FESTIVAL_DATA (cal_festival_data_get_type ())
G_DECLARE_FINAL_TYPE (CalFestivalData, cal_festival_data, CAL, FESTIVAL_DATA, GObject)

/*
 * 常规构造：系统级 = 安装前缀 festivals 目录，用户级 =
 * $XDG_CONFIG_HOME/xfce4-starcal-plugin/festivals（2026-11-20 改名；
 * 零旧目录兼容，改名前目录不自动迁移）。首次运行创建用户目录与
 * .template 模板，启动 GFileMonitor 热重载。
 */
CalFestivalData *
cal_festival_data_new (void);

/* 测试/定制钩子：显式指定两级目录；NULL 表示缺省路径 */
CalFestivalData *
cal_festival_data_new_for_dir (const gchar *system_dir,
                               const gchar *user_dir);

/* 进程级单例（特性/模块共用；数据文件与实例无关，设置才分实例） */
CalFestivalData *
cal_festival_data_get_default (void);

/* 类型类别快照（设置节日选择列表用；顺序 = 注册默认排序。
 * 返回 GPtrArray(CalFestivalCategory*)，调用方释放数组与元素）。
 * custom 不入列表（固定最高优先、豁免空类型规则）。 */
GPtrArray *
cal_festival_data_get_categories (CalFestivalData *data);

/*
 * 单日命中（festival-info 模块全量列出用）：custom 命中恒在最前，
 * 其后按 enabled_order 依次；enabled_order 为 NULL/空 = 全部类别按
 * 注册默认序。返回 GPtrArray(CalFestivalItem*)，数组由调用方
 * g_ptr_array_unref，条目归 data 所有。
 */
GPtrArray *
cal_festival_data_get_hits (CalFestivalData    *data,
                            GDateTime          *day,
                            const gchar *const *enabled_order);

/*
 * 源链解析（网格副行文本，首个命中者优先）：custom → 启用类别按序 →
 * 农历日名兜底（fallback_backend 为 NULL 表示未启用传统历法，无兜底）。
 * 命中文本 = 条目简称 sname（无 sname 键回退 name，§3.15）。
 * 返回值由调用方 g_free；无任何命中返回 NULL。
 */
gchar *
cal_festival_data_resolve_day_text (CalFestivalData      *data,
                                    GDateTime            *day,
                                    const gchar *const   *enabled_order,
                                    const CalTradBackend *fallback_backend);

/* custom 源是否存在生效条目（无生效条目时不参与解析） */
gboolean
cal_festival_data_has_custom (CalFestivalData *data);

/*
 * 节日信息单行格式化（2026-11-21 节日格式实装 + 条件组改版，design.md
 * §3.21）：标签 %F 类别显示名 / %N 节日名称（locale 解析，无对应语言
 * 键回退默认值）/ %S 节日简称（缺省回退 %N）/ %T 节日时间（无时刻 =
 * 空；有时刻固定 HH:MM[:SS]，本体无括号无前导空格）/ %O 旧历书日期
 * MM-DD（如 05-21；仅 has_old_date 非空）；%l+%r 成对条件组（裸标记四
 * 标记链，段1/段3 原样
 * 展示不解析、段2 展开；展开非空 → 段1+展开+段3 全显，空 → 全组
 * 不显示；顺序配对、未配对/畸形原样保留、不支持嵌套）；未知标签原样
 * 保留，%% = 字面百分号。默认格式 = "%F・%N%l [%l%T%r]%r%l（旧历书
 * %l%O%r）%r"（原固定形态 + 旧历书日期条件附注）。返回值调用方 g_free。
 */
gchar *
cal_festival_data_format_line (const gchar         *category,
                               const CalFestivalItem *item,
                               const gchar         *fmt);

/* 可换算历法注册（运行时能力发现）：gregorian/lunar 内置；icu:* 等由
 * 探测方（批次 C icu-backend）注册。convert 为该历法的 公历日→CalTradDate
 * 换算函数（NULL 仅对 gregorian/lunar 允许——它们由加载器内置处理）。
 * 未注册历法的条目静默跳过（design.md §3.17 降级）。id 与 convert 由
 * 调用方管理生命周期（插件期常驻）。 */
typedef gboolean (*CalFestivalCalConvert) (GDateTime *day, CalTradDate *out);

void
cal_festival_data_add_calendar (CalFestivalData       *data,
                                const gchar           *calendar_id,
                                CalFestivalCalConvert  convert);

/* 强制重载（GFileMonitor 变更后自动触发；亦可手动调用） */
void
cal_festival_data_reload (CalFestivalData *data);

/* "reloaded" 信号：数据集重建完成，视图应刷新 */
#define CAL_FESTIVAL_DATA_SIGNAL_RELOADED "reloaded"

G_END_DECLS

#endif /* !__CAL_FESTIVAL_DATA_H__ */
