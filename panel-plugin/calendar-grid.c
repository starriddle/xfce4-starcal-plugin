/*
 * panel-plugin/calendar-grid.c - 自绘日历网格实现（design.md §3.7/§3.14）
 */

#include "calendar-grid.h"
#include "features/feature-provider.h"
#include "features/traditional/traditional.h"
#include "features/traditional/festival-data.h"
#include <glib/gi18n.h>

/* 回调互引用的前向声明 */
static gboolean cal_calendar_grid_on_cell_pressed (GtkWidget *cell_box,
                                                   GdkEventButton *event,
                                                   CalCalendarGrid *grid);
static gboolean cal_calendar_grid_on_scroll (GtkWidget *widget,
                                             GdkEventScroll *event,
                                             CalCalendarGrid *grid);
void cal_calendar_grid_flip_month (CalCalendarGrid *grid, gint delta);

/* ── 日期类别（颜色模型 §3.14） ─────────────────────────────────── */

typedef enum
{
    CAL_DAYCAT_NORMAL,      /* 普通工作日 */
    CAL_DAYCAT_WEEKEND,     /* 双休日 */
    CAL_DAYCAT_REST,        /* 法定休息日（rest=true 命中，含正日） */
    CAL_DAYCAT_WORK         /* 调休上班日（rest=false 命中） */
} CalDayCategory;

struct _CalCalendarGrid
{
    GtkBox parent_instance;

    CalSettingsStore *store;        /* 批次 E 起 week-start/优先级接 store */
    gint   week_start;              /* 0=周日..6=周六 */
    gint   shown_year, shown_month; /* 当前显示年月 */
    gdouble scroll_accum;           /* 平滑滚动（触摸板）累计量，满 1 翻一月 */
    GDateTime *selected;            /* 选中日（NULL=未选中） */

    GtkWidget *label_month;         /* "年月"标签（点击弹选择器） */
    GtkWidget *picker_revealer;     /* 年月选择器容器（内嵌 Revealer） */
    GtkWidget *year_view;           /* 年份列表（9 行视口，当前居中） */
    GtkWidget *month_view;          /* 月份列表 */
    GtkListStore *year_store;
    GtkListStore *month_store;
    GtkWidget *grid;                /* 7 列 GtkGrid：表头 + 42 格 */
};

enum
{
    SIGNAL_DAY_SELECTED,
    N_SIGNALS
};

static guint grid_signals[N_SIGNALS];

static void cal_calendar_grid_finalize (GObject *object);

G_DEFINE_FINAL_TYPE (CalCalendarGrid, cal_calendar_grid, GTK_TYPE_BOX)

static void
cal_calendar_grid_class_init (CalCalendarGridClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->finalize = cal_calendar_grid_finalize;

    grid_signals[SIGNAL_DAY_SELECTED] =
        g_signal_new (CAL_CALENDAR_GRID_SIGNAL_DAY_SELECTED,
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL,
                      g_cclosure_marshal_VOID__BOXED,
                      G_TYPE_NONE, 1, G_TYPE_DATE_TIME);
}

static void
cal_calendar_grid_finalize (GObject *object)
{
    CalCalendarGrid *grid = CAL_CALENDAR_GRID (object);

    g_clear_object (&grid->store);
    if (grid->selected != NULL)
    {
        g_date_time_unref (grid->selected);
        grid->selected = NULL;
    }
    G_OBJECT_CLASS (cal_calendar_grid_parent_class)->finalize (object);
}

static void
cal_calendar_grid_init (CalCalendarGrid *grid)
{
    gtk_orientable_set_orientation (GTK_ORIENTABLE (grid),
                                    GTK_ORIENTATION_VERTICAL);
    grid->week_start = 0;
    grid->scroll_accum = 0.0;
    grid->selected = NULL;
}

/* ── 纯函数 ────────────────────────────────────────────────────── */

gint
cal_calendar_grid_first_cell_offset (gint year, gint month, gint week_start)
{
    GDate *date = g_date_new_dmy (1, (GDateMonth) month, (GDateYear) year);
    gint dow;       /* 0=周日..6=周六 */

    g_assert (g_date_valid (date));
    dow = (gint) g_date_get_weekday (date) % 7;     /* 周一=1..周日=7 → 0=周日..6=周六 */
    g_date_free (date);

    return (dow - week_start + 7) % 7;
}

