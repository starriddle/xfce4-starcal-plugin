/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/settings-store.h - 每实例设置模型（xfconf 双向绑定）
 */

#ifndef __CAL_SETTINGS_STORE_H__
#define __CAL_SETTINGS_STORE_H__

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>

G_BEGIN_DECLS

#define CAL_TYPE_SETTINGS_STORE (cal_settings_store_get_type ())
G_DECLARE_FINAL_TYPE (CalSettingsStore, cal_settings_store, CAL, SETTINGS_STORE, GObject)

/*
 * 设置模型：GObject 属性 ↔ xfconf 双向绑定（xfconf_g_property_bind）。
 * - Channel（2026-11-08 迁移，design.md §3.7）：面板标准频道 xfce4-panel；
 *   属性路径前缀 = 实例 property base（/plugins/plugin-N），多实例互不影响。
 *   动机：面板移除插件时对该 property base 递归 reset（含数组）并删 rc 文件
 *   → 实例配置自动清除、重新添加即默认设置。
 * - 属性变更即时写入 xfconf 并发出 notify；外部修改（xfconf-query 等）反向同步。
 * - xfconf 中无现值时保持 GObject 默认值，首次修改才落盘。
 *
 * ── 属性键总表（阶段 10 键名精修；不做旧配置兼容）──────────────────
 * /label-format        string  ""     标签格式自定义值（仅 mode=custom 时生效）
 * /label-format-mode   string  default 标签格式来源 "default"|"custom"
 * /tooltip-enabled     bool    TRUE   是否显示悬浮提示
 * /tooltip-format      string  ""     提示格式自定义值（仅 mode=custom 时生效）
 * /tooltip-format-mode string  default 提示格式来源 "default"|"custom"
 * /traditional-calendar string chinese-lunar 传统历法 id（仅内置农历）
 * /traditional-enabled bool    FALSE  传统历法启用开关
 * /week-start          int     0      周起始 0=周日、1=周一（设置 UI 下拉仅
 *                                     此两项 @2026-11-21；2-6 为历史值，
 *                                     网格渲染仍支持、下拉无选中态）
 * /week-number         bool    FALSE  月历是否显示周次列
 * /festival-categories string  ""     节日类别选择（统一编码：`类别id|1/0`
 *                                     元素 \n 分隔；启用组在前、停用组在后；
 *                                     未列出 = 停用；空串 = 全部停用）
 * /popup-modules       string  ""     弹窗模块布局（统一编码：`栏别L/R|模块id|1/0`
 *                                     元素 \n 分隔；段序 = 左启用→右启用→左停用→
 *                                     右停用；空 = 内置默认布局）
 * /month-label-format  string  ""     月历标签格式自定义值（仅 mode=custom）
 * /month-label-format-mode string default 月历标签格式来源（默认 "%Y %B"）
 * /date-format         string  ""     日期详情公历行格式自定义值（默认 "%x %A"；
 *                                     时间类标签不适用，未校验）
 * /date-format-mode    string  default 日期格式来源
 * /calendar-format     string  ""     日期详情农历类传统历法格式自定义值
 *                                     （默认 "%C・%Y(%y)年 %M月(%m) %d(%D)"；
 *                                     仅中国农历/寿星农历适用，标签 %C 历法名/
 *                                     %Y 干支年/%y 生肖/%M 月名（不含"月"）/
 *                                     %m 月大小/%d 日名/%D 日干支；
 *                                     校验见 calendar_format_error）
 * /calendar-format-mode string default 历法格式来源
 * /festival-format     string  ""     日期详情节日格式自定义值（默认
 *                                     "%F・%N%l [%l%T%r]%r%l（旧历书 %l%O%r）%r"；
 *                                     标签 %F 类别名/%N 名称/%S 简称回退 %N/
 *                                     %T 时间（本体无括号）/%O 旧历书 MM-DD/
 *                                     %l+%r 成对条件组（裸标记四标记链，段1/
 *                                     段3 原样、段2 展开），校验报错见
 *                                     festival_format_error）
 * /festival-format-mode string default 节日格式来源
 * /weather-source      string  weather-com-cn 天气源 id（weather-com-cn
 *                                     中国天气网，默认；open-meteo/wttr-in
 *                                     为预留选项暂未实现）
 * /weather-city        string  ""     天气城市文本（候选显示串或自由输入）
 * /weather-city-id     string  ""     已选/解析出的 9/12 位位置 ID（空 =
 *                                     拉取时按城市文本检索解析）
 * /worldclock-cities   string  ""     世界时钟城市（统一编码：`名称|时区|1/0`
 *                                     元素 \n 分隔；启用组在前、停用组在后）
 * /worldclock-per-row  int     1      世界时钟每行城市数 1|2
 * /worldclock-time-format string ""    世界时钟时间格式自定义值（默认
 *                                     "%R"；tick 随含秒动态）
 * /worldclock-time-format-mode string default 世界时钟时间格式来源
 * /panel-font          string  ""     面板字体（Pango 描述串）
 * /panel-font-enabled  bool    FALSE  面板字体启用开关
 * /popup-font          string  ""     弹窗字体（Pango 描述串）
 * /popup-font-enabled  bool    FALSE  弹窗字体启用开关
 * /language            string  ""     展示语言（"" = 默认；否则语言码）
 * /settings-dialog-height int  -1     设置界面窗口记忆高度（-1 = 自适应）
 *
 * 统一列表编码的编解码位于各消费模块（worldclock.c / popup-modules.c /
 * settings 对话框各块）；store 只承载字符串。
 */
