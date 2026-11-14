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
 */
CalSettingsStore *
cal_settings_store_new (XfcePanelPlugin *plugin);

const gchar *
cal_settings_store_get_format (CalSettingsStore *store);

gboolean
cal_settings_store_get_tooltip_enabled (CalSettingsStore *store);

const gchar *
cal_settings_store_get_tooltip_format (CalSettingsStore *store);

/* ── 阶段 3 追加（design.md §3.12；阶段 6 U-1 拆分） ───────────── */

/* 传统历法启用开关（阶段 6 U-1：与历法选择分离；缺省 FALSE）。
 * 存量迁移见 cal_settings_store_new：旧值 "none" → FALSE + chinese-lunar */
gboolean
cal_settings_store_get_traditional_enabled (CalSettingsStore *store);

void
cal_settings_store_set_traditional_enabled (CalSettingsStore *store,
                                            gboolean          value);

/* 传统历法选择：仅历法 id（无 "none"），缺省 "chinese-lunar"；
 * 取值批次 G 起仅 "chinese-lunar"（内置农历；旧配置残留的 icu:* 值由
 * 换算回退内置，无缺失备注机制）。 */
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

/* 节日选择列表：逗号分隔类别 id 有序列表（阶段 9 批次 C 语义升级：
 * 未列出 = 停用——新发现的用户目录来源类别默认停用即由此表达；
 * 空串 = 显式全部停用；键缺失 = 从未配置，由 ensure 写入初始启用集） */
const gchar *
cal_settings_store_get_day_text_priority (CalSettingsStore *store);

void
cal_settings_store_set_day_text_priority (CalSettingsStore *store,
                                          const gchar      *value);

/* 阶段 9 批次 C：键缺失（用户从未配置）时写入初始启用集（调用方计算：
 * 内置类别默认启用、用户目录来源默认停用）；键已存在（含空串=显式
 * 全部停用）则不动。返回是否发生了写入 */
gboolean
cal_settings_store_ensure_day_text_priority (CalSettingsStore *store,
                                             const gchar      *initial);

/* 弹窗两栏布局编码（design.md §3.19）；空 = 内置默认布局 */
const gchar *
cal_settings_store_get_popup_layout (CalSettingsStore *store);

void
cal_settings_store_set_popup_layout (CalSettingsStore *store,
                                     const gchar      *value);

/* 弹窗分隔条位置（-1 = 自动） */
gint
cal_settings_store_get_paned_position (CalSettingsStore *store);


/* 月历年月标签 strftime 格式（空 = locale 默认 %B %Y） */
void
cal_settings_store_set_month_label_format (CalSettingsStore *store,
                                           const gchar      *value);
const gchar *
cal_settings_store_get_month_label_format (CalSettingsStore *store);

void
cal_settings_store_set_paned_position (CalSettingsStore *store, gint value);

/* ── 阶段 4 追加（design.md §3.20） ─────────────────────────────── */

/* 世界时间城市列表持久化串（批次 J 起为单字符串，空 = 未添加）：
 * 元素编码 "名称|IANA时区"（features/worldclock/worldclock.c 的编解码，
 * 按末 "|" 切分），元素间 \x1f 分隔。返回内部串（transfer none） */
const gchar *
cal_settings_store_get_worldclock_entries (CalSettingsStore *store);

void
cal_settings_store_set_worldclock_entries (CalSettingsStore *store,
                                           const gchar      *encoded);

/* 世界时间每行城市数：1|2（默认 1；2 = 同行并排两城） */
gint
cal_settings_store_get_worldclock_per_row (CalSettingsStore *store);

void
cal_settings_store_set_worldclock_per_row (CalSettingsStore *store, gint value);

/* ── 阶段 6 追加（design.md §3.22；字体两配置 = 启用 + 选择，U-1 验收
 * 反馈同传统历法模式） ─────────────────────────────────────────── */

/* 自定义字体启用开关（缺省 FALSE = 使用默认字体） */
gboolean
cal_settings_store_get_font_enabled (CalSettingsStore *store);

void
cal_settings_store_set_font_enabled (CalSettingsStore *store, gboolean value);

/* 自定义字体（Pango 字体描述串，如 "Sans 12"）；仅 font-enabled=TRUE
 * 时应用；只对面板按钮文字与提示文字有效 */
const gchar *
cal_settings_store_get_font (CalSettingsStore *store);

void
cal_settings_store_set_font (CalSettingsStore *store, const gchar *font);

G_END_DECLS

#endif /* !__CAL_SETTINGS_STORE_H__ */
