/*
 * panel-plugin/calendar-window.c - 日历弹窗窗口（阶段 3：两栏模块化面板）
 *
 * 模式完全对照时钟插件 4.20（plugins/clock/clock.c clock_plugin_popup_calendar）：
 * - GTK_WINDOW_TOPLEVEL，窗口创建一次、反复显隐复用；
 * - 定位、屏幕边缘翻转、Esc 关闭、点击窗口外关闭、面板 autohide 锁定
 *   全部由 xfce_panel_plugin_popup_window()（libxfce4panel 4.19+）负责；
 * - 内容 = 弹窗两栏模块框架（popup-modules）构建的 GtkPaned 面板，
 *   替换阶段 1 的 GtkCalendar（design.md §3.19）；
 * - 显示时选中今天并广播各模块 update；store 变化（历法/优先级/布局）
 *   与节日数据热重载即时刷新弹窗。分隔条禁拖，两栏等宽由框架保证。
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
    guint recenter_scheduled;   /* 居中 idle 去重标记 */
    guint autoclose_id;         /* 自动关闭轮询定时器（弹窗可见期间） */
    GtkWidget *grid;      /* 月历网格（弹窗隐藏前收起其选择器用） */
};

static gboolean cal_calendar_window_autoclose_tick (gpointer data);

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
    if (window->autoclose_id == 0)
        window->autoclose_id = g_timeout_add (250,
            cal_calendar_window_autoclose_tick, window);
}

static void
cal_calendar_window_on_hide (GtkWidget *widget,
                             CalCalendarWindow *window)
{
    /* 弹窗隐藏（Esc/外点/二次点击/自愈轮询均经此）时复位锚定按钮、
     * 停表，并先收起年月选择器 */
    (void) widget;
    if (window->autoclose_id != 0)
    {
        g_source_remove (window->autoclose_id);
        window->autoclose_id = 0;
    }
    if (window->grid != NULL)
        cal_calendar_grid_close_picker (CAL_CALENDAR_GRID (window->grid));
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (window->button), FALSE);
}

static void cal_calendar_window_on_day_selected (GtkWidget *grid,
                                                 GDateTime *day,
                                                 CalCalendarWindow *window);
static gboolean cal_calendar_window_on_configure (GtkWidget *widget,
                                                  GdkEventConfigure *event,
                                                  CalCalendarWindow *window);
static void cal_calendar_window_recenter_now (CalCalendarWindow *window);
static gboolean cal_calendar_window_on_key_press (GtkWidget *widget,
                                                  GdkEventKey *event,
                                                  CalCalendarWindow *window);
static gboolean cal_calendar_window_autoclose_tick (gpointer data);

/* 面板（重）建后挂接面板内信号：网格选中日 → 右栏联动。
 * 分隔条已禁拖（2026-11-07），paned-position 持久化随之移除 */
static void
cal_calendar_window_connect_panel (CalCalendarWindow *window)
{
    GtkBox *lbox = g_object_get_data (G_OBJECT (window->panel),
                                      "cal-left-box");
    GList *children, *iter;

    window->grid = NULL;    /* 重建后重找（旧面板已销毁） */
    if (lbox == NULL)
        return;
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
            window->grid = content;
        }
    }
    g_list_free (children);
}

/* popup-layout 设置变化 → 整面板重建（廉价，模块少） */
static void
cal_calendar_window_on_layout_changed (GObject *store, GParamSpec *pspec,
                                       CalCalendarWindow *window)
{
    (void) pspec;
    if (window->window == NULL || window->panel == NULL)
        return;

    gtk_container_remove (GTK_CONTAINER (window->window), window->panel);
    window->panel = cal_popup_modules_build_panel (
        window->store,
        cal_settings_store_get_popup_layout (CAL_SETTINGS_STORE (store)),
        NULL, NULL);
    gtk_container_add (GTK_CONTAINER (window->window), window->panel);
    gtk_widget_show_all (window->panel);    /* 重建后同样要级联显示 */
    cal_calendar_window_connect_panel (window);
    if (window->selected != NULL)
        cal_calendar_window_refresh (window);
}

static void cal_calendar_window_on_sources_changed (GObject *store,
                                                    GParamSpec *pspec,
                                                    CalCalendarWindow *window);
static void cal_calendar_window_on_data_reloaded (CalFestivalData *data,
                                                  CalCalendarWindow *window);

/* 注意：window 是普通 g_slice 结构（非 GObject），此处必须用
 * g_signal_connect —— g_signal_connect_object 的第 4 参数要求 GObject，
 * 传结构体指针会断言失败并被静默跳过（批次 D/I 两轮布局/即时刷新失效
 * 的共同根因）；生命周期以 free 中按数据断开保证 */