CalSettingsStore *
cal_settings_store_new (XfcePanelPlugin *plugin);

/* ── 面板标签：格式（默认/自定义 双态） ────────────────────────── */

/* 标签格式自定义值（仅 mode="custom" 时生效；transfer none） */
const gchar *
cal_settings_store_get_label_format (CalSettingsStore *store);

void
cal_settings_store_set_label_format (CalSettingsStore *store,
                                     const gchar      *value);

/* 标签格式来源："default" | "custom" */
const gchar *
cal_settings_store_get_label_format_mode (CalSettingsStore *store);

void
cal_settings_store_set_label_format_mode (CalSettingsStore *store,
                                          const gchar      *value);

/* 有效标签格式：mode=custom 且值非空 → 自定义值；否则内置默认
 * （默认值见 get_default_format；渲染端空/非法格式仍会兜底回默认） */
const gchar *
cal_settings_store_get_effective_format (CalSettingsStore *store);

/* 内置默认标签格式 "%Y-%m %H:%M"（常量，transfer none） */
const gchar *
cal_settings_store_get_default_format (void);

/* ── 面板标签：悬浮提示（开关 + 默认/自定义 双态格式） ─────────── */

gboolean
cal_settings_store_get_tooltip_enabled (CalSettingsStore *store);

const gchar *
cal_settings_store_get_tooltip_format (CalSettingsStore *store);

void
cal_settings_store_set_tooltip_format (CalSettingsStore *store,
                                       const gchar      *value);

const gchar *
cal_settings_store_get_tooltip_format_mode (CalSettingsStore *store);

void
cal_settings_store_set_tooltip_format_mode (CalSettingsStore *store,
                                            const gchar      *value);

const gchar *
cal_settings_store_get_effective_tooltip_format (CalSettingsStore *store);

/* 内置默认提示格式 "%c"（常量，transfer none） */
const gchar *
cal_settings_store_get_default_tooltip_format (void);

/* ── 月历面板（design.md §3.12；阶段 6 U-1 拆分） ──────────────── */

/* 传统历法启用开关（缺省 FALSE） */
gboolean
cal_settings_store_get_traditional_enabled (CalSettingsStore *store);

void
cal_settings_store_set_traditional_enabled (CalSettingsStore *store,
                                            gboolean          value);

/* 传统历法选择：历法 id（无 "none"），缺省 "chinese-lunar"；
 * 未知 id 由换算层拒绝（不回退，批次 W5 语义） */
const gchar *
cal_settings_store_get_traditional_calendar (CalSettingsStore *store);

void
cal_settings_store_set_traditional_calendar (CalSettingsStore *store,
                                             const gchar      *value);

/* 周起始：0=周日..6=周六（默认 0，国际通用） */
gint
cal_settings_store_get_week_start (CalSettingsStore *store);

void
cal_settings_store_set_week_start (CalSettingsStore *store, gint value);

