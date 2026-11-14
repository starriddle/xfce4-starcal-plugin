/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/plugin.c - 插件入口：注册与生命周期
 *
 * 职责边界：本文件只做注册、实例状态聚合与面板回调分发；
 * 界面细节在 panel-button/calendar-window/settings-dialog，
 * 设置模型在 settings-store，公共逻辑在 core/，
 * 可插拔功能在 features/（阶段 3 起接入）。
 */

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>
#include <libxfce4util/libxfce4util.h>
#include <xfconf/xfconf.h>

#include "config.h"

#include "panel-button.h"
#include "settings-dialog.h"
#include "settings-store.h"
#include "features/traditional/traditional.h"

typedef struct
{
    XfcePanelPlugin *plugin;
    CalPanelButton *button;
    CalSettingsStore *store;
    CalSettingsDialog *dialog;
} CalendarPlugin;

static void
calendar_apply_settings (CalendarPlugin *plugin)
{
    cal_panel_button_set_format (plugin->button,
                                 cal_settings_store_get_format (plugin->store));
    cal_panel_button_set_tooltip_enabled (plugin->button,
                                          cal_settings_store_get_tooltip_enabled (plugin->store));
    cal_panel_button_set_tooltip_format (plugin->button,
                                         cal_settings_store_get_tooltip_format (plugin->store));
}

/* store 任一属性变化 → 全量套用到按钮（setter 幂等，代价可忽略） */
static void
calendar_on_notify (GObject *object,
                    GParamSpec *pspec,
                    CalendarPlugin *plugin)
{
    (void) object;
    (void) pspec;
    calendar_apply_settings (plugin);
}

static void
calendar_on_configure (XfcePanelPlugin *panel_plugin,
                       CalendarPlugin *plugin)
{
    if (plugin->dialog == NULL)
        plugin->dialog = cal_settings_dialog_new (panel_plugin, plugin->store,
                                                  &plugin->dialog);
    cal_settings_dialog_show (plugin->dialog);
}

static void
calendar_on_save (XfcePanelPlugin *panel_plugin,
                  CalendarPlugin *plugin)
{
    /* xfconf 绑定即时落盘，无需额外保存 */
    (void) panel_plugin;
    (void) plugin;
}

static void
calendar_on_free_data (XfcePanelPlugin *panel_plugin,
                       CalendarPlugin *plugin)
{
    (void) panel_plugin;

    if (plugin->dialog != NULL)
    {
        /* free 内部经 destroy 回调回置 *owner=NULL 并释放对象 */
        cal_settings_dialog_free (plugin->dialog);
        plugin->dialog = NULL;
    }
    g_clear_object (&plugin->store);
    cal_panel_button_free (plugin->button);
    plugin->button = NULL;
    g_slice_free (CalendarPlugin, plugin);
}

static void
calendar_construct (XfcePanelPlugin *panel_plugin)
{
    CalendarPlugin *plugin;
    GError *error = NULL;

    /* 国际化（wrapper 进程内幂等） */
    xfce_textdomain (GETTEXT_PACKAGE, LOCALEDIR, "UTF-8");

    /* xfconf 全局初始化；失败则降级为默认值运行 */
    if (!xfconf_init (&error))
    {
        g_critical ("Failed to initialize xfconf: %s", error->message);
        g_error_free (error);
    }

    plugin = g_slice_new0 (CalendarPlugin);
    plugin->plugin = panel_plugin;
    plugin->store = cal_settings_store_new (panel_plugin);

    /* 阶段 9 批次 C：内置（系统级来源）类别默认启用集——键缺失时写入；
     * 用户目录来源（扩展/自建/custom）默认停用，由节日选择列表显式启用 */
    cal_traditional_ensure_priority_defaults (plugin->store);

    plugin->dialog = NULL;
    plugin->button = cal_panel_button_new (panel_plugin, plugin->store);

    gtk_container_add (GTK_CONTAINER (panel_plugin),
                       cal_panel_button_get_widget (plugin->button));
    calendar_apply_settings (plugin);

    /* store 在 free_data 中最后释放，处理器生命周期安全 */
    g_signal_connect (G_OBJECT (plugin->store), "notify",
                      G_CALLBACK (calendar_on_notify), plugin);

    g_signal_connect (G_OBJECT (panel_plugin), "free-data",
                      G_CALLBACK (calendar_on_free_data), plugin);
    g_signal_connect (G_OBJECT (panel_plugin), "save",
                      G_CALLBACK (calendar_on_save), plugin);
    g_signal_connect (G_OBJECT (panel_plugin), "configure-plugin",
                      G_CALLBACK (calendar_on_configure), plugin);

    /* 面板菜单加入"属性"入口 */
    xfce_panel_plugin_menu_show_configure (panel_plugin);

    /* 阶段 3 待接入：features/ 传统历法 provider
     * 阶段 4 待接入：features/ 世界时钟 provider
     */
}

/* 导出 xfce_panel_module_construct，供面板加载；多实例由 X-XFCE-Unique=false 控制 */
XFCE_PANEL_PLUGIN_REGISTER (calendar_construct);
