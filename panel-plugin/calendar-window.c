/* SPDX-License-Identifier: GPL-2.0-or-later */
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
    GtkWidget *grid;      /* 月历网格（弹窗隐藏前收起其选择器用） */
    GtkCssProvider *font_provider;      /* 弹窗字体 CSS（阶段 10，每实例） */
    /* 修复批次 W2 收敛守卫：上次 recenter 计算目标。目标未变而窗口未
     * 到位 = 上次 move 未生效（X 迟滞/WM 干预），继续重试只会自激
     * configure→recenter 死循环（2026-11-14 弹窗打开态 ~50% CPU 自旋，
     * perf 定位 79% 在 recenter_idle） */
    gboolean has_last_recenter;
    gint last_recenter_x;
    gint last_recenter_y;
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
    /* 新一次打开允许一轮重新居中（W2 收敛守卫复位） */
    window->has_last_recenter = FALSE;
    /* 弹窗可见：世界时钟秒级 tick 启动（显隐联动，修复批次 W） */
    if (window->panel != NULL)
        cal_popup_modules_set_active_all (window->panel, TRUE);
    cal_calendar_window_refresh (window);
}

static void
cal_calendar_window_on_hide (GtkWidget *widget,
                             CalCalendarWindow *window)
{
    /* 弹窗隐藏（Esc/外点/二次点击均经此）时复位锚定按钮，并先收起
     * 年月选择器 */
    (void) widget;
    if (window->grid != NULL)
        cal_calendar_grid_popdown (CAL_CALENDAR_GRID (window->grid));
    /* 弹窗隐藏：世界时钟秒级 tick 停止并销毁（B-5"关闭即停"，修复批次
     * W；销毁路径不走 hide 信号，时钟由 wc_state_free 兜底释放） */
    if (window->panel != NULL)
        cal_popup_modules_set_active_all (window->panel, FALSE);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (window->button), FALSE);
}

static void cal_calendar_window_on_day_selected (GtkWidget *grid,
                                                 GDateTime *day,
                                                 CalCalendarWindow *window);
static gboolean cal_calendar_window_on_configure (GtkWidget *widget,
                                                  GdkEventConfigure *event,
                                                  CalCalendarWindow *window);
static void cal_calendar_window_recenter_now (CalCalendarWindow *window);
/* 面板（重）建后挂接面板内信号：网格选中日 → 右栏联动。
 * 分隔条已禁拖（2026-11-07），分隔条位置持久化随之移除（键于阶段 10 删） */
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

/* popup-modules 设置变化 → 整面板重建（廉价，模块少） */
static void cal_calendar_window_rebuild_panel (CalCalendarWindow *window);

static void
cal_calendar_window_on_layout_changed (GObject *store, GParamSpec *pspec,
                                       CalCalendarWindow *window)
{
    (void) store;
    (void) pspec;
    cal_calendar_window_rebuild_panel (window);
}

/* 整面板重建（布局变化/语言切换共用；弹窗未创建 = no-op，首次构建
 * 即为当前状态） */
static void
cal_calendar_window_rebuild_panel (CalCalendarWindow *window)
{
    if (window->window == NULL || window->panel == NULL)
        return;

    gtk_container_remove (GTK_CONTAINER (window->window), window->panel);
    window->panel = cal_popup_modules_build_panel (
        window->store,
        cal_settings_store_get_popup_modules (window->store),
        NULL, NULL);
    gtk_container_add (GTK_CONTAINER (window->window), window->panel);
    gtk_widget_show_all (window->panel);    /* 重建后同样要级联显示 */
    cal_calendar_window_connect_panel (window);
    if (window->selected != NULL)
        cal_calendar_window_refresh (window);
    /* 弹窗开着时布局重建：新世界时钟模块 tick 启动（旧模块随旧面板销毁，
     * 时钟已在 wc_state_free 释放；显隐联动，修复批次 W） */
    if (window->window != NULL
        && gtk_widget_get_visible (window->window))
        cal_popup_modules_set_active_all (window->panel, TRUE);
}

/* 语言切换 → 整面板重建（见 calendar-window.h；由 plugin.c 在应用新
 * locale 之后调用，构造期文案 Today/本地 随新语言装配） */
