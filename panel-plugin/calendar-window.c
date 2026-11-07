/*
 * panel-plugin/calendar-window.c - 日历弹窗窗口（阶段 3：两栏模块化面板）
 *
 * 模式完全对照时钟插件 4.20（plugins/clock/clock.c clock_plugin_popup_calendar）：
 * - GTK_WINDOW_TOPLEVEL，窗口创建一次、反复显隐复用；
 * - 定位、屏幕边缘翻转、Esc 关闭、点击窗口外关闭、面板 autohide 锁定
 *   全部由 xfce_panel_plugin_popup_window()（libxfce4panel 4.19+）负责；
 * - 内容 = 弹窗两栏模块框架（popup-modules）构建的 GtkPaned 面板，
 *   替换阶段 1 的 GtkCalendar（design.md §3.19）；
 * - 显示时选中今天并广播各模块 update；主时钟 tick 经 cal_calendar_window_tick
 *   驱动 gregorian-detail 的实时时间（弹窗可见期间）。
 */

#include "calendar-window.h"
#include "calendar-grid.h"
#include "popup-modules.h"
#include "features/traditional/festival-data.h"

struct _CalCalendarWindow
{
    XfcePanelPlugin *plugin;
    GtkWidget *button;    /* 锚定按钮（toggle 状态同步） */
    GtkWidget *window;    /* 弹窗，NULL 表示尚未创建/已销毁 */
    GtkWidget *panel;     /* 两栏模块面板（GtkPaned） */
    CalSettingsStore *store;
    GDateTime *selected;  /* 当前选中日 */
};

static void
cal_calendar_window_refresh (CalCalendarWindow *window)
{
    if (window->panel != NULL)
        cal_popup_modules_update_all (window->panel, window->store,
                                      window->selected);
}

/* 弹窗 "show"：选中今天并全量刷新 */
static void
cal_calendar_window_on_show (GtkWidget *widget,
                             CalCalendarWindow *window)
{
    GDateTime *now = g_date_time_new_now_local ();

    (void) widget;
    if (window->selected != NULL)
        g_date_time_unref (window->selected);
    window->selected = now;
    cal_calendar_window_refresh (window);
}

static void
cal_calendar_window_on_hide (GtkWidget *widget,
                             CalCalendarWindow *window)
{
    /* 弹窗隐藏（Esc/外点/二次点击均经此）时复位锚定按钮 */
    (void) widget;
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (window->button), FALSE);
}

/* 分隔条拖动 → 持久化（design.md §3.19）；框架内部等分/恢复设置的位置
 * （cal-internal-position 标记）不落盘，auto 等分保持语义 */
static void
cal_calendar_window_on_paned_position (GObject *paned, GParamSpec *pspec,
                                       CalCalendarWindow *window)
{
    (void) pspec;
    if (window->store != NULL
        && !GPOINTER_TO_INT (g_object_get_data (paned,
                                                "cal-internal-position")))
        cal_settings_store_set_paned_position (window->store,
            gtk_paned_get_position (GTK_PANED (paned)));
}

/* popup-layout 设置变化 → 整面板重建（廉价，模块少） */
static void
cal_calendar_window_on_layout_changed (GObject *store, GParamSpec *pspec,
                                       CalCalendarWindow *window)
{
    GtkWidget *lbox;
    GtkWidget *paned;
    gint pos = -1;
    gint saved;

    (void) pspec;
    if (window->window == NULL || window->panel == NULL)
        return;

    lbox = g_object_get_data (G_OBJECT (window->panel), "cal-left-box");
    if (lbox != NULL)
    {
        paned = gtk_widget_get_parent (lbox);
        pos = gtk_paned_get_position (GTK_PANED (paned));
    }
    gtk_container_remove (GTK_CONTAINER (window->window), window->panel);
    window->panel = cal_popup_modules_build_panel (
        window->store,
        cal_settings_store_get_popup_layout (CAL_SETTINGS_STORE (store)),
        NULL, NULL);
    gtk_container_add (GTK_CONTAINER (window->window), window->panel);
    gtk_widget_show_all (window->panel);    /* 重建后同样要级联显示 */
    /* 仅在"已持久化"状态下保留拖动位置；auto 等分（saved < 0）保持
     * 语义，由重建面板重新等分 */
    saved = cal_settings_store_get_paned_position (window->store);
    if (saved >= 0 && pos > 0)
        cal_settings_store_set_paned_position (window->store, pos);
    if (window->selected != NULL)
        cal_calendar_window_refresh (window);
}

static void cal_calendar_window_on_sources_changed (GObject *store,
                                                    GParamSpec *pspec,
                                                    CalCalendarWindow *window);
static void cal_calendar_window_on_data_reloaded (CalFestivalData *data,
                                                  CalCalendarWindow *window);

static void
cal_calendar_window_connect_store (CalCalendarWindow *window)
{
    g_signal_connect_object (G_OBJECT (window->store), "notify::popup-layout",
                             G_CALLBACK (cal_calendar_window_on_layout_changed),
                             window, 0);
    g_signal_connect_object (G_OBJECT (window->store),
                             "notify::traditional-calendar",
                             G_CALLBACK (cal_calendar_window_on_sources_changed),
                             window, 0);
    g_signal_connect_object (G_OBJECT (window->store),
                             "notify::day-text-priority",
                             G_CALLBACK (cal_calendar_window_on_sources_changed),
                             window, 0);
    /* 节日数据热重载 → 右栏即时刷新（网格模块已自行接线重建） */
    g_signal_connect_object (cal_festival_data_get_default (),
                             CAL_FESTIVAL_DATA_SIGNAL_RELOADED,
                             G_CALLBACK (cal_calendar_window_on_data_reloaded),
                             window, 0);
}