static void
cal_calendar_window_connect_store (CalCalendarWindow *window)
{
    g_signal_connect (G_OBJECT (window->store), "notify::popup-layout",
                      G_CALLBACK (cal_calendar_window_on_layout_changed),
                      window);
    g_signal_connect (G_OBJECT (window->store), "notify::traditional-calendar",
                      G_CALLBACK (cal_calendar_window_on_sources_changed),
                      window);
    g_signal_connect (G_OBJECT (window->store), "notify::day-text-priority",
                      G_CALLBACK (cal_calendar_window_on_sources_changed),
                      window);
    /* 节日数据热重载 → 右栏即时刷新（网格模块已自行接线重建） */
    g_signal_connect (cal_festival_data_get_default (),
                      CAL_FESTIVAL_DATA_SIGNAL_RELOADED,
                      G_CALLBACK (cal_calendar_window_on_data_reloaded),
                      window);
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

        cal_calendar_window_connect_panel (window);
        g_signal_connect (G_OBJECT (window->window), "configure-event",
                          G_CALLBACK (cal_calendar_window_on_configure),
                          window);
        /* Esc 优先拦截：选择器展开时仅收起选择器（面板侧 Esc 处理会
         * 关闭整个弹窗）；本连接早于面板 popup_window 的连接，先执行 */
        g_signal_connect (G_OBJECT (window->window), "key-press-event",
                          G_CALLBACK (cal_calendar_window_on_key_press),
                          window);

        g_signal_connect (G_OBJECT (window->window), "show",
                          G_CALLBACK (cal_calendar_window_on_show), window);
        g_signal_connect (G_OBJECT (window->window), "hide",
                          G_CALLBACK (cal_calendar_window_on_hide), window);
    }

    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (window->button), TRUE);
    xfce_panel_plugin_popup_window (window->plugin, GTK_WINDOW (window->window), NULL);

    /* 面板 popup_window 排队了一个 idle 重定位（左对齐按钮右侧），会在
     * 映射后再挪一次（首次打开"闪一下"并覆盖居中的根因）。摘除该 idle，
     * 并在进入主循环前同步完成居中（窗口未映射时 move 即存储值，映射
     * 直接出现在居中位，无闪烁）；此后的位置扰动由 configure-event
     * 自愈式居中接管。idle id 经面板公开的数据键读取（Xfce 4.20 pin） */
    {
        guint rid = GPOINTER_TO_UINT (
            g_object_get_data (G_OBJECT (window->plugin),
                               "window-reposition-id"));

        if (rid != 0)
        {
            g_source_remove (rid);
            g_object_set_data (G_OBJECT (window->plugin),
                               "window-reposition-id",
                               GUINT_TO_POINTER (0));
        }
    }
    /* 同步居中：移动请求与映射同批提交，首开不闪烁 */
    cal_calendar_window_recenter_now (window);
}

/* 弹窗居中（2026-11-07 用户要求，批次 L 重做）：水平/垂直中点对齐锚定
 * 按钮显示区域的中点。基准位取面板公共 API
 * xfce_panel_plugin_position_widget()（含箭头方向偏移与显示器钳制，
 * 与面板自身重定位同源），在其上做中点修正并重新钳回显示器——靠近
 * 屏幕边缘时按面板规则贴边，不会越界。
 * 触发 = 窗口 configure-event（自愈式）：面板 idle 重定位/WM 干扰把窗口
 * 挪回去时，下一次 configure 立即拉回居中位；自身移动引发的 configure
 * 位置一致则不再移动（无循环）。
 * Wayland layer-shell 下无 configure/move 语义，居中仅在 X11 生效
 * （局限记录于 design.md）。 */
static void
cal_calendar_window_recenter_now (CalCalendarWindow *window)
{
    GdkRectangle geo;
    GdkMonitor *monitor;
    GtkRequisition nat;
    gint x, y, wx, wy, bx, by, bw, bh, ww, wh;

    if (window->window == NULL ||
        !gtk_widget_get_visible (window->window) ||
        !gtk_widget_get_realized (window->button) ||
        !gtk_widget_get_realized (window->window))
        return;

    /* 面板基准位（含箭头方向偏移 + 显示器钳制；N 轮实测
     * gdk_window_move_to_rect 对本插件弹窗在 X11 上不生效，回退到
     * position_widget 基准 + 手写中点修正的已验证方案） */
    xfce_panel_plugin_position_widget (window->plugin,
                                       window->window, window->button,
                                       &x, &y);

    gdk_window_get_origin (gtk_widget_get_window (window->button), &bx, &by);
    gdk_window_get_origin (gtk_widget_get_window (window->window), &wx, &wy);
    bw = gtk_widget_get_allocated_width (window->button);
    bh = gtk_widget_get_allocated_height (window->button);
    /* 弹窗尺寸取首选尺寸——映射前后均有效（窗口不可调尺寸） */
    gtk_widget_get_preferred_size (window->window, NULL, &nat);
    ww = nat.width;
    wh = nat.height;
    if (bw <= 0 || ww <= 0)
        return;

    switch (xfce_panel_plugin_arrow_type (window->plugin))
    {
        case GTK_ARROW_LEFT:
        case GTK_ARROW_RIGHT:       /* 垂直面板：垂直居中，X 用面板基准 */
            if (bh > 0 && wh > 0)
                y = by + (bh - wh) / 2;
            break;

        default:                    /* 水平面板：水平居中，Y 用面板基准 */
            x = bx + (bw - ww) / 2;
            break;
    }

    /* 中点修正后重新钳回按钮所在显示器（贴边而不越界） */
    monitor = gdk_display_get_monitor_at_window (
        gdk_display_get_default (),
        gtk_widget_get_window (window->button));
    gdk_monitor_get_geometry (monitor, &geo);
    if (x > geo.x + geo.width - ww)
        x = geo.x + geo.width - ww;
    if (x < geo.x)
        x = geo.x;
    if (y > geo.y + geo.height - wh)
        y = geo.y + geo.height - wh;
    if (y < geo.y)
        y = geo.y;

    if (x != wx || y != wy)
        gtk_window_move (GTK_WINDOW (window->window), x, y);
}

