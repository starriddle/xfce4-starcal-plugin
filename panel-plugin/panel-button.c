/* SPDX-License-Identifier: GPL-2.0-or-later */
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
    GtkWidget *tooltip_label;     /* 自定义 tooltip 标签（阶段 6 U-1：
                              * 字体设置须作用于提示文字 → query-tooltip
                              * 自定义部件承载，字体随 font 设置） */
    gchar *format;          /* 主显示格式 */
    gchar *tooltip_format;  /* tooltip 独立格式 */
    gboolean tooltip_enabled;
    CalClock *clock;        /* 主时间源（驱动面板显示） */
    CalClock *tooltip_clock;      /* 悬浮期间的 tooltip 时间源，离开即销毁（对照时钟插件） */
    CalCalendarWindow *calendar;  /* 点击弹出的日历窗口 */
    CalSettingsStore *store;      /* 每实例设置模型（转交日历弹窗） */
};

/* 最后兜底常量（与 settings-store.c 的内置默认一致；阶段 10 默认改版，
 * 验收调整批次 F3：标签默认 %R） */
static const gchar *DEFAULT_FORMAT = "%R";
static const gchar *DEFAULT_TOOLTIP_FORMAT = "%c";

static void cal_panel_button_render_tooltip (CalPanelButton *button, GDateTime *now);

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
        cal_panel_button_render_tooltip (button, now);
    else if (gtk_widget_get_has_tooltip (button->button))
        gtk_widget_set_has_tooltip (button->button, FALSE);
}

/* 仅刷新 tooltip（悬浮期间的 tooltip tick 走这里，不动标签） */
static void
cal_panel_button_render_tooltip (CalPanelButton *button,
                                 GDateTime *now)
{
    gchar *text;

    /* 自定义 tooltip 标签（阶段 6 U-1：字体随设置）；文本 set_text
     * 避免 & < > 破坏 markup；重新启用时恢复 has_tooltip（禁用分支
     * 会关掉） */
    gtk_widget_set_has_tooltip (button->button, TRUE);
    text = cal_format_render_or_default (now, button->tooltip_format,
                                         DEFAULT_TOOLTIP_FORMAT);
    gtk_label_set_text (GTK_LABEL (button->tooltip_label), text);
    g_free (text);
    gtk_widget_trigger_tooltip_query (button->button);
}

/* 字体应用（阶段 6 U-1；验收反馈批 O 起受 font-enabled 门控）：仅面板
 * 按钮文字与提示文字；未启用 = 主题默认。经 Pango 属性
 * （gtk_widget_override_font 已弃用） */
static void
cal_panel_button_set_label_font (GtkWidget *label, PangoFontDescription *desc)
{
    PangoAttrList *attrs = pango_attr_list_new ();

    if (desc != NULL)
        pango_attr_list_insert (attrs, pango_attr_font_desc_new (desc));
    gtk_label_set_attributes (GTK_LABEL (label), attrs);
    pango_attr_list_unref (attrs);
}

static void
cal_panel_button_apply_font (CalPanelButton *button)
{
    gboolean custom = (button->store != NULL)
        && cal_settings_store_get_panel_font_enabled (button->store);
    const gchar *font = custom
        ? cal_settings_store_get_panel_font (button->store) : NULL;
    PangoFontDescription *desc =
        (font != NULL && *font != '\0')
            ? pango_font_description_from_string (font) : NULL;

    cal_panel_button_set_label_font (button->label, desc);
    cal_panel_button_set_label_font (button->tooltip_label, desc);
    if (desc != NULL)
        pango_font_description_free (desc);
}

/* query-tooltip：提供自定义标签（每次调用需重设）；提示关闭时返回
 * FALSE 不显示 */
static gboolean
cal_panel_button_query_tooltip (GtkWidget  *widget,
                                gint        x,
                                gint        y,
                                gboolean    keyboard_mode,
                                GtkTooltip *tooltip,
                                CalPanelButton *button)
{
    (void) widget;
    (void) x;
    (void) y;
    (void) keyboard_mode;

    if (!button->tooltip_enabled)
        return FALSE;
    gtk_tooltip_set_custom (tooltip, button->tooltip_label);
    return TRUE;
}

/* store "font" 变化 → 即时应用 */
static void
cal_panel_button_font_changed (GObject *store, GParamSpec *pspec,
                               CalPanelButton *button)
{
    (void) store;
    (void) pspec;
    cal_panel_button_apply_font (button);
}

static void
cal_panel_button_tooltip_tick (CalClock *clock,
                               GDateTime *now,
                               CalPanelButton *button)
{
    (void) clock;
    cal_panel_button_render_tooltip (button, now);
}

