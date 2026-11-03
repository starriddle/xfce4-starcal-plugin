/*
 * xfce4-calendar-plugin - 日历面板插件
 *
 * 插件入口：注册与生命周期。阶段 0 骨架仅放一个占位标签，
 * 验证"编译 → 安装 → 面板加载"全链路；阶段 1 接入时钟显示。
 */

#include <gtk/gtk.h>
#include <libxfce4panel/xfce-panel-plugin.h>

static void calendar_construct(XfcePanelPlugin *panel_plugin);

/* 导出 xfce_panel_plugin_query / xfce_panel_plugin_register，供面板加载 */
XFCE_PANEL_PLUGIN_REGISTER_FUNCTION(calendar_construct);

static void
calendar_construct(XfcePanelPlugin *panel_plugin)
{
    GtkWidget *label;

    /* 阶段 0 占位：可加载即达标；阶段 1 替换为 PanelButton（时间显示 + tooltip） */
    label = gtk_label_new("Calendar");
    gtk_widget_show(label);
    gtk_container_add(GTK_CONTAINER(panel_plugin), label);

    /* TODO(阶段 1)：SettingsStore(xfconf) / PanelButton / CalendarWindow
     * TODO(阶段 2)：设置对话框 / gettext
     */
    (void) panel_plugin;
}