void
cal_calendar_window_on_language_changed (CalCalendarWindow *window)
{
    g_return_if_fail (window != NULL);
    cal_calendar_window_rebuild_panel (window);
}

static void cal_calendar_window_on_sources_changed (GObject *store,
                                                    GParamSpec *pspec,
                                                    CalCalendarWindow *window);
static void cal_calendar_window_on_data_reloaded (CalFestivalData *data,
                                                  CalCalendarWindow *window);
static void cal_calendar_window_apply_popup_font (CalCalendarWindow *window);

/* ── 弹窗字体（阶段 10，design.md §3.14）：每实例 GtkCssProvider ──
 * 挂弹窗窗口自身 StyleContext（后代全部级联；多实例互不干扰）。
 * 规则：#calendar-popup = 基准字体/字号（弹窗普通文本）；.cal-big =
 * 基准 +2（年月标签、今日按钮，calendar-grid 加类）；.cal-sub = 基准
 * −2（网格副行，特异性压过静态表的 80% 规则）。未启用/字体无效 =
 * 载入空规则，整体回退主题默认（静态 grid CSS 的 .cal-sub 80% 复效）。
 * 字号取 Pango 描述串（FontButton 产出点数字号；绝对尺寸用 px 单位）。 */

/* 派生字号 CSS 值（pt；绝对尺寸描述串用 px） */
static gchar *
popup_font_size_css (PangoFontDescription *desc, gint delta)
{
    gdouble size = pango_font_description_get_size (desc) / (gdouble) PANGO_SCALE;

    if (pango_font_description_get_size_is_absolute (desc))
        return g_strdup_printf ("%gpx", size + delta);
    return g_strdup_printf ("%gpt", size + delta);
}

