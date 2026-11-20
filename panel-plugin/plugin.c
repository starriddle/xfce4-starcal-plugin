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
#include "core/i18n.h"
#include "features/traditional/festival-data.h"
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
    /* 有效格式 = mode=custom 且值非空 ? 自定义值 : 内置默认（store 组装，
     * tick 秒检测随之使用有效格式） */
    cal_panel_button_set_format (plugin->button,
                                 cal_settings_store_get_effective_format (plugin->store));
    cal_panel_button_set_tooltip_enabled (plugin->button,
                                          cal_settings_store_get_tooltip_enabled (plugin->store));
    cal_panel_button_set_tooltip_format (plugin->button,
                                         cal_settings_store_get_effective_tooltip_format (plugin->store));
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

/* 对话框重建（idle）：销毁回置 owner 槽位后重建并呈现 */
static gboolean
calendar_recreate_dialog_idle (gpointer data);

/* 语言变更（阶段 10；验收 A-4/5/6 修复批次 F1 重构）：本处理器必须
 * **先应用 locale 再驱动全部重建**——store notify 的消费方按连接序
 * 派发，若重建挂在自己的 notify 连接上会先于本处理器执行，构造期
 * 文案（Today/本地）落后一拍。链 = 应用 locale → 节日数据按新 locale
 * 重解析（"reloaded" 信号带动网格/弹窗右栏刷新）→ 面板标签重渲染 +
 * 弹窗整面板重建 → 设置对话框 idle 销毁重建（owner 槽位机制；notify
 * 派生自对话框控件信号，销毁须推迟到信号链之外）。 */
static void
calendar_on_language_changed (GObject *object,
                              GParamSpec *pspec,
                              CalendarPlugin *plugin)
{
    (void) object;
    (void) pspec;

    cal_i18n_apply_language (cal_settings_store_get_language (plugin->store));
    cal_festival_data_reload (cal_festival_data_get_default ());
    cal_panel_button_on_language_changed (plugin->button);

    if (plugin->dialog != NULL)
        g_idle_add (calendar_recreate_dialog_idle, plugin);
}

