/*
 * panel-plugin/panel-button.c - 面板按钮实现
 *
 * 结构对照面板内置时钟插件（xfce4-panel 4.20 plugins/clock/clock.c）：
 * toggle button + 每次按钮点击触发一次渲染 + tooltip 即时刷新。
 * 点击弹窗逻辑委托给 calendar-window。
 */

#include "panel-button.h"

#include "calendar-window.h"
#include "core/format.h"

struct _CalPanelButton
{
    XfcePanelPlugin *plugin;
    GtkWidget *button;      /* xfce_panel_create_toggle_button */
    GtkWidget *label;       /* 时间文本 */
    gchar *format;          /* 主显示格式 */
    gchar *tooltip_format;  /* tooltip 独立格式 */
    gboolean tooltip_enabled;
    CalClock *clock;        /* 时间源 */
    CalCalendarWindow *calendar;  /* 点击弹出的日历窗口 */
};

static const gchar *DEFAULT_FORMAT = "%H:%M";
static const gchar *DEFAULT_TOOLTIP_FORMAT = "%Y-%m-%d %A %H:%M:%S";

static void
cal_panel_button_render (CalPanelButton *button,
                         GDateTime *now)
{
    gchar *text;

    g_return_if_fail (button != NULL);
    g_return_if_fail (now != NULL);

    text = cal_format_render_or_default (now, button->format, DEFAULT_FORMAT);
    gtk_label_set_text (GTK_LABEL (button->label), text);
    g_free (text);

    if (button->tooltip_enabled)
    {
        /* 用纯文本 tooltip，避免格式串输出中的 & < > 破坏 markup */
        text = cal_format_render_or_default (now, button->tooltip_format,
                                             DEFAULT_TOOLTIP_FORMAT);
        gtk_widget_set_tooltip_text (button->button, text);
        g_free (text);
        gtk_widget_trigger_tooltip_query (button->button);
    }
    else if (gtk_widget_get_tooltip_text (button->button) != NULL)
    {
        gtk_widget_set_tooltip_text (button->button, NULL);
    }
}

static void
cal_panel_button_tick (CalClock *clock,
                       GDateTime *now,
                       CalPanelButton *button)
{
    (void) clock;
    cal_panel_button_render (button, now);
}

static void
cal_panel_button_apply_interval (CalPanelButton *button)
{
    guint interval = cal_format_has_seconds (button->format) ? 1000 : 60000;

    cal_clock_set_interval (button->clock, interval);
}

static gboolean
cal_panel_button_press (GtkWidget *widget,
                        GdkEventButton *event,
                        CalPanelButton *button)
{
    (void) widget;

    if (event->button == 1 && event->type == GDK_BUTTON_PRESS)
    {
        /* 左键单击：开关日历弹窗（弹窗关闭行为由 panel 侧 grab 逻辑保证） */
        cal_calendar_window_toggle (button->calendar);
        return TRUE;
    }

    /* 其余按键交给默认处理（面板右键菜单等） */
    return FALSE;
}

CalPanelButton *
cal_panel_button_new (XfcePanelPlugin *plugin)
{
    CalPanelButton *button;
    GDateTime *now;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);

    button = g_slice_new0 (CalPanelButton);
    button->plugin = plugin;
    button->format = g_strdup (DEFAULT_FORMAT);
    button->tooltip_format = g_strdup (DEFAULT_TOOLTIP_FORMAT);
    button->tooltip_enabled = TRUE;

    button->button = xfce_panel_create_toggle_button ();
    gtk_button_set_relief (GTK_BUTTON (button->button), GTK_RELIEF_NONE);
    gtk_widget_set_name (button->button, "calendar-button");

    /* 与时钟插件一致：事件须接在按钮上，否则默认处理器会拦截 */
    g_signal_connect (G_OBJECT (button->button), "button-press-event",
                      G_CALLBACK (cal_panel_button_press), button);

    button->label = gtk_label_new (NULL);
    gtk_container_add (GTK_CONTAINER (button->button), button->label);
    gtk_widget_show (button->label);

    button->clock = cal_clock_new (60000);
    g_signal_connect (G_OBJECT (button->clock), "tick",
                      G_CALLBACK (cal_panel_button_tick), button);

    button->calendar = cal_calendar_window_new (plugin, button->button);

    /* 立即渲染一次，不等首个 tick */
    now = g_date_time_new_now_local ();
    cal_panel_button_render (button, now);
    g_date_time_unref (now);

    gtk_widget_show (button->button);

    return button;
}

GtkWidget *
cal_panel_button_get_widget (CalPanelButton *button)
{
    g_return_val_if_fail (button != NULL, NULL);
    return button->button;
}

void
cal_panel_button_set_format (CalPanelButton *button,
                             const gchar *format)
{
    GDateTime *now;

    g_return_if_fail (button != NULL);

    if (g_strcmp0 (button->format, format) == 0)
        return;

    g_free (button->format);
    button->format = g_strdup (format != NULL && *format != '\0' ? format : DEFAULT_FORMAT);

    cal_panel_button_apply_interval (button);
    now = g_date_time_new_now_local ();
    cal_panel_button_render (button, now);
    g_date_time_unref (now);
}

const gchar *
cal_panel_button_get_format (CalPanelButton *button)
{
    g_return_val_if_fail (button != NULL, NULL);
    return button->format;
}

void
cal_panel_button_set_tooltip_enabled (CalPanelButton *button,
                                      gboolean enabled)
{
    GDateTime *now;

    g_return_if_fail (button != NULL);

    if (button->tooltip_enabled == enabled)
        return;

    button->tooltip_enabled = enabled;
    now = g_date_time_new_now_local ();
    cal_panel_button_render (button, now);
    g_date_time_unref (now);
}

gboolean
cal_panel_button_get_tooltip_enabled (CalPanelButton *button)
{
    g_return_val_if_fail (button != NULL, FALSE);
    return button->tooltip_enabled;
}

void
cal_panel_button_set_tooltip_format (CalPanelButton *button,
                                     const gchar *format)
{
    GDateTime *now;

    g_return_if_fail (button != NULL);

    if (g_strcmp0 (button->tooltip_format, format) == 0)
        return;

    g_free (button->tooltip_format);
    button->tooltip_format = g_strdup (format != NULL && *format != '\0' ? format : DEFAULT_TOOLTIP_FORMAT);

    now = g_date_time_new_now_local ();
    cal_panel_button_render (button, now);
    g_date_time_unref (now);
}

const gchar *
cal_panel_button_get_tooltip_format (CalPanelButton *button)
{
    g_return_val_if_fail (button != NULL, NULL);
    return button->tooltip_format;
}

void
cal_panel_button_free (CalPanelButton *button)
{
    if (button == NULL)
        return;

    /* 断开时钟信号后释放（finalize 内会移除超时源） */
    if (button->clock != NULL)
    {
        g_signal_handlers_disconnect_by_data (G_OBJECT (button->clock), button);
        g_object_unref (button->clock);
        button->clock = NULL;
    }

    cal_calendar_window_free (button->calendar);
    button->calendar = NULL;

    g_free (button->format);
    g_free (button->tooltip_format);
    g_slice_free (CalPanelButton, button);
}