void
cal_calendar_grid_cell_date (gint year, gint month, gint week_start,
                             gint index,
                             gint *out_year, gint *out_month, gint *out_day)
{
    GDate *date;
    gint offset = cal_calendar_grid_first_cell_offset (year, month, week_start);
    gint rel = index - offset;      /* 相对 1 日的天数（可为负=上月） */

    date = g_date_new_dmy (1, (GDateMonth) month, (GDateYear) year);
    if (rel < 0)
        g_date_subtract_days (date, (guint) (-rel));    /* 邻月日期（月初之前） */
    else
        g_date_add_days (date, (guint) rel);
    if (out_year != NULL)
        *out_year = (gint) g_date_get_year (date);
    if (out_month != NULL)
        *out_month = (gint) g_date_get_month (date);
    if (out_day != NULL)
        *out_day = (gint) g_date_get_day (date);
    g_date_free (date);
}

/* ── 内部：类别推导与单元格 ─────────────────────────────────────── */

/* 每格日期类别（rest 命中优先于周末判定；调休班按"班"处理） */
static CalDayCategory
cell_category (CalCalendarGrid *grid, gint y, gint m, gint d)
{
    CalFestivalData *data = cal_festival_data_get_default ();
    GDateTime *day = g_date_time_new_local (y, m, d, 12, 0, 0);
    GPtrArray *hits = cal_festival_data_get_hits (data, day, NULL);
    CalDayCategory cat;
    guint i;

    if (hits->len == 0)
        cat = CAL_DAYCAT_NORMAL;
    else
    {
        cat = CAL_DAYCAT_NORMAL;
        for (i = 0; i < hits->len; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);

            if (item->rest == 1)
            {
                cat = CAL_DAYCAT_REST;
                break;
            }
            if (item->rest == 0)
                cat = CAL_DAYCAT_WORK;
        }
    }
    g_ptr_array_unref (hits);
    g_date_time_unref (day);

    if (cat == CAL_DAYCAT_NORMAL)
    {
        GDateTime *dt = g_date_time_new_local (y, m, d, 12, 0, 0);
        gint dow = g_date_time_get_day_of_week (dt) % 7;    /* 0=周日..6=周六 */

        g_date_time_unref (dt);
        if (dow == 0 || dow == 6)
            cat = CAL_DAYCAT_WEEKEND;
    }
    (void) grid;
    return cat;
}

/* 副行文本：traditional feature 的源链解析（custom → 类别按序 → 兜底） */
static gchar *
cell_sub_text (CalCalendarGrid *grid, gint y, gint m, gint d)
{
    const CalFeature * const *features;
    gsize n, i;
    GDateTime *day = g_date_time_new_local (y, m, d, 12, 0, 0);
    gchar *text = NULL;

    features = cal_features_get_all (&n);
    for (i = 0; i < n; i++)
    {
        if (features[i]->get_day_text != NULL
            && g_strcmp0 (features[i]->id, "traditional") == 0)
        {
            text = features[i]->get_day_text (grid->store, day);
            break;
        }
    }
    g_date_time_unref (day);
    return text;
}

static void
apply_cell_style (GtkWidget *day_label, GtkWidget *cell_box,
                  gboolean adjacent, CalDayCategory cat,
                  gboolean is_today, gboolean is_selected)
{
    GtkStyleContext *ctx;

    /* CSS 类（样式表见 ensure_grid_css）：类别→类名映射即"类别→颜色"
     * 映射表，后期扩展只加类不加逻辑 */
    ctx = gtk_widget_get_style_context (cell_box);
    if (adjacent)
        gtk_style_context_add_class (ctx, "cal-dim");
    if (is_today)
        gtk_style_context_add_class (ctx, "cal-today");
    if (is_selected)
        gtk_style_context_add_class (ctx, "cal-selected");

    ctx = gtk_widget_get_style_context (day_label);
    switch (cat)
    {
        case CAL_DAYCAT_WEEKEND:
        case CAL_DAYCAT_REST:
            /* 周末红字；法定休（含周末）同为红。调休班（WORK）不做红——
             * 避免周末红字"班"（design.md §3.14） */
            gtk_style_context_add_class (ctx, "cal-weekend");
            break;
        default:
            break;
    }
}