/* 停止并释放悬浮期间的 tooltip 时间源 */
static void
cal_panel_button_stop_tooltip_clock (CalPanelButton *button)
{
    if (button->tooltip_clock != NULL)
    {
        g_signal_handlers_disconnect_by_data (G_OBJECT (button->tooltip_clock), button);
        g_object_unref (button->tooltip_clock);
        button->tooltip_clock = NULL;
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

/* 主显示刷新间隔由主格式决定（对照 clock_time_interval_from_format）；
 * 弹窗"日期详情"不含时间（时间归阶段 4 世界时钟模块），无提速需求 */
static void
cal_panel_button_apply_interval (CalPanelButton *button)
{
    cal_clock_set_interval (button->clock,
                            cal_format_has_seconds (button->format)
                                ? 1000 : 60000);
}

static gboolean
cal_panel_button_enter_notify (GtkWidget *widget,
                               GdkEventCrossing *event,
                               CalPanelButton *button)
{
    GDateTime *now;

    (void) widget;
    (void) event;

    /* 悬浮期间启动 tooltip 独立时间源：间隔由 tooltip 格式决定（对照时钟插件） */
    if (button->tooltip_enabled && button->tooltip_clock == NULL)
    {
        button->tooltip_clock = cal_clock_new (cal_format_has_seconds (button->tooltip_format)
                                               ? 1000 : 60000);
        g_signal_connect (G_OBJECT (button->tooltip_clock), "tick",
                          G_CALLBACK (cal_panel_button_tooltip_tick), button);

        now = g_date_time_new_now_local ();
        cal_panel_button_render_tooltip (button, now);
        g_date_time_unref (now);
    }

    return FALSE;
}

static gboolean
cal_panel_button_leave_notify (GtkWidget *widget,
                               GdkEventCrossing *event,
                               CalPanelButton *button)
{
    (void) widget;
    (void) event;

    /* 离开即销毁 tooltip 时间源，不悬浮零开销 */
    cal_panel_button_stop_tooltip_clock (button);
    return FALSE;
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
cal_panel_button_new (XfcePanelPlugin  *plugin,
                      CalSettingsStore *store)
{
    CalPanelButton *button;
    GDateTime *now;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);

    button = g_slice_new0 (CalPanelButton);
    button->store = (store != NULL) ? g_object_ref (store) : NULL;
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
    g_signal_connect (G_OBJECT (button->button), "enter-notify-event",
                      G_CALLBACK (cal_panel_button_enter_notify), button);
    g_signal_connect (G_OBJECT (button->button), "leave-notify-event",
                      G_CALLBACK (cal_panel_button_leave_notify), button);

    button->label = gtk_label_new (NULL);
    gtk_container_add (GTK_CONTAINER (button->button), button->label);
    gtk_widget_show (button->label);

    /* 自定义 tooltip 标签（阶段 6 U-1：字体作用于提示文字）；
     * tooltip_enabled 初值 TRUE → has_tooltip 打开 */
    button->tooltip_label = gtk_label_new (NULL);
    g_object_ref_sink (button->tooltip_label);
    gtk_widget_set_has_tooltip (button->button, TRUE);
    g_signal_connect (G_OBJECT (button->button), "query-tooltip",
                      G_CALLBACK (cal_panel_button_query_tooltip), button);

    /* 字体（阶段 6 U-1）：初值 + 设置变化即时应用 */
    cal_panel_button_apply_font (button);
    if (button->store != NULL)
    {
        g_signal_connect (G_OBJECT (button->store), "notify::panel-font",
                          G_CALLBACK (cal_panel_button_font_changed), button);
        g_signal_connect (G_OBJECT (button->store), "notify::panel-font-enabled",
                          G_CALLBACK (cal_panel_button_font_changed), button);
    }

    button->clock = cal_clock_new (60000);
    g_signal_connect (G_OBJECT (button->clock), "tick",
                      G_CALLBACK (cal_panel_button_tick), button);

    button->calendar = cal_calendar_window_new (plugin, button->button,
                                                button->store);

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

/* 立即重渲染一次（语言切换后 %A 等随新 locale；平时由 tick 驱动） */
void
cal_panel_button_refresh (CalPanelButton *button)
{
    GDateTime *now;

    g_return_if_fail (button != NULL);

    now = g_date_time_new_now_local ();
    cal_panel_button_render (button, now);
    g_date_time_unref (now);
}

/* 语言切换链（见 panel-button.h） */
void
cal_panel_button_on_language_changed (CalPanelButton *button)
{
    g_return_if_fail (button != NULL);

    cal_panel_button_refresh (button);
    cal_calendar_window_on_language_changed (button->calendar);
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
    if (!enabled)
        cal_panel_button_stop_tooltip_clock (button);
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

    /* 悬浮中则同步新格式的刷新间隔 */
    if (button->tooltip_clock != NULL)
        cal_clock_set_interval (button->tooltip_clock,
                                cal_format_has_seconds (button->tooltip_format) ? 1000 : 60000);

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

    cal_panel_button_stop_tooltip_clock (button);

    /* 断开时钟信号后释放（finalize 内会移除超时源） */
    if (button->clock != NULL)
    {
        g_signal_handlers_disconnect_by_data (G_OBJECT (button->clock), button);
        g_object_unref (button->clock);
        button->clock = NULL;
    }

    cal_calendar_window_free (button->calendar);
    button->calendar = NULL;

    if (button->store != NULL)
        g_signal_handlers_disconnect_by_data (G_OBJECT (button->store),
                                              button);
    gtk_widget_destroy (button->tooltip_label);   /* ref_sink 持有 */
    g_free (button->format);
    g_free (button->tooltip_format);
    g_slice_free (CalPanelButton, button);
}
