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

G_END_DECLS

#endif /* !__CAL_SETTINGS_STORE_H__ */