static const gchar grid_css[] =
    /* 弹窗边框线：同色背景下可辨窗口分界（主题自适应） */
    "#calendar-popup { border: 1px solid @borders; }\n"
    /* 颜色随面板/系统主题自动变换：文字与背景用主题默认 fg/bg（未写即继承），
     * 高亮用主题符号色，周末红用主题 error 红——均为符号色，亮/暗主题各自取值，
     * 无任何硬编码 RGB（design.md §3.14 类别→颜色映射） */
    ".cal-dim { opacity: 0.45; }\n"
    ".cal-day-num.cal-weekend { color: @error_color; }\n"
    ".cal-today { background: alpha(@theme_selected_bg_color, 0.25); }\n"
    ".cal-selected { background: alpha(@theme_selected_bg_color, 0.45); }\n"
    ".cal-sub { font-size: 80%; opacity: 0.8; }\n"
    ".cal-header { font-weight: bold; opacity: 0.75; }\n"
    /* 弹窗内全部直角（2026-11-07 用户要求；Yaru 等主题按钮默认圆角） */
    "#calendar-popup button, #calendar-popup combobox { border-radius: 0; }\n"
    "#calendar-popup popover, popover { border-radius: 0; }\n";

static void
ensure_grid_css (void)
{
    static gboolean done = FALSE;
    GtkCssProvider *provider;
    GdkScreen *screen;

    if (done)
        return;
    done = TRUE;

    provider = gtk_css_provider_new ();
    gtk_css_provider_load_from_data (provider, grid_css, -1, NULL);
    screen = gdk_screen_get_default ();
    gtk_style_context_add_provider_for_screen (
        screen, GTK_STYLE_PROVIDER (provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref (provider);
}

/* ── 内部：网格重建 ─────────────────────────────────────────────── */

static void
update_month_label (CalCalendarGrid *grid)
{
    GDateTime *month = g_date_time_new_local (grid->shown_year,
                                              grid->shown_month, 1, 12, 0, 0);
    const gchar *fmt = (grid->store != NULL)
        ? cal_settings_store_get_month_label_format (grid->store) : NULL;
    gchar *text;

    /* 空 = locale 默认 "%B %Y"（zh_CN 显示"十一月 2026"） */
    text = g_date_time_format (month, (fmt != NULL && *fmt != '\0')
                                         ? fmt : "%B %Y");

    gtk_label_set_text (GTK_LABEL (grid->label_month), text);
    g_free (text);
    g_date_time_unref (month);
}

/* 年月标签格式变更 → 仅刷新标签（2026-11-07 设置项，批次 K） */
static void
cal_calendar_grid_on_month_format_changed (GObject *store,
                                           GParamSpec *pspec,
                                           CalCalendarGrid *grid)
{
    (void) store;
    (void) pspec;
    update_month_label (grid);
}

static void
rebuild_grid (CalCalendarGrid *grid)
{
    GList *children, *iter;
    gint col;

    /* 清空既有表头与格 */
    children = gtk_container_get_children (GTK_CONTAINER (grid->grid));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (grid->grid), GTK_WIDGET (iter->data));
    g_list_free (children);

    /* 星期表头：取 locale %a（design.md §3.13，不硬编码） */
    for (col = 0; col < 7; col++)
    {
        /* 2026-01-18 是周日：按周起始取 7 个连续星期名 */
        GDate *date = g_date_new_dmy (18, G_DATE_JANUARY, 2026);
        gchar buf[64];
        GtkWidget *label;
        GtkStyleContext *ctx;

        g_date_add_days (date, (col + grid->week_start) % 7);
        g_date_strftime (buf, sizeof (buf), "%a", date);
        g_date_free (date);

        label = gtk_label_new (buf);
        ctx = gtk_widget_get_style_context (label);
        gtk_style_context_add_class (ctx, "cal-header");
        gtk_grid_attach (GTK_GRID (grid->grid), label, col, 0, 1, 1);
    }

    /* 42 格 */
    for (col = 0; col < 42; col++)
    {
        gint y, m, d;
        GtkWidget *cell_event, *cell_box, *day_label, *sub_label;
        gboolean adjacent, is_today = FALSE, is_selected = FALSE;
        CalDayCategory cat;
        gchar day_buf[8];
        GtkStyleContext *ctx;

        cal_calendar_grid_cell_date (grid->shown_year, grid->shown_month,
                                     grid->week_start, col, &y, &m, &d);
        adjacent = (m != grid->shown_month);
        cat = cell_category (grid, y, m, d);

        /* 格容器 = GtkEventBox：普通 GtkBox 无自有窗口收不到点击/滚轮
         * （指针落在格子上事件不会到达内层 GtkGrid）；内层 cell_box 保持
         * 无窗口，承载 CSS 类（cal-dim 等在无窗口件上按合成绘制） */
        cell_event = gtk_event_box_new ();
        gtk_widget_add_events (cell_event,
                               GDK_BUTTON_PRESS_MASK | GDK_SCROLL_MASK);
        gtk_widget_set_hexpand (cell_event, TRUE);
        gtk_widget_set_vexpand (cell_event, TRUE);

        cell_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add (GTK_CONTAINER (cell_event), cell_box);

        g_snprintf (day_buf, sizeof (day_buf), "%d", d);
        day_label = gtk_label_new (day_buf);
        ctx = gtk_widget_get_style_context (day_label);
        gtk_style_context_add_class (ctx, "cal-day-num");

        sub_label = gtk_label_new (NULL);
        ctx = gtk_widget_get_style_context (sub_label);
        gtk_style_context_add_class (ctx, "cal-sub");
        {
            gchar *sub = cell_sub_text (grid, y, m, d);

            gtk_label_set_text (GTK_LABEL (sub_label),
                                sub != NULL ? sub : "");
            g_free (sub);
        }
        gtk_label_set_ellipsize (GTK_LABEL (sub_label), PANGO_ELLIPSIZE_END);

        gtk_box_pack_start (GTK_BOX (cell_box), day_label, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (cell_box), sub_label, FALSE, FALSE, 0);

        if (grid->selected != NULL)
        {
            gint sy = g_date_time_get_year (grid->selected);
            gint sm = g_date_time_get_month (grid->selected);
            gint sd = g_date_time_get_day_of_month (grid->selected);

            is_selected = (sy == y && sm == m && sd == d);
        }
        {
            GDateTime *now = g_date_time_new_now_local ();

            is_today = (g_date_time_get_year (now) == y
                        && g_date_time_get_month (now) == m
                        && g_date_time_get_day_of_month (now) == d);
            g_date_time_unref (now);
        }

        apply_cell_style (day_label, cell_box, adjacent, cat,
                          is_today, is_selected);

        /* 每格 tooltip（2026-11-07 规格）：公历行 + 传统历法行（如适用）
         * + 命中节日（每条一行） */
        {
            GDateTime *day = g_date_time_new_local (y, m, d, 12, 0, 0);
            gchar *tip = cal_traditional_build_tooltip_text (grid->store, day);

            gtk_widget_set_tooltip_text (cell_event, tip);
            g_free (tip);
            g_date_time_unref (day);
        }

        /* 点击格 → 选中（含邻月，选中后跳转该月）；滚轮翻月 */
        g_object_set_data (G_OBJECT (cell_event), "cal-y",
                           GINT_TO_POINTER (y));
        g_object_set_data (G_OBJECT (cell_event), "cal-m",
                           GINT_TO_POINTER (m));
        g_object_set_data (G_OBJECT (cell_event), "cal-d",
                           GINT_TO_POINTER (d));
        g_signal_connect (G_OBJECT (cell_event), "button-press-event",
                          G_CALLBACK (cal_calendar_grid_on_cell_pressed),
                          grid);
        g_signal_connect (G_OBJECT (cell_event), "scroll-event",
                          G_CALLBACK (cal_calendar_grid_on_scroll), grid);

        gtk_grid_attach (GTK_GRID (grid->grid), cell_event,
                         col % 7, 1 + (col / 7), 1, 1);
    }

    gtk_widget_show_all (grid->grid);
    update_month_label (grid);
}

/* ── 交互回调 ───────────────────────────────────────────────────── */

static gboolean
cal_calendar_grid_on_cell_pressed (GtkWidget      *cell_box,
                                   GdkEventButton *event,
                                   CalCalendarGrid *grid)
{
    gint y, m, d;
    GDateTime *day;

    if (event->button != 1)
        return FALSE;

    y = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (cell_box), "cal-y"));
    m = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (cell_box), "cal-m"));
    d = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (cell_box), "cal-d"));

    day = g_date_time_new_local (y, m, d, 12, 0, 0);
    cal_calendar_grid_set_selected (grid, day);
    g_date_time_unref (day);
    return TRUE;
}

