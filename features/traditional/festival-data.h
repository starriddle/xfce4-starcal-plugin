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
    gboolean is_custom;    /* custom.conf 条目 */
} CalFestivalItem;

typedef struct
{
    gchar *type_id;
    gchar *display_name;   /* 按 locale 解析 */
} CalFestivalCategory;

/* 类别快照元素释放 */
void
cal_festival_category_free (CalFestivalCategory *cat);

#define CAL_TYPE_FESTIVAL_DATA (cal_festival_data_get_type ())
G_DECLARE_FINAL_TYPE (CalFestivalData, cal_festival_data, CAL, FESTIVAL_DATA, GObject)

/*
 * 用户数据目录一次性迁移（2026-11-08 用户指定，design.md §3.15）：
 * 旧目录存在且新目录不存在 → 整体移动（含模板与用户文件）。
 * 返回 TRUE = 已迁移；new_dir 父目录自动创建；跨设备等失败警告并返回
 * FALSE（不影响运行，用户目录随后照常创建）。
 */
gboolean
cal_festival_data_migrate_user_dir (const gchar *old_dir,
                                    const gchar *new_dir);

/*
 * 常规构造：系统级 = 安装前缀 festivals 目录，用户级 =
 * $XDG_CONFIG_HOME/xfce4-calendar-plugin/festivals（2026-11-08 迁移；
 * 旧 XDG_DATA_HOME 位置经 cal_festival_data_migrate_user_dir 一次性移动）。
 * 首次运行创建用户目录与 .template 模板，启动 GFileMonitor 热重载。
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

/* 类型类别快照（设置"副行优先级"列表用；顺序 = 注册默认排序。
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
 * festival-info 模块单行格式化（design.md §3.15/§3.21，2026-11-09 用户
 * 定稿）：普通条目 = "类别·名称"；带时刻条目 = "类别·名称 (HH:MM[:SS])"
 * ——名称在前与普通条目同位对齐，时刻半角圆括号附注行尾；有 second 键
 * 显示 HH:MM:SS，否则 HH:MM。返回值调用方 g_free。
 */
gchar *
cal_festival_data_format_line (const gchar         *category,
                               const CalFestivalItem *item);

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

/*
 * 节气日期查询（阶段 6 U-4 干支月用，design.md §3.22）：返回 year 年
 * 指定节气（slug：lichun/jingzhe/qingming/lixia/mangzhong/xiaoshu/
 * liqiu/hanlu/lidong/daxue/xiaohan/dongzhi）的日期（当日 12:00 本地时）。
 * 数据来自 chinese-solar-term-hko 类别条目（HKO 权威表）；未安装/范围外
 * 返回 NULL。调用方 g_date_time_unref。
 */
GDateTime *
cal_festival_data_get_solar_term_day (CalFestivalData *data,
                                      gint             year,
                                      const gchar     *slug);

/* "reloaded" 信号：数据集重建完成，视图应刷新 */
#define CAL_FESTIVAL_DATA_SIGNAL_RELOADED "reloaded"

G_END_DECLS

#endif /* !__CAL_FESTIVAL_DATA_H__ */
