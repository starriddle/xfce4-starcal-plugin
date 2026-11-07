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
 * - Channel：xfce4-calendar-plugin；属性路径前缀 = 实例 property base
 *   （/plugins/plugin-N），多实例互不影响。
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

/* ── 阶段 3 追加（design.md §3.12） ─────────────────────────────── */

/* 传统历法：开关与选择合一；"none"=关闭（第一项"无"）；
 * 其他取值 "lunar-zh" / "icu:chinese" / "icu:buddhist" */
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

/* 副行优先级：逗号分隔类别 id 有序列表；空 = 全部启用按注册默认序 */
const gchar *
cal_settings_store_get_day_text_priority (CalSettingsStore *store);

void
cal_settings_store_set_day_text_priority (CalSettingsStore *store,
                                          const gchar      *value);

/* 弹窗两栏布局编码（design.md §3.19）；空 = 内置默认布局 */
const gchar *
cal_settings_store_get_popup_layout (CalSettingsStore *store);

void
cal_settings_store_set_popup_layout (CalSettingsStore *store,
                                     const gchar      *value);

/* 弹窗分隔条位置（-1 = 自动） */
gint
cal_settings_store_get_paned_position (CalSettingsStore *store);

/* 弹窗圆角内径（px，0 = 直角；作用于弹窗内容卡/单元格高亮/年月选择器） */
void
cal_settings_store_set_popup_radius (CalSettingsStore *store, gint value);
gint
cal_settings_store_get_popup_radius (CalSettingsStore *store);

/* 月历年月标签 strftime 格式（空 = locale 默认 %B %Y） */
void
cal_settings_store_set_month_label_format (CalSettingsStore *store,
                                           const gchar      *value);
const gchar *
cal_settings_store_get_month_label_format (CalSettingsStore *store);

void
cal_settings_store_set_paned_position (CalSettingsStore *store, gint value);

G_END_DECLS

#endif /* !__CAL_SETTINGS_STORE_H__ */