/* 月历周次列开关（缺省 FALSE；F4） */
gboolean
cal_settings_store_get_week_number (CalSettingsStore *store);

void
cal_settings_store_set_week_number (CalSettingsStore *store, gboolean value);

/* 月历年月标签格式（默认/自定义 双态；默认 "%Y %B"，F3） */
const gchar *
cal_settings_store_get_month_label_format (CalSettingsStore *store);

void
cal_settings_store_set_month_label_format (CalSettingsStore *store,
                                           const gchar      *value);

const gchar *
cal_settings_store_get_month_label_format_mode (CalSettingsStore *store);

void
cal_settings_store_set_month_label_format_mode (CalSettingsStore *store,
                                                const gchar      *value);

const gchar *
cal_settings_store_get_effective_month_label_format (CalSettingsStore *store);

/* 扫描月历标签格式串中的非年月标签（年月 = %Y/%y/%C/%G/%g/%m/%b/%h/%B；
 * %n/%t/%% 为无信息排版标签放行）：返回首个非法标签文本（如 "%H"，
 * 静态缓冲单线程），无则 NULL——设置提示与渲染回退判定共用 */
const gchar *
cal_settings_store_find_month_label_invalid_tag (const gchar *format);

const gchar *
cal_settings_store_get_default_month_label_format (void);

/* ── 日期详情板块（公历/节日格式 2026-11-21；历法格式 2026-12-21）── */

const gchar *
cal_settings_store_get_effective_date_format (CalSettingsStore *store);

/* 扫描格式串中的时间类标签（%H/%M/%S/%p/%R/%T/%X/%c/%s 等），返回首个
 * 命中标签（如 "%H"），无则 NULL——渲染回退与设置提示共用 */
const gchar *
cal_settings_store_find_time_tag (const gchar *format);

const gchar *
cal_settings_store_get_default_date_format (void);

/* 历法格式有效值（默认 "%C・%Y(%y)年 %M月(%m) %d(%D)"，仅农历类
 * 历法中国农历/寿星农历渲染时消费；非农历类历法不适用） */

const gchar *
cal_settings_store_get_effective_calendar_format (CalSettingsStore *store);

const gchar *
cal_settings_store_get_default_calendar_format (void);

/* 历法格式校验：返回首个错误的已翻译提示文案（"%s 无法识别"）或 NULL
 * （无错）——设置界面红框 tooltip 与渲染回退判定共用 */
gchar *
cal_settings_store_calendar_format_error (const gchar *fmt);

/* 节日格式有效值（默认 "%F・%N%l [%l%T%r]%r%l（旧历书 %l%O%r）%r" =
 * 原固定形态 + 旧历书日期条件附注；标签 %F/%N/%S/%T/%O + %l/%r 条件组） */

const gchar *
cal_settings_store_get_effective_festival_format (CalSettingsStore *store);

const gchar *
cal_settings_store_get_default_festival_format (void);

/* 节日格式校验：返回首个错误的已翻译提示文案（"%l 配对失败"/"%r 配对
 * 失败"/"%s 无法识别"）或 NULL（无错）——设置界面红框 tooltip 与渲染
 * 回退判定共用 */
gchar *
cal_settings_store_festival_format_error (const gchar *fmt);

/* ── 天气板块（2026-12-22：weather.com.cn 实装） ───────────────── */

const gchar *
cal_settings_store_get_weather_source (CalSettingsStore *store);

const gchar *
cal_settings_store_get_weather_city (CalSettingsStore *store);

const gchar *
cal_settings_store_get_weather_city_id (CalSettingsStore *store);

/* ── 节日选择（统一编码，design.md §3.15） ─────────────────────── */

/* 节日类别选择串：元素 "类别id|1/0"，\n 分隔；启用组在前、停用组在后；
 * 未列出 = 停用；空串 = 全部停用。custom 类别恒启用恒最前，不入串。
 * 返回内部串（transfer none） */
const gchar *
cal_settings_store_get_festival_categories (CalSettingsStore *store);

void
cal_settings_store_set_festival_categories (CalSettingsStore *store,
                                            const gchar      *value);

