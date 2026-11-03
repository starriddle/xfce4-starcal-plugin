/*
 * panel-plugin/plugin.c - 插件入口：注册与生命周期
 *
 * 职责边界：本文件只做注册、实例状态聚合与面板回调分发；
 * 界面细节在 panel-button/calendar-window，公共逻辑在 core/，
 * 可插拔功能在 features/（阶段 3 起接入）。
 */

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>

#include "panel-button.h"

typedef struct
{
    XfcePanelPlugin *plugin;
    CalPanelButton *button;
} CalendarPlugin;

static void
calendar_plugin_free (CalendarPlugin *plugin)
{
    if (plugin == NULL)
        return;

    cal_panel_button_free (plugin->button);
    plugin->button = NULL;
    g_slice_free (CalendarPlugin, plugin);
}

static void
calendar_on_free_data (XfcePanelPlugin *panel_plugin,
                       CalendarPlugin *plugin)
{
    (void) panel_plugin;
    calendar_plugin_free (plugin);
}

static void
calendar_on_save (XfcePanelPlugin *panel_plugin,
                  CalendarPlugin *plugin)
{
    /* 阶段 2：设置落盘入口（当前全部为默认值，暂无可保存项） */
    (void) panel_plugin;
    (void) plugin;
}

static void
calendar_construct (XfcePanelPlugin *panel_plugin)
{
    CalendarPlugin *plugin;

    plugin = g_slice_new0 (CalendarPlugin);
    plugin->plugin = panel_plugin;
    plugin->button = cal_panel_button_new (panel_plugin);

    gtk_container_add (GTK_CONTAINER (panel_plugin),
                       cal_panel_button_get_widget (plugin->button));

    g_signal_connect (G_OBJECT (panel_plugin), "free-data",
                      G_CALLBACK (calendar_on_free_data), plugin);
    g_signal_connect (G_OBJECT (panel_plugin), "save",
                      G_CALLBACK (calendar_on_save), plugin);

    /* 阶段 2 待接入：settings-store(xfconf) 读写 + settings-dialog
     * 阶段 3 待接入：features/ 传统历法 provider
     */
}

/* 导出 xfce_panel_module_construct，供面板加载；多实例由 X-XFCE-Unique=false 控制 */
XFCE_PANEL_PLUGIN_REGISTER (calendar_construct);