static gboolean
cal_calendar_window_recenter_idle (gpointer data)
{
    CalCalendarWindow *window = data;

    window->recenter_scheduled = FALSE;
    cal_calendar_window_recenter_now (window);
    return FALSE;
}

/* configure 去重调度：一帧内多个 configure 合并为一次居中；
 * idle 晚于面板自身重定位与尺寸分配，值均为终值 */
static void
cal_calendar_window_schedule_recenter (CalCalendarWindow *window)
{
    if (!window->recenter_scheduled && window->window != NULL)
    {
        window->recenter_scheduled = TRUE;
        g_idle_add (cal_calendar_window_recenter_idle, window);
    }
}

static gboolean
cal_calendar_window_on_configure (GtkWidget *widget,
                                  GdkEventConfigure *event,
                                  CalCalendarWindow *window)
{
    (void) widget;
    (void) event;
    cal_calendar_window_schedule_recenter (window);
    return FALSE;                   /* 不拦截，默认处理照常 */
}

/* Esc：年月选择器展开时仅收起选择器，再次 Esc 才关闭弹窗 */
static gboolean
cal_calendar_window_on_key_press (GtkWidget *widget,
                                  GdkEventKey *event,
                                  CalCalendarWindow *window)
{
    (void) widget;
    if (event->keyval == GDK_KEY_Escape && window->grid != NULL &&
        cal_calendar_grid_picker_visible (CAL_CALENDAR_GRID (window->grid)))
    {
        cal_calendar_grid_close_picker (CAL_CALENDAR_GRID (window->grid));
        return TRUE;
    }
    return FALSE;
}

/* 自动关闭自愈轮询（批次 P）：面板的自动关闭依赖 popup_window 的设备
 * 抓取；实测同进程设置对话框/选择器交互后抓取可能失效（点击别处弹窗
 * 不消失）。轮询：指针按着按键且位于弹窗与插件按钮之外 → 主动关闭
 * （与面板抓取期行为一致；两者并存时先到先关，重复隐藏无害） */
static gboolean
cal_calendar_window_autoclose_tick (gpointer data)
{
    CalCalendarWindow *window = data;
    GdkDevice *pointer;
    GdkWindow *under, *top, *popup_gdk, *plug_gdk;
    GdkModifierType mask = 0;

    if (window->window == NULL || !gtk_widget_get_visible (window->window))
        return FALSE;               /* 弹窗已关，停表 */

    pointer = gdk_seat_get_pointer (gdk_display_get_default_seat (
        gdk_display_get_default ()));
    under = gdk_window_get_device_position (
        gdk_get_default_root_window (), pointer, NULL, NULL, &mask);
    popup_gdk = gtk_widget_get_window (window->window);
    plug_gdk = gtk_widget_get_window (window->button);

    top = (under != NULL) ? gdk_window_get_effective_toplevel (under) : NULL;
    if (top != popup_gdk && top != plug_gdk &&
        (mask & (GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK)))
        gtk_widget_hide (window->window);

    return TRUE;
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
    if (window->autoclose_id != 0)
    {
        g_source_remove (window->autoclose_id);
        window->autoclose_id = 0;
    }
    if (window->selected != NULL)
    {
        g_date_time_unref (window->selected);
        window->selected = NULL;
    }
    /* 连接以 window 结构为 user_data（非 GObject 挂靠），显式按数据断开 */
    if (window->store != NULL)
        g_signal_handlers_disconnect_by_data (G_OBJECT (window->store),
                                              window);
    g_signal_handlers_disconnect_by_data (
        G_OBJECT (cal_festival_data_get_default ()), window);
    g_clear_object (&window->store);
    g_slice_free (CalCalendarWindow, window);
}