/* 网格选中日变化 → 广播各模块 */
static void
cal_calendar_window_on_day_selected (GtkWidget *grid, GDateTime *day,
                                     CalCalendarWindow *window)
{
    (void) grid;
    if (window->selected != NULL)
        g_date_time_unref (window->selected);
    window->selected = g_date_time_ref (day);
    cal_calendar_window_refresh (window);
}

CalCalendarWindow *
cal_calendar_window_new (XfcePanelPlugin *plugin,
                         GtkWidget *anchor_button,
                         CalSettingsStore *store)
{
    CalCalendarWindow *window;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);
    g_return_val_if_fail (GTK_IS_WIDGET (anchor_button), NULL);

    window = g_slice_new0 (CalCalendarWindow);
    window->plugin = plugin;
    window->button = anchor_button;
    window->store = (store != NULL) ? g_object_ref (store) : NULL;
    cal_calendar_window_connect_store (window);

    return window;
}

void
cal_calendar_window_toggle (CalCalendarWindow *window)
{
    g_return_if_fail (window != NULL);

    if (window->window != NULL
        && gtk_widget_get_visible (window->window))
    {
        /* 正常情况下 panel 侧 grab 会在点击外部时关闭弹窗，
         * 此分支是 grab 失效时的兜底（与时钟插件一致） */
        gtk_widget_hide (window->window);
        return;
    }

    if (window->window == NULL)
    {
        window->window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
        gtk_widget_set_name (window->window, "calendar-popup");

        /* 两栏模块面板（布局来自 store 的 popup-layout；空 = 默认布局）。
         * 分隔条初始位置（持久化值或两栏等分）由框架 build_panel 负责。
         * xfce_panel_plugin_popup_window 只 gtk_widget_show 窗口本身
         * （GTK3 不级联显示子件），内容必须自行 show_all——对照时钟插件
         * clock.c 的 gtk_widget_show (plugin->calendar) */
        window->panel = cal_popup_modules_build_panel (
            window->store,
            cal_settings_store_get_popup_layout (window->store),
            NULL, NULL);
        gtk_container_add (GTK_CONTAINER (window->window), window->panel);
        gtk_widget_show_all (window->panel);

        /* 拖动持久化（-1 = 自动等分；内部设置经标记跳过落盘） */
        {
            GtkWidget *lbox = g_object_get_data (G_OBJECT (window->panel),
                                                 "cal-left-box");

            if (lbox != NULL)
            {
                GtkWidget *paned = gtk_widget_get_parent (lbox);

                g_signal_connect (G_OBJECT (paned), "notify::position",
                                  G_CALLBACK (cal_calendar_window_on_paned_position),
                                  window);
            }
        }

        /* 网格选中日信号：面板内 month-grid → 找到 grid 挂接。
         * 框架把 content 挂在行上，这里经左栏定位 month-grid widget */
        {
            GtkBox *lbox = g_object_get_data (G_OBJECT (window->panel),
                                              "cal-left-box");
            GList *children, *iter;

            children = gtk_container_get_children (GTK_CONTAINER (lbox));
            for (iter = children; iter != NULL; iter = iter->next)
            {
                GtkWidget *content = g_object_get_data (G_OBJECT (iter->data),
                                                        "cal-module-content");

                if (content != NULL && CAL_IS_CALENDAR_GRID (content))
                {
                    g_signal_connect (G_OBJECT (content),
                                      CAL_CALENDAR_GRID_SIGNAL_DAY_SELECTED,
                                      G_CALLBACK (cal_calendar_window_on_day_selected),
                                      window);
                }
            }
            g_list_free (children);
        }

        g_signal_connect (G_OBJECT (window->window), "show",
                          G_CALLBACK (cal_calendar_window_on_show), window);
        g_signal_connect (G_OBJECT (window->window), "hide",
                          G_CALLBACK (cal_calendar_window_on_hide), window);
    }

    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (window->button), TRUE);
    xfce_panel_plugin_popup_window (window->plugin, GTK_WINDOW (window->window), NULL);
}

/* store 变化即时刷新右栏（历法切换/节日启停排序；网格自身另有重建
 * 接线，2026-11-07 用户反馈"设置变更弹窗立即生效"） */
static void
cal_calendar_window_on_sources_changed (GObject *store, GParamSpec *pspec,
                                        CalCalendarWindow *window)
{
    (void) store;
    (void) pspec;
    cal_calendar_window_refresh (window);
}

/* 节日数据热重载 → 右栏（节日信息等）即时刷新 */
static void
cal_calendar_window_on_data_reloaded (CalFestivalData *data,
                                      CalCalendarWindow *window)
{
    (void) data;
    cal_calendar_window_refresh (window);
}

void
cal_calendar_window_free (CalCalendarWindow *window)
{
    if (window == NULL)
        return;

    if (window->window != NULL)
    {
        gtk_widget_destroy (window->window);
        window->window = NULL;
        window->panel = NULL;
    }
    if (window->selected != NULL)
    {
        g_date_time_unref (window->selected);
        window->selected = NULL;
    }
    g_clear_object (&window->store);
    g_slice_free (CalCalendarWindow, window);
}