static gboolean
cal_calendar_grid_on_scroll (GtkWidget      *widget,
                             GdkEventScroll *event,
                             CalCalendarGrid *grid)
{
    (void) widget;

    /* 真实滚轮（X11 离散）与触摸板（SMOOTH 增量）都支持；增量满 1 翻一月 */
    if (event->direction == GDK_SCROLL_UP)
        cal_calendar_grid_flip_month (grid, -1);
    else if (event->direction == GDK_SCROLL_DOWN)
        cal_calendar_grid_flip_month (grid, +1);
    else if (event->direction == GDK_SCROLL_SMOOTH)
    {
        grid->scroll_accum += event->delta_y;
        while (grid->scroll_accum >= 1.0)
        {
            cal_calendar_grid_flip_month (grid, +1);
            grid->scroll_accum -= 1.0;
        }
        while (grid->scroll_accum <= -1.0)
        {
            cal_calendar_grid_flip_month (grid, -1);
            grid->scroll_accum += 1.0;
        }
    }
    return TRUE;
}

/* "今日"：切回当前月并选中当天（已选中当天时为无动作，无闪烁） */
static void
cal_calendar_grid_on_today_clicked (GtkButton *button, CalCalendarGrid *grid)
{
    (void) button;
    cal_calendar_grid_select_today (grid);
}