/* 对话框重建（idle）：销毁回置 owner 槽位后重建并呈现 */
static gboolean
calendar_recreate_dialog_idle (gpointer data)
{
    CalendarPlugin *plugin = data;

    if (plugin->dialog != NULL)
    {
        cal_settings_dialog_free (plugin->dialog);
        plugin->dialog = NULL;
        plugin->dialog = cal_settings_dialog_new (plugin->plugin, plugin->store,
                                                  &plugin->dialog);
        if (plugin->dialog != NULL)
            cal_settings_dialog_show (plugin->dialog);
    }
    return FALSE;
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

/* ── 右键菜单语言：恒随面板语言（2026-11-21）──────────────────── */

/* wrapper 进程的翻译域 = 面板项目名（上游 meson project('xfce4-panel')，
 * wrapper main 启动时 xfce_textdomain 设为默认域，后被本插件 construct
 * 覆盖） */
#define CAL_PANEL_TEXTDOMAIN "xfce4-panel"

/* 右键菜单条目（名字/属性/关于/移除等）在 wrapper 进程内于首次弹出时
 * 构建并缓存，文案 = 构建瞬间的默认翻译域 + locale。而那一刻两者都已
 * 被本插件改写：默认域被 construct 的 xfce_textdomain 改设为本插件包
 * （我们的 _() 串依赖此态），locale 被实例语言切换——面板条目串不在
 * 本插件 mo 内 → 恒回退英文 msgid（实测中文模式下菜单条目同样是英文，
 * 既有缺陷）。菜单是"面板眼中的插件身份"，语义上应恒随面板语言
 * （面板重启 = wrapper 重启 = 菜单重建，快照即当时面板语言，自洽）。
 * 修复 = 与面板类处理器同条件的按下事件上，先恢复面板域 + 系统 locale
 * 快照（菜单以面板语言构建），类闭包跑完再恢复实例语言的域与 locale。
 * button-press-event 为 G_SIGNAL_RUN_LAST：普通连接先于类闭包，
 * connect_after 后于类闭包。注意：未来若经 xfce_panel_plugin_menu_
 * insert_item 加本插件自定义条目，须在该窗口内构建或 dgettext 指定
 * 本插件域，否则同样回退英文。 */
static gboolean
calendar_menu_press_matches (GdkEventButton *event)
{
    guint modifiers = event->state & gtk_accelerator_get_default_mod_mask ();

    /* 与 xfce_panel_plugin_button_press_event 的建菜单条件一致 */
    return event->button == 3
        || (event->button == 1 && modifiers == GDK_CONTROL_MASK);
}

static gboolean
calendar_on_menu_press_begin (GtkWidget *widget,
                              GdkEventButton *event,
                              CalendarPlugin *plugin)
{
    (void) widget;
    (void) plugin;

    if (!calendar_menu_press_matches (event))
        return FALSE;
    textdomain (CAL_PANEL_TEXTDOMAIN);
    cal_i18n_apply_language (NULL);     /* 恢复系统快照 = 面板语言 */
    return FALSE;
}

static gboolean
calendar_on_menu_press_end (GtkWidget *widget,
                            GdkEventButton *event,
                            CalendarPlugin *plugin)
{
    (void) widget;

    if (!calendar_menu_press_matches (event))
        return FALSE;
    textdomain (GETTEXT_PACKAGE);
    cal_i18n_apply_language (cal_settings_store_get_language (plugin->store));
    return FALSE;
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

    /* 语言（阶段 10）：构造期应用，先于任何 UI 构建——重载（面板重启/
     * 重登录）后维持所选语言；新实例无键 = 默认（系统语言） */
    cal_i18n_init ();
    cal_i18n_apply_language (cal_settings_store_get_language (plugin->store));

    plugin->dialog = NULL;
    plugin->button = cal_panel_button_new (panel_plugin, plugin->store);

    gtk_container_add (GTK_CONTAINER (panel_plugin),
                       cal_panel_button_get_widget (plugin->button));
    calendar_apply_settings (plugin);

    /* store 在 free_data 中最后释放，处理器生命周期安全 */
    g_signal_connect (G_OBJECT (plugin->store), "notify",
                      G_CALLBACK (calendar_on_notify), plugin);
    g_signal_connect (G_OBJECT (plugin->store), "notify::language",
                      G_CALLBACK (calendar_on_language_changed), plugin);

    g_signal_connect (G_OBJECT (panel_plugin), "free-data",
                      G_CALLBACK (calendar_on_free_data), plugin);
    g_signal_connect (G_OBJECT (panel_plugin), "save",
                      G_CALLBACK (calendar_on_save), plugin);
    g_signal_connect (G_OBJECT (panel_plugin), "configure-plugin",
                      G_CALLBACK (calendar_on_configure), plugin);

    /* 右键菜单恒随面板语言（见 calendar_on_menu_press_begin 注释） */
    g_signal_connect (G_OBJECT (panel_plugin), "button-press-event",
                      G_CALLBACK (calendar_on_menu_press_begin), plugin);
    g_signal_connect_after (G_OBJECT (panel_plugin), "button-press-event",
                            G_CALLBACK (calendar_on_menu_press_end), plugin);

    /* 面板菜单加入"属性"入口 */
    xfce_panel_plugin_menu_show_configure (panel_plugin);

    /* 阶段 3 待接入：features/ 传统历法 provider
     * 阶段 4 待接入：features/ 世界时钟 provider
     */
}

/* 导出 xfce_panel_module_construct，供面板加载；多实例由 X-XFCE-Unique=false 控制 */
XFCE_PANEL_PLUGIN_REGISTER (calendar_construct);