/* 启用类别 id 向量（统一编码解析 + 过滤标志==1；g_strfreev 释放）。
 * 供 get_hits/resolve 的启用序消费方（traditional.c/popup-modules.c） */
gchar **
cal_settings_store_get_festival_enabled_order (CalSettingsStore *store);

/* ── 弹窗布局（统一编码，design.md §3.19） ─────────────────────── */

/* 弹窗模块布局串：元素 "栏别L/R|模块id|1/0"，\n 分隔；段序 =
 * 左栏启用→右栏启用→左栏停用→右栏停用；空 = 内置默认布局 */
const gchar *
cal_settings_store_get_popup_modules (CalSettingsStore *store);

void
cal_settings_store_set_popup_modules (CalSettingsStore *store,
                                      const gchar      *value);

/* ── 世界时钟（design.md §3.20） ───────────────────────────────── */

/* 世界时钟城市串：元素 "名称|IANA时区|1/0"，\n 分隔（名称可含 '|'，
 * 解析从右取两段结构字段）；启用组在前、停用组在后。
 * 返回内部串（transfer none） */
const gchar *
cal_settings_store_get_worldclock_cities (CalSettingsStore *store);

void
cal_settings_store_set_worldclock_cities (CalSettingsStore *store,
                                          const gchar      *encoded);

/* 世界时钟每行城市数：1|2（默认 1；2 = 同行并排两城） */
gint
cal_settings_store_get_worldclock_per_row (CalSettingsStore *store);

void
cal_settings_store_set_worldclock_per_row (CalSettingsStore *store, gint value);

/* 世界时钟时间格式（默认/自定义 双态；默认 "%R"，F5/F10） */
const gchar *
cal_settings_store_get_worldclock_time_format (CalSettingsStore *store);

void
cal_settings_store_set_worldclock_time_format (CalSettingsStore *store,
                                               const gchar      *value);

const gchar *
cal_settings_store_get_worldclock_time_format_mode (CalSettingsStore *store);

void
cal_settings_store_set_worldclock_time_format_mode (CalSettingsStore *store,
                                                    const gchar      *value);

const gchar *
cal_settings_store_get_effective_worldclock_time_format (CalSettingsStore *store);

const gchar *
cal_settings_store_get_default_worldclock_time_format (void);

/* ── 字体（面板/弹窗两套，均为 启用开关 + Pango 描述串） ───────── */

gboolean
cal_settings_store_get_panel_font_enabled (CalSettingsStore *store);

void
cal_settings_store_set_panel_font_enabled (CalSettingsStore *store, gboolean value);

/* 面板字体（Pango 字体描述串，如 "Sans 12"）；仅 panel-font-enabled=TRUE
 * 时应用；只对面板按钮文字与提示文字有效 */
const gchar *
cal_settings_store_get_panel_font (CalSettingsStore *store);

void
cal_settings_store_set_panel_font (CalSettingsStore *store, const gchar *font);

gboolean
cal_settings_store_get_popup_font_enabled (CalSettingsStore *store);

void
cal_settings_store_set_popup_font_enabled (CalSettingsStore *store, gboolean value);

/* 弹窗字体（Pango 字体描述串）；仅 popup-font-enabled=TRUE 时应用；
 * 弹窗内普通文本 = 该字号，年月标签/今日按钮 +2，网格副行 −2 */
const gchar *
cal_settings_store_get_popup_font (CalSettingsStore *store);

void
cal_settings_store_set_popup_font (CalSettingsStore *store, const gchar *font);

/* ── 展示语言 ─────────────────────────────────────────────────── */

/* 展示语言："" = 默认（系统语言，不受支持自动回退英文）；否则语言码
 * （core/i18n 语言表，与 po/LINGUAS 一致）。生命周期见 core/i18n.h */
const gchar *
cal_settings_store_get_language (CalSettingsStore *store);

void
cal_settings_store_set_language (CalSettingsStore *store, const gchar *lang);

/* 设置界面窗口记忆高度（-1 = 未调节；宽度恒随内容自适应） */
gint
cal_settings_store_get_settings_dialog_height (CalSettingsStore *store);

void
cal_settings_store_set_settings_dialog_height (CalSettingsStore *store,
                                               gint              height);

G_END_DECLS

#endif /* !__CAL_SETTINGS_STORE_H__ */