static void
cal_calendar_grid_on_nav_prev (GtkButton *button, CalCalendarGrid *grid)
{
    (void) button;
    cal_calendar_grid_flip_month (grid, -1);
}

static void
cal_calendar_grid_on_nav_next (GtkButton *button, CalCalendarGrid *grid)
{
    (void) button;
    cal_calendar_grid_flip_month (grid, +1);
}

/* 年月选择器：确定 → 切换显示年月；取消/关闭 → 原样 */
static void
cal_calendar_grid_on_picker_ok (GtkButton *button, CalCalendarGrid *grid)
{
    GtkTreeSelection *sel;
    GtkTreeModel *model;
    GtkTreeIter iter;
    gint year = -1, month = -1;

    (void) button;

    sel = gtk_tree_view_get_selection (GTK_TREE_VIEW (grid->year_view));
    if (gtk_tree_selection_get_selected (sel, &model, &iter))
        gtk_tree_model_get (model, &iter, 0, &year, -1);

    sel = gtk_tree_view_get_selection (GTK_TREE_VIEW (grid->month_view));
    if (gtk_tree_selection_get_selected (sel, &model, &iter))
        gtk_tree_model_get (model, &iter, 0, &month, -1);

    if (year >= 0 && month >= 0)
    {
        grid->shown_year = year;
        grid->shown_month = month;
        rebuild_grid (grid);
    }
    cal_calendar_grid_close_picker (grid);
}

static void
cal_calendar_grid_on_picker_cancel (GtkButton *button, CalCalendarGrid *grid)
{
    (void) button;
    cal_calendar_grid_close_picker (grid);
}

static void
cal_calendar_grid_on_month_clicked (GtkEventBox *box, GdkEventButton *event,
                                    CalCalendarGrid *grid)
{
    gchar buf[8];
    gint i;

    (void) box;

    if (event->button != 1)
        return;

    /* 打开前重置为当前显示年月 */
    /* 年/月列表数据（每次打开重建，选中当前值） */
    gtk_list_store_clear (grid->year_store);
    gtk_list_store_clear (grid->month_store);
    for (i = 0; i <= 2100 - 1900; i++)
    {
        GtkTreeIter it;

        g_snprintf (buf, sizeof (buf), "%d", 1900 + i);
        gtk_list_store_append (grid->year_store, &it);
        gtk_list_store_set (grid->year_store, &it, 0, 1900 + i, 1, buf, -1);
    }
    for (i = 0; i < 12; i++)
    {
        GtkTreeIter it;

        g_snprintf (buf, sizeof (buf), "%02d", i + 1);
        gtk_list_store_append (grid->month_store, &it);
        gtk_list_store_set (grid->month_store, &it, 0, i + 1, 1, buf, -1);
    }
    {
        GtkTreePath *ypath = gtk_tree_path_new_from_indices (
            grid->shown_year - 1900, -1);
        GtkTreePath *mpath = gtk_tree_path_new_from_indices (
            grid->shown_month - 1, -1);
        GtkTreeSelection *sel;

        sel = gtk_tree_view_get_selection (GTK_TREE_VIEW (grid->year_view));
        gtk_tree_selection_select_path (sel, ypath);
        sel = gtk_tree_view_get_selection (GTK_TREE_VIEW (grid->month_view));
        gtk_tree_selection_select_path (sel, mpath);

        /* 当前值居中（视口约 9 行：上 4 + 当前 + 下 4） */
        gtk_tree_view_scroll_to_cell (GTK_TREE_VIEW (grid->year_view),
                                      ypath, NULL, TRUE, 0.5, 0.0);
        gtk_tree_view_scroll_to_cell (GTK_TREE_VIEW (grid->month_view),
                                      mpath, NULL, TRUE, 0.5, 0.0);
        gtk_tree_path_free (ypath);
        gtk_tree_path_free (mpath);
    }

    gtk_revealer_set_reveal_child (GTK_REVEALER (grid->picker_revealer), TRUE);
}

