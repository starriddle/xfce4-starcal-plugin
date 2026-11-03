/*
 * panel-plugin/calendar-window.c - 日历弹窗实现
 *
 * 模式完全对照时钟插件 4.20（plugins/clock/clock.c clock_plugin_popup_calendar）：
 * - GTK_WINDOW_TOPLEVEL + GtkCalendar，窗口创建一次、反复显隐复用；
 * - 定位、屏幕边缘翻转、Esc 关闭、点击窗口外关闭、面板 autohide 锁定
 *   全部由 xfce_panel_plugin_popup_window()（libxfce4panel 4.19+）负责；
 * - 窗口 "hide" 时把锚定 toggle 按钮复位，"show" 时选中今天。
 */

#include "calendar-window.h"

struct _CalCalendarWindow
{
    XfcePanelPlugin *plugin;
    GtkWidget *button;    /* 锚定按钮（toggle 状态同步） */
    GtkWidget *window;    /* 弹窗，NULL 表示尚未创建/已销毁 */
    GtkWidget *calendar;  /* GtkCalendar */
};

static void
cal_calendar_window_on_show (GtkWidget *widget,
                             CalCalendarWindow *window)
{
    GDateTime *now;

    now = g_date_time_new_now_local ();
    gtk_calendar_select_month (GTK_CALENDAR (window->calendar),
                               g_date_time_get_month (now) - 1,
                               g_date_time_get_year (now));
    gtk_calendar_select_day (GTK_CALENDAR (window->calendar),
                             g_date_time_get_day_of_month (now));
    g_date_time_unref (now);
}

static void
cal_calendar_window_on_hide (GtkWidget *widget,
                             CalCalendarWindow *window)
{
    /* 弹窗隐藏（Esc/外点/二次点击均经此）时复位锚定按钮 */
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (window->button), FALSE);
}

CalCalendarWindow *
cal_calendar_window_new (XfcePanelPlugin *plugin,
                         GtkWidget *anchor_button)
{
    CalCalendarWindow *window;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);
    g_return_val_if_fail (GTK_IS_WIDGET (anchor_button), NULL);

    window = g_slice_new0 (CalCalendarWindow);
    window->plugin = plugin;
    window->button = anchor_button;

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

        window->calendar = gtk_calendar_new ();
        gtk_calendar_set_display_options (GTK_CALENDAR (window->calendar),
                                          GTK_CALENDAR_SHOW_HEADING
                                          | GTK_CALENDAR_SHOW_DAY_NAMES
                                          | GTK_CALENDAR_SHOW_WEEK_NUMBERS);
        gtk_container_add (GTK_CONTAINER (window->window), window->calendar);
        gtk_widget_show (window->calendar);

        g_signal_connect (G_OBJECT (window->window), "show",
                          G_CALLBACK (cal_calendar_window_on_show), window);
        g_signal_connect (G_OBJECT (window->window), "hide",
                          G_CALLBACK (cal_calendar_window_on_hide), window);
    }

    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (window->button), TRUE);
    xfce_panel_plugin_popup_window (window->plugin, GTK_WINDOW (window->window), NULL);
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
        window->calendar = NULL;
    }

    g_slice_free (CalCalendarWindow, window);
}