static void
cal_calendar_window_apply_popup_font (CalCalendarWindow *window)
{
    gboolean enabled = FALSE;
    gchar *font = NULL;
    PangoFontDescription *desc = NULL;
    GString *css;

    if (window->window == NULL)
        return;                         /* 弹窗未创建：首次构建时应用 */

    if (window->store != NULL)
    {
        g_object_get (G_OBJECT (window->store),
                      "popup-font-enabled", &enabled,
                      "popup-font", &font,
                      NULL);
    }
    if (enabled && font != NULL && *font != '\0')
        desc = pango_font_description_from_string (font);
    g_free (font);

    css = g_string_new (NULL);
    if (desc != NULL
        && pango_font_description_get_family (desc) != NULL
        && pango_font_description_get_size (desc) > 0)
    {
        PangoStyle style = pango_font_description_get_style (desc);
        PangoWeight weight = pango_font_description_get_weight (desc);
        gchar *base = popup_font_size_css (desc, 0);
        gchar *big = popup_font_size_css (desc, +2);
        gchar *sub = popup_font_size_css (desc, -2);

        g_string_append_printf (css, "#calendar-popup { font-family: \"%s\"; "
                                     "font-size: %s;",
                                pango_font_description_get_family (desc), base);
        if (style == PANGO_STYLE_ITALIC)
            g_string_append (css, " font-style: italic;");
        else if (style == PANGO_STYLE_OBLIQUE)
            g_string_append (css, " font-style: oblique;");
        if (weight != PANGO_WEIGHT_NORMAL)
            g_string_append_printf (css, " font-weight: %d;",
                                    (gint) CLAMP (weight, 100, 900));
        g_string_append (css, " }\n");
        g_string_append_printf (css, "#calendar-popup .cal-big { font-size: %s; }\n",
                                big);
        g_string_append_printf (css, "#calendar-popup .cal-sub { font-size: %s; }\n",
                                sub);
        g_free (base);
        g_free (big);
        g_free (sub);
    }
    /* else：空规则 = 未启用/字体无效 → 全部回退主题默认 */

    if (window->font_provider == NULL)
    {
        window->font_provider = gtk_css_provider_new ();
        gtk_style_context_add_provider (
            gtk_widget_get_style_context (window->window),
            GTK_STYLE_PROVIDER (window->font_provider),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    gtk_css_provider_load_from_data (window->font_provider, css->str, -1, NULL);
    g_string_free (css, TRUE);
    if (desc != NULL)
        pango_font_description_free (desc);
}

static void
cal_calendar_window_on_popup_font_changed (GObject *store,
                                          GParamSpec *pspec,
                                          CalCalendarWindow *window)
{
    (void) store;
    (void) pspec;
    cal_calendar_window_apply_popup_font (window);
}

/* 注意：window 是普通 g_slice 结构（非 GObject），此处必须用
 * g_signal_connect —— g_signal_connect_object 的第 4 参数要求 GObject，
 * 传结构体指针会断言失败并被静默跳过（批次 D/I 两轮布局/即时刷新失效
 * 的共同根因）；生命周期以 free 中按数据断开保证 */
static void
cal_calendar_window_connect_store (CalCalendarWindow *window)
{
    g_signal_connect (G_OBJECT (window->store), "notify::popup-modules",
                      G_CALLBACK (cal_calendar_window_on_layout_changed),
                      window);
    g_signal_connect (G_OBJECT (window->store), "notify::traditional-calendar",
                      G_CALLBACK (cal_calendar_window_on_sources_changed),
                      window);
    g_signal_connect (G_OBJECT (window->store), "notify::festival-categories",
                      G_CALLBACK (cal_calendar_window_on_sources_changed),
                      window);
    /* 语言切换不在此监听：整面板重建由 plugin.c 在应用新 locale 之后
     * 显式驱动（验收 A-4/5/6 修复——store notify 自行重建会先于 locale
     * 应用执行，构造期文案 Today/本地 落后一拍；顺序依赖连接序 = 反模式） */
    /* 弹窗字体（阶段 10）：设置变化即时重生成 CSS */
    g_signal_connect (G_OBJECT (window->store), "notify::popup-font",
                      G_CALLBACK (cal_calendar_window_on_popup_font_changed),
                      window);
    g_signal_connect (G_OBJECT (window->store), "notify::popup-font-enabled",
                      G_CALLBACK (cal_calendar_window_on_popup_font_changed),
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

        /* 弹窗字体（阶段 10）：窗口就绪即挂每实例 CSS（store notify 亦更新） */
        cal_calendar_window_apply_popup_font (window);

        /* 两栏模块面板（布局来自 store 的 popup-modules；空 = 默认布局）。
         * 分隔条初始位置（持久化值或两栏等分）由框架 build_panel 负责。
         * xfce_panel_plugin_popup_window 只 gtk_widget_show 窗口本身
         * （GTK3 不级联显示子件），内容必须自行 show_all——对照时钟插件
         * clock.c 的 gtk_widget_show (plugin->calendar) */
        window->panel = cal_popup_modules_build_panel (
            window->store,
            cal_settings_store_get_popup_modules (window->store),
            NULL, NULL);
        gtk_container_add (GTK_CONTAINER (window->window), window->panel);
        gtk_widget_show_all (window->panel);

        cal_calendar_window_connect_panel (window);
        g_signal_connect (G_OBJECT (window->window), "configure-event",
                          G_CALLBACK (cal_calendar_window_on_configure),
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

    /* 修复批次 W2 收敛守卫：目标与上次相同而窗口仍未到位 = 上次 move
     * 未生效，重试只会自激 move→configure→recenter 死循环（每次循环
     * ~4 次 X 同步往返 + 1 次 move，实测 ~16k 循环/秒、wrapper ~50% +
     * Xorg ~55% CPU）。停手；真外部扰动（面板移动/显示器/内容尺寸）
     * 会改变输入从而改变目标，自然放行 */
    if (window->has_last_recenter
        && x == window->last_recenter_x
        && y == window->last_recenter_y
        && (x != wx || y != wy))
        return;
    window->has_last_recenter = TRUE;
    window->last_recenter_x = x;
    window->last_recenter_y = y;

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
    /* 连接以 window 结构为 user_data（非 GObject 挂靠），显式按数据断开 */
    if (window->store != NULL)
        g_signal_handlers_disconnect_by_data (G_OBJECT (window->store),
                                              window);
    g_clear_object (&window->font_provider);
    g_signal_handlers_disconnect_by_data (
        G_OBJECT (cal_festival_data_get_default ()), window);
    g_clear_object (&window->store);
    g_slice_free (CalCalendarWindow, window);
}