static void
cal_calendar_grid_on_week_start_changed (GObject *store, GParamSpec *pspec,
                                         CalCalendarGrid *grid)
{
    (void) pspec;
    cal_calendar_grid_set_week_start (
        grid, cal_settings_store_get_week_start (CAL_SETTINGS_STORE (store)));
}

/* 传统历法/副行优先级变更 → 副行文本立即重建（弹窗打开中即时生效，
 * 2026-11-07 用户反馈，同 week-start 模式） */
static void
cal_calendar_grid_on_sources_changed (GObject *store, GParamSpec *pspec,
                                      CalCalendarGrid *grid)
{
    (void) store;
    (void) pspec;
    if (gtk_widget_get_realized (GTK_WIDGET (grid)))
        rebuild_grid (grid);
}

static void
cal_calendar_grid_on_data_reloaded (CalFestivalData *data, CalCalendarGrid *grid)
{
    (void) data;
    rebuild_grid (grid);
}

/* ── 构造 ───────────────────────────────────────────────────────── */

GtkWidget *
cal_calendar_grid_new (CalSettingsStore *store)
{
    CalCalendarGrid *grid = g_object_new (CAL_TYPE_CALENDAR_GRID, NULL);
    GtkWidget *nav, *prev_btn, *next_btn, *month_event;
    GDateTime *now;

    ensure_grid_css ();

    grid->store = (store != NULL) ? g_object_ref (store) : NULL;

    /* 顶部导航：< 年月 > 靠左，"今日"靠右（2026-11-07 用户方案）：
     * 点击今日 = 切回当前月并选中当天 */
    nav = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_set_homogeneous (GTK_BOX (nav), FALSE);

    /* 2026-11-07 用户反馈：‹› 字形过小，换普通字号实心三角 */
    prev_btn = gtk_button_new_with_label ("◀");
    next_btn = gtk_button_new_with_label ("▶");
    month_event = gtk_event_box_new ();
    grid->label_month = gtk_label_new (NULL);
    gtk_widget_set_hexpand (grid->label_month, TRUE);
    gtk_container_add (GTK_CONTAINER (month_event), grid->label_month);
    gtk_widget_add_events (month_event, GDK_BUTTON_PRESS_MASK);

    gtk_box_pack_start (GTK_BOX (nav), prev_btn, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (nav), month_event, TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (nav), next_btn, FALSE, FALSE, 0);
    {
        GtkWidget *today_btn = gtk_button_new_with_label (_ ("Today"));

        gtk_box_pack_start (GTK_BOX (nav), today_btn, FALSE, FALSE, 0);
        g_signal_connect (G_OBJECT (today_btn), "clicked",
                          G_CALLBACK (cal_calendar_grid_on_today_clicked),
                          grid);
    }
    gtk_box_pack_start (GTK_BOX (grid), nav, FALSE, FALSE, 2);

    /* 年月选择器（2026-11-07 起为弹窗内嵌 Revealer：popover 的 widget
     * grab 会与弹窗 seat grab/设置对话框互相干扰，内嵌后无独立窗口） */
    {
        GtkWidget *picker_box, *btn_ok, *btn_cancel;

        /* 年/月列表（GtkTreeView：视口约 9 行，打开时当前值居中滚动） */
        {
            GtkListStore *stores[2];
            GtkWidget **views[2] = { &grid->year_view, &grid->month_view };
            const gchar *titles[2] = { NULL, NULL };
            GtkWidget *scrolls[2];
            guint k;

            grid->year_store = gtk_list_store_new (2, G_TYPE_INT,
                                                   G_TYPE_STRING);
            grid->month_store = gtk_list_store_new (2, G_TYPE_INT,
                                                    G_TYPE_STRING);
            stores[0] = grid->year_store;
            stores[1] = grid->month_store;

            for (k = 0; k < 2; k++)
            {
                GtkWidget *view, *scroll;
                GtkCellRenderer *cell;
                GtkTreeViewColumn *col;

                views[0][0] = view = gtk_tree_view_new_with_model (
                    GTK_TREE_MODEL (stores[k]));
                gtk_tree_view_set_headers_visible (GTK_TREE_VIEW (view),
                                                   FALSE);
                cell = gtk_cell_renderer_text_new ();
                g_object_set (cell, "xalign", 0.5, NULL);
                col = gtk_tree_view_column_new_with_attributes (titles[k],
                                                                cell,
                                                                "text", 1,
                                                                NULL);
                gtk_tree_view_append_column (GTK_TREE_VIEW (view), col);

                scroll = gtk_scrolled_window_new (NULL, NULL);
                gtk_scrolled_window_set_policy (
                    GTK_SCROLLED_WINDOW (scroll),
                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
                gtk_container_add (GTK_CONTAINER (scroll), view);
                /* 视口约 9 行（行高随主题，约 27px × 9） */
                gtk_widget_set_size_request (scroll, k == 0 ? 100 : 80, 245);
                scrolls[k] = scroll;
            }

            picker_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
            {
                GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

                gtk_box_pack_start (GTK_BOX (row), scrolls[0], TRUE, TRUE, 0);
                gtk_box_pack_start (GTK_BOX (row), scrolls[1], TRUE, TRUE, 0);
                gtk_box_pack_start (GTK_BOX (picker_box), row, FALSE, FALSE, 0);
            }
        }

        btn_ok = gtk_button_new_with_label (_ ("OK"));
        btn_cancel = gtk_button_new_with_label (_ ("Cancel"));

        {
            GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

            gtk_box_pack_start (GTK_BOX (row), btn_ok, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (row), btn_cancel, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (picker_box), row, FALSE, FALSE, 0);
        }
        {
            GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

            gtk_box_pack_start (GTK_BOX (row), btn_ok, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (row), btn_cancel, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (picker_box), row, FALSE, FALSE, 0);
        }
        gtk_widget_show_all (picker_box);

        grid->picker_revealer = gtk_revealer_new ();
        gtk_revealer_set_transition_type (GTK_REVEALER (grid->picker_revealer),
                                          GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
        gtk_revealer_set_transition_duration (GTK_REVEALER (grid->picker_revealer),
                                              150);
        gtk_container_add (GTK_CONTAINER (grid->picker_revealer), picker_box);
        gtk_box_pack_start (GTK_BOX (grid), grid->picker_revealer,
                            FALSE, FALSE, 0);

        g_signal_connect (G_OBJECT (btn_ok), "clicked",
                          G_CALLBACK (cal_calendar_grid_on_picker_ok), grid);
        g_signal_connect (G_OBJECT (btn_cancel), "clicked",
                          G_CALLBACK (cal_calendar_grid_on_picker_cancel), grid);
    }

    /* 表头 + 42 格 */
    grid->grid = gtk_grid_new ();
    gtk_grid_set_column_homogeneous (GTK_GRID (grid->grid), TRUE);
    gtk_grid_set_row_homogeneous (GTK_GRID (grid->grid), TRUE);
    gtk_widget_add_events (grid->grid, GDK_SCROLL_MASK);
    gtk_box_pack_start (GTK_BOX (grid), grid->grid, TRUE, TRUE, 2);

    g_signal_connect (G_OBJECT (prev_btn), "clicked",
                      G_CALLBACK (cal_calendar_grid_on_nav_prev), grid);
    g_signal_connect (G_OBJECT (next_btn), "clicked",
                      G_CALLBACK (cal_calendar_grid_on_nav_next), grid);
    g_signal_connect (G_OBJECT (month_event), "button-press-event",
                      G_CALLBACK (cal_calendar_grid_on_month_clicked), grid);
    g_signal_connect (G_OBJECT (grid->grid), "scroll-event",
                      G_CALLBACK (cal_calendar_grid_on_scroll), grid);
    /* 兜底：指针落在导航条（EventBox）等格内区域之外时也能翻月；
     * 格上处理器返回 TRUE 阻止传播，不会重复翻月 */
    g_signal_connect (G_OBJECT (grid), "scroll-event",
                      G_CALLBACK (cal_calendar_grid_on_scroll), grid);

    /* 数据热重载 → 网格重绘 */
    g_signal_connect_object (cal_festival_data_get_default (),
                             CAL_FESTIVAL_DATA_SIGNAL_RELOADED,
                             G_CALLBACK (cal_calendar_grid_on_data_reloaded),
                             grid, 0);

    /* week-start 设置变化（打开中的弹窗即时重建网格，design.md §3.17） */
    if (store != NULL)
    {
        grid->week_start = cal_settings_store_get_week_start (store);
        g_signal_connect_object (G_OBJECT (store), "notify::week-start",
                                 G_CALLBACK (cal_calendar_grid_on_week_start_changed),
                                 grid, 0);
        /* 历法切换/节日启用停用排序 → 副行立即重建（2026-11-07 反馈） */
        g_signal_connect_object (G_OBJECT (store), "notify::traditional-calendar",
                                 G_CALLBACK (cal_calendar_grid_on_sources_changed),
                                 grid, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::day-text-priority",
                                 G_CALLBACK (cal_calendar_grid_on_sources_changed),
                                 grid, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::month-label-format",
                                 G_CALLBACK (cal_calendar_grid_on_month_format_changed),
                                 grid, 0);
    }

    /* 初始：显示今天所在月并构建 */
    now = g_date_time_new_now_local ();
    grid->shown_year = g_date_time_get_year (now);
    grid->shown_month = g_date_time_get_month (now);
    g_date_time_unref (now);
    rebuild_grid (grid);

    return GTK_WIDGET (grid);
}

/* ── 公开 API ───────────────────────────────────────────────────── */

void
cal_calendar_grid_set_week_start (CalCalendarGrid *grid, gint week_start)
{
    g_return_if_fail (CAL_IS_CALENDAR_GRID (grid));
    g_return_if_fail (week_start >= 0 && week_start <= 6);

    if (grid->week_start == week_start)
        return;
    grid->week_start = week_start;
    if (gtk_widget_get_realized (GTK_WIDGET (grid)))
        rebuild_grid (grid);
}

/* 外部触发的全量重绘（当前选中日不变，重取副行/类别） */
void
cal_calendar_grid_refresh (CalCalendarGrid *grid)
{
    g_return_if_fail (CAL_IS_CALENDAR_GRID (grid));
    if (gtk_widget_get_realized (GTK_WIDGET (grid)))
        rebuild_grid (grid);
}

void
cal_calendar_grid_close_picker (CalCalendarGrid *grid)
{
    g_return_if_fail (CAL_IS_CALENDAR_GRID (grid));
    gtk_revealer_set_reveal_child (GTK_REVEALER (grid->picker_revealer),
                                   FALSE);
}

/* 年月选择器当前是否展开 */
gboolean
cal_calendar_grid_picker_visible (CalCalendarGrid *grid)
{
    g_return_val_if_fail (CAL_IS_CALENDAR_GRID (grid), FALSE);
    return gtk_revealer_get_reveal_child (GTK_REVEALER (grid->picker_revealer));
}

GDateTime *
cal_calendar_grid_get_selected (CalCalendarGrid *grid)
{
    g_return_val_if_fail (CAL_IS_CALENDAR_GRID (grid), NULL);
    return grid->selected;
}

void
cal_calendar_grid_set_selected (CalCalendarGrid *grid, GDateTime *day)
{
    g_return_if_fail (CAL_IS_CALENDAR_GRID (grid));
    g_return_if_fail (day != NULL);

    if (grid->selected != NULL && g_date_time_equal (grid->selected, day))
        return;

    if (grid->selected != NULL)
        g_date_time_unref (grid->selected);
    grid->selected = g_date_time_ref (day);

    grid->shown_year = g_date_time_get_year (day);
    grid->shown_month = g_date_time_get_month (day);
    if (gtk_widget_get_realized (GTK_WIDGET (grid)))
        rebuild_grid (grid);

    g_signal_emit (grid, grid_signals[SIGNAL_DAY_SELECTED], 0, grid->selected);
}

void
cal_calendar_grid_select_today (CalCalendarGrid *grid)
{
    GDateTime *now = g_date_time_new_now_local ();

    cal_calendar_grid_set_selected (grid, now);
    g_date_time_unref (now);
}

void
cal_calendar_grid_flip_month (CalCalendarGrid *grid, gint delta)
{
    gint y, m;

    g_return_if_fail (CAL_IS_CALENDAR_GRID (grid));

    y = grid->shown_year;
    m = grid->shown_month + delta;
    if (m < 1)
    {
        m = 12;
        y--;
    }
    else if (m > 12)
    {
        m = 1;
        y++;
    }
    if (y < 1900 || y > 2100)
        return;     /* 网格显示范围与农历表一致 */

    grid->shown_year = y;
    grid->shown_month = m;
    if (gtk_widget_get_realized (GTK_WIDGET (grid)))
        rebuild_grid (grid);
}

/* month-grid 模块（弹窗模块框架注册用，design.md §3.8） */

static GtkWidget *
month_grid_module_create (CalSettingsStore *store)
{
    return cal_calendar_grid_new (store);
}

static void
month_grid_module_update (CalSettingsStore *store, GtkWidget *widget,
                          GDateTime *selected)
{
    (void) store;
    cal_calendar_grid_set_selected (CAL_CALENDAR_GRID (widget), selected);
}

static const CalPopupModule month_grid_module =
{
    "month-grid",
    N_ ("Month grid"),          /* 设置"日历布局"列表显示名（弹窗不渲染标题） */
    "left", 0,
    month_grid_module_create,
    month_grid_module_update,
};

const CalPopupModule *
cal_month_grid_module (void)
{
    return &month_grid_module;
}
