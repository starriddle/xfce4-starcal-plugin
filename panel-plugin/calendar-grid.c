/* SPDX-License-Identifier: GPL-2.0-or-later */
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
    GtkWidget *popover;             /* 年月选择器 */
    GtkWidget *picker_year;         /* 年份输入框（GtkSpinButton） */
    GtkWidget *picker_month;        /* 月份输入框（GtkSpinButton） */
    GtkWidget *grid;                /* 7 列 GtkGrid：表头 + 42 格 */
    GtkWidget *tooltip_label;       /* 单元格 tooltip 共享自定义标签（阶段 10
                                     * C-8：tooltip 独立窗口不继承
                                     * #calendar-popup CSS，弹窗字体经 Pango
                                     * 属性挂此标签；panel-button 同款形态） */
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
    if (grid->tooltip_label != NULL)
    {
        gtk_widget_destroy (grid->tooltip_label);   /* ref_sink 持有 */
        grid->tooltip_label = NULL;
    }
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

    /* 纪年上下界的边界月无可表示日期（公元 1 年 1 月之前——无公元 0
     * 年；公元 9999 年 12 月之后——公元 10000 年越出 GDateTime），直接
     * 置零交由装配守卫留空（空格不装配 + 周次列同判据），不走 GDate：
     * 下界处 GDate 的 subtract_days 越界会静默保持原值不变（内部
     * g_return 拦截、不置无效），上界处 add_days 会算进公元 10000 年
     * （GDate 可表示但 GDateTime 不可），均不能依赖 */
    if ((year == 1 && month == 1 && rel < 0) ||
        (year == 9999 && month == 12 && rel > 30))
    {
        if (out_year != NULL)
            *out_year = 0;
        if (out_month != NULL)
            *out_month = 0;
        if (out_day != NULL)
            *out_day = 0;
        return;
    }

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
    /* 标题元素（年月标签/今日按钮）恒定 偏大一步 + 加粗（验收调整批次
     * F6 用户定夺：×1.2 类似星期标签，不随弹窗字体开关变化——相对值
     * 随基准自动缩放）；副行保持原 80%（验收调整批次 F7 用户定夺：
     * 83.33% 观感偏大，回退） */
    ".cal-title { font-size: 120%; font-weight: bold; }\n"
    ".cal-sub { font-size: 80%; opacity: 0.8; }\n"
    ".cal-header { font-weight: bold; opacity: 0.75; }\n"
    /* 弹窗内全部直角（2026-11-07 用户要求；Yaru 等主题按钮默认圆角） */
    "#calendar-popup button, #calendar-popup combobox,"
    "#calendar-popup spinbutton { border-radius: 0; }\n"
    "#calendar-popup separator { background-color: @borders; }\n"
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
    /* 有效格式 = 双态组装（验收调整批次 F3：默认 "%Y %B"；zh_CN 显示
     * "2026 十一月"） */
    const gchar *fmt = (grid->store != NULL)
        ? cal_settings_store_get_effective_month_label_format (grid->store)
        : cal_settings_store_get_default_month_label_format ();
    gchar *text;

    text = g_date_time_format (month, fmt);
    if (text == NULL)                   /* 非法自定义格式兜底 */
        text = g_date_time_format (month, "%B %Y");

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

/* ── 弹窗字体 → 单元格 tooltip（阶段 10 验收 C-8 修复）──────────────
 * 纯文本 tooltip（gtk_widget_set_tooltip_text）渲染在 GTK 的 tooltip
 * 独立窗口中——不是 #calendar-popup 后代，弹窗字体 CSS 作用不到。
 * 改共享自定义标签承载（gtk_tooltip_set_custom，panel-button tooltip
 * 同款形态）：弹窗字体经 Pango 属性应用；未启用 = 无属性 = 主题默认
 * （与 panel-font 的面板 tooltip 语义互不干扰）。 */

static void
cal_calendar_grid_apply_popup_font (CalCalendarGrid *grid)
{
    gboolean enabled = FALSE;
    gchar *font = NULL;
    PangoAttrList *attrs = pango_attr_list_new ();

    if (grid->store != NULL)
    {
        g_object_get (G_OBJECT (grid->store),
                      "popup-font-enabled", &enabled,
                      "popup-font", &font,
                      NULL);
    }
    if (enabled && font != NULL && *font != '\0')
    {
        PangoFontDescription *desc = pango_font_description_from_string (font);

        pango_attr_list_insert (attrs, pango_attr_font_desc_new (desc));
        pango_font_description_free (desc);
    }
    gtk_label_set_attributes (GTK_LABEL (grid->tooltip_label), attrs);
    pango_attr_list_unref (attrs);
    g_free (font);
}

/* store 字体变化 → tooltip 标签属性即时刷新 */
static void
cal_calendar_grid_on_popup_font_changed (GObject *store,
                                         GParamSpec *pspec,
                                         CalCalendarGrid *grid)
{
    (void) store;
    (void) pspec;
    cal_calendar_grid_apply_popup_font (grid);
}

/* 每格 query-tooltip：取格上缓存的文本写入共享标签 */
static gboolean
cal_calendar_grid_cell_query_tooltip (GtkWidget *widget, gint x, gint y,
                                      gboolean keyboard_mode,
                                      GtkTooltip *tooltip,
                                      CalCalendarGrid *grid)
{
    const gchar *text;

    (void) x;
    (void) y;
    (void) keyboard_mode;
    text = g_object_get_data (G_OBJECT (widget), "cal-tip");
    if (text == NULL || *text == '\0')
        return FALSE;
    gtk_label_set_text (GTK_LABEL (grid->tooltip_label), text);
    gtk_tooltip_set_custom (tooltip, grid->tooltip_label);
    return TRUE;
}

static void
rebuild_grid (CalCalendarGrid *grid)
{
    GList *children, *iter;
    gint col;
    /* 周次列（验收调整批次 F4）：启用时第 0 列为周次，日期列右移一列 */
    gboolean week_number = (grid->store != NULL)
        && cal_settings_store_get_week_number (grid->store);
    gint week_shift = week_number ? 1 : 0;

    /* 清空既有表头与格 */
    children = gtk_container_get_children (GTK_CONTAINER (grid->grid));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (grid->grid), GTK_WIDGET (iter->data));
    g_list_free (children);

    /* 星期表头：取 locale %a（design.md §3.13，不硬编码）。列宽语义：
     * column_homogeneous 已关，日期列靠表头/格 hexpand 均分扩展，周次列
     * 不扩展（自然宽度） */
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
        gtk_widget_set_hexpand (label, TRUE);
        ctx = gtk_widget_get_style_context (label);
        gtk_style_context_add_class (ctx, "cal-header");
        gtk_grid_attach (GTK_GRID (grid->grid), label, col + week_shift, 0, 1, 1);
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
        if (y < 1 || y > 9999)
        {
            /* 越出 GDateTime 范围的邻月格：空格不装配——公元 1 年 1 月
             * 的前导格 = 公元 0 年 12 月（纪年不存在，GDate 无效取值
             * y/m/d = 0）、公元 9999 年 12 月的后导格 = 公元 10000 年
             * 1 月（用户定夺留空）。装配格由此恒在 1-9999 内，下游
             * GDateTime 使用无需判空 */
            continue;
        }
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
         * + 命中节日（每条一行）。文本缓存格上、经共享自定义标签渲染
         * （弹窗字体随行，阶段 10 C-8） */
        {
            /* 每格 tooltip（2026-11-07 规格） */
            GDateTime *day = g_date_time_new_local (y, m, d, 12, 0, 0);
            gchar *tip = cal_traditional_build_tooltip_text (grid->store, day);

            g_object_set_data_full (G_OBJECT (cell_event), "cal-tip", tip,
                                    g_free);
            gtk_widget_set_has_tooltip (cell_event, TRUE);
            g_signal_connect (G_OBJECT (cell_event), "query-tooltip",
                              G_CALLBACK (cal_calendar_grid_cell_query_tooltip),
                              grid);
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
                         (col % 7) + week_shift, 1 + (col / 7), 1, 1);
    }

    /* 周次列（F4）：每行显示**该行周四**所属的 ISO 周序
     * （g_date_time_get_week_of_year；ISO 周以周四定年定周序，与"周起
     * 始"设置无关——行首日期在周起始≠周一时会横跨两个 ISO 周，按周四
     * 计算使整行编号一致）；灰色 = 复用邻月日期的 cal-dim 类；表头留空。
     * 行首格越出纪年下界（公元 1 年 1 月的前导格 = 公元 0 年 12 月，不
     * 存在）时逐格后移取首个有效日期——行内必有有效日期（月本体存在），
     * 其周四 ±3 天内必在本行；越出上界（公元 9999 年 12 月的行首/后续
     * 格 = 公元 10000 年）整行无有效日期 → 空占位 */
    if (week_number)
    {
        for (col = 0; col < 6; col++)
        {
            gint y, m, d;
            GDateTime *day = NULL;
            GtkWidget *label;
            gchar buf[16];
            gint cell;

            for (cell = col * 7;
                 cell < col * 7 + 7 && day == NULL; cell++)
            {
                cal_calendar_grid_cell_date (grid->shown_year,
                                             grid->shown_month,
                                             grid->week_start, cell,
                                             &y, &m, &d);
                if (y >= 1 && y <= 9999)
                    day = g_date_time_new_local (y, m, d, 12, 0, 0);
            }
            if (day == NULL)
            {
                /* 整行无有效日期（全部越出 GDateTime 范围）：空占位 */
                label = gtk_label_new (NULL);
                gtk_widget_set_valign (label, GTK_ALIGN_START);
                gtk_style_context_add_class (
                    gtk_widget_get_style_context (label), "cal-dim");
                gtk_grid_attach (GTK_GRID (grid->grid), label, 0, 1 + col, 1, 1);
                continue;
            }
            /* 前移至本行周四（ISO 周四=4；(4-dow+7)%7 保证只向前不回
             * 退——周日起始的行，首格周日按带符号平移会回退到上一周的
             * 周四，致本行与上一行同号；7 天跨度恰含一个周四，前移必落
             * 在本行中），周序按周四所属 ISO 周计 */
            {
                gint dow = g_date_time_get_day_of_week (day);
                GDateTime *thu = g_date_time_add_days (
                    day, (4 - dow + 7) % 7);

                g_snprintf (buf, sizeof (buf), "%d",
                            g_date_time_get_week_of_year (thu));
                g_date_time_unref (thu);
            }
            g_date_time_unref (day);

            label = gtk_label_new (buf);
            /* 顶对齐：与日期行（每格第一行）对齐——格为双行（日期+副行），
             * 周次默认在行高内垂直居中会落在两行之间 */
            gtk_widget_set_valign (label, GTK_ALIGN_START);
            gtk_style_context_add_class (
                gtk_widget_get_style_context (label), "cal-dim");
            gtk_grid_attach (GTK_GRID (grid->grid), label, 0, 1 + col, 1, 1);
        }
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

/* ── 年月选择器（2026-11-14 批次 A 改版：双 GtkSpinButton） ──────────
 * 手动输入 + 滚轮/箭头/键盘步进（控件原生），年份范围 = GDateTime 全
 * 功能范围 1-9999（2026-11-21 用户定夺放开——原 1900-2100 源于旧下拉
 * 框与农历表范围；农历按数据支持显示，非逻辑限制）。
 * 非法输入（非数字/非整数/越界）实时 error 红框 + 范围 tooltip；
 * 应用仅回车/确定且两框均合法，非法时确定无效（红框保留）；失焦/步进
 * 遇非法文本走原生回退（最近提交值）。语义定稿见 plan.md 阶段 7。 */

/* 年份范围 = GDateTime 全功能范围（1-9999）：范围内零降级——布局/周末
 * 色/节日/周次/选中/月标签全部可用；农历按数据支持 1900-2100（超范围
 * 既有优雅降级，非逻辑限制） */
#define PICKER_YEAR_MIN  1
#define PICKER_YEAR_MAX  9999
#define PICKER_MONTH_MIN 1
#define PICKER_MONTH_MAX 12

/* 输入校验：文本须为范围内的整数（"01" 合法 = 1；"1.5"/"abc"/越界非法）。
 * 随校验结果切换主题 error 红框与悬停范围 tooltip。返回值 = 是否合法 */
static gboolean
picker_text_valid (GtkSpinButton *spin, gint min, gint max)
{
    const gchar *text = gtk_entry_get_text (GTK_ENTRY (spin));
    GtkStyleContext *ctx = gtk_widget_get_style_context (GTK_WIDGET (spin));
    gchar *end = NULL;
    gdouble val;
    gboolean valid;

    val = g_strtod (text, &end);
    valid = (end != text && *end == '\0' &&
             val == (gdouble) (gint) val &&
             val >= (gdouble) min && val <= (gdouble) max);

    if (valid)
    {
        gtk_style_context_remove_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (GTK_WIDGET (spin), NULL);
    }
    else
    {
        gchar *tip = g_strdup_printf (_ ("Valid range: %d-%d"), min, max);

        gtk_style_context_add_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (GTK_WIDGET (spin), tip);
        g_free (tip);
    }
    return valid;
}

/* 任一输入框 "changed"：实时校验（只提示，不改文本） */
static void
cal_calendar_grid_on_picker_changed (GtkEditable *editable, gpointer user_data)
{
    CalCalendarGrid *grid = user_data;
    GtkSpinButton *spin = GTK_SPIN_BUTTON (editable);

    if (GTK_SPIN_BUTTON (grid->picker_year) == spin)
        picker_text_valid (spin, PICKER_YEAR_MIN, PICKER_YEAR_MAX);
    else
        picker_text_valid (spin, PICKER_MONTH_MIN, PICKER_MONTH_MAX);
}

/* 滚轮步进统一（批次 A2）：原生滚轮不提交文本——scroll 直接
 * real_spin（gtkspinbutton.c :1442-1458），从最近提交值步进，与其他
 * 步进源（箭头/键盘/失焦均先 update 提交）不一致。此处先 update 落盘
 * 当前文本再放行，滚轮即与键盘/箭头/失焦同语义 */
static gboolean
cal_calendar_grid_on_picker_scroll (GtkWidget *widget, GdkEventScroll *event,
                                    gpointer user_data)
{
    (void) event;
    (void) user_data;

    gtk_spin_button_update (GTK_SPIN_BUTTON (widget));
    return FALSE;                   /* 放行原生滚轮步进（提交后步进） */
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

/* 应用年月：两框文本均合法时提交并切换显示、关闭选择器。
 * 调用前须已通过校验（update 落盘不会回退） */
static void
picker_apply (CalCalendarGrid *grid)
{
    gtk_spin_button_update (GTK_SPIN_BUTTON (grid->picker_year));
    gtk_spin_button_update (GTK_SPIN_BUTTON (grid->picker_month));
    grid->shown_year =
        gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (grid->picker_year));
    grid->shown_month =
        gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (grid->picker_month));
    rebuild_grid (grid);
    gtk_popover_popdown (GTK_POPOVER (grid->popover));
}

/* 确定 = 应用（两框均合法才执行；任一非法时确定无效——不应用、不关闭，
 * 红框保留，用户修正或取消/Esc） */
static void
cal_calendar_grid_on_picker_ok (GtkButton *button, CalCalendarGrid *grid)
{
    gboolean valid;

    (void) button;
    valid = picker_text_valid (GTK_SPIN_BUTTON (grid->picker_year),
                               PICKER_YEAR_MIN, PICKER_YEAR_MAX) &&
            picker_text_valid (GTK_SPIN_BUTTON (grid->picker_month),
                               PICKER_MONTH_MIN, PICKER_MONTH_MAX);
    if (valid)
        picker_apply (grid);
}

static void
cal_calendar_grid_on_picker_cancel (GtkButton *button, CalCalendarGrid *grid)
{
    (void) button;
    gtk_popover_popdown (GTK_POPOVER (grid->popover));
}

/* 回车 = 确定（接管 activate，先于原生 update 运行）：任一框非法 →
 * 拦截，保留非法文本与红框（原生失焦式回退不发生）；合法 → 同确定按钮 */
static void
cal_calendar_grid_on_picker_activate (GtkEntry *entry, gpointer user_data)
{
    CalCalendarGrid *grid = user_data;
    gboolean valid;

    valid = picker_text_valid (GTK_SPIN_BUTTON (grid->picker_year),
                               PICKER_YEAR_MIN, PICKER_YEAR_MAX) &&
            picker_text_valid (GTK_SPIN_BUTTON (grid->picker_month),
                               PICKER_MONTH_MIN, PICKER_MONTH_MAX);
    if (valid)
        picker_apply (grid);
    /* 合法路径已自行 update 提交并关闭，非法路径保留现场：
     * 两种情况均阻止原生 activate（其 update） */
    g_signal_stop_emission_by_name (entry, "activate");
}

static void
cal_calendar_grid_on_month_clicked (GtkEventBox *box, GdkEventButton *event,
                                    CalCalendarGrid *grid)
{
    (void) box;

    if (event->button != 1)
        return;

    /* 打开前重置为当前显示年月并聚焦年份框（即点即输）；set_value 触发
     * changed 校验，红框/tooltip 自动复位 */
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (grid->picker_year),
                               grid->shown_year);
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (grid->picker_month),
                               grid->shown_month);
    gtk_widget_grab_focus (grid->picker_year);

    gtk_popover_popup (GTK_POPOVER (grid->popover));
}

static void
cal_calendar_grid_on_week_start_changed (GObject *store, GParamSpec *pspec,
                                         CalCalendarGrid *grid)
{
    (void) pspec;
    cal_calendar_grid_set_week_start (
        grid, cal_settings_store_get_week_start (CAL_SETTINGS_STORE (store)));
}

/* 周次列开关变化 → 网格重建（验收调整批次 F4） */
static void
cal_calendar_grid_on_week_number_changed (GObject *store, GParamSpec *pspec,
                                          CalCalendarGrid *grid)
{
    (void) store;
    (void) pspec;
    rebuild_grid (grid);
}

/* 传统历法/节日选择列表变更 → 副行文本立即重建（弹窗打开中即时生效，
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
    /* cal-title（F6）：恒定 120% + 加粗（静态 CSS，随基准自动缩放） */
    gtk_style_context_add_class (gtk_widget_get_style_context (grid->label_month),
                                 "cal-title");
    gtk_container_add (GTK_CONTAINER (month_event), grid->label_month);
    gtk_widget_add_events (month_event, GDK_BUTTON_PRESS_MASK);

    gtk_box_pack_start (GTK_BOX (nav), prev_btn, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (nav), month_event, TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (nav), next_btn, FALSE, FALSE, 0);
    {
        GtkWidget *today_btn = gtk_button_new_with_label (_ ("Today"));

        /* cal-title（F6）：恒定 120% + 加粗（同年月标签） */
        gtk_style_context_add_class (gtk_widget_get_style_context (today_btn),
                                     "cal-title");
        gtk_box_pack_start (GTK_BOX (nav), today_btn, FALSE, FALSE, 0);
        g_signal_connect (G_OBJECT (today_btn), "clicked",
                          G_CALLBACK (cal_calendar_grid_on_today_clicked),
                          grid);
    }
    gtk_box_pack_start (GTK_BOX (grid), nav, FALSE, FALSE, 2);

    /* 年月选择器（popover：双输入框 + 确定/取消；Esc 原生关闭。
     * 2026-11-14 批次 A 改版：GtkComboBoxText 下拉 → GtkSpinButton，
     * 语义与实现要点见文件内"年月选择器"段落注释） */
    {
        GtkWidget *picker_box, *btn_ok, *btn_cancel;

        grid->picker_year = gtk_spin_button_new_with_range (
            PICKER_YEAR_MIN, PICKER_YEAR_MAX, 1);
        gtk_spin_button_set_digits (GTK_SPIN_BUTTON (grid->picker_year), 0);
        gtk_entry_set_width_chars (GTK_ENTRY (grid->picker_year), 6);
        grid->picker_month = gtk_spin_button_new_with_range (
            PICKER_MONTH_MIN, PICKER_MONTH_MAX, 1);
        gtk_spin_button_set_digits (GTK_SPIN_BUTTON (grid->picker_month), 0);
        gtk_entry_set_width_chars (GTK_ENTRY (grid->picker_month), 4);
        btn_ok = gtk_button_new_with_label (_ ("OK"));
        btn_cancel = gtk_button_new_with_label (_ ("Cancel"));
        /* 按钮不取键盘焦点：点击确定/取消不让输入框失焦（失焦回退会抢先
         * 吞掉非法文本，破坏"非法时确定无效"语义） */
        gtk_widget_set_can_focus (btn_ok, FALSE);
        gtk_widget_set_can_focus (btn_cancel, FALSE);

        picker_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
        {
            GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

            gtk_box_pack_start (GTK_BOX (row), grid->picker_year, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (row), grid->picker_month, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (picker_box), row, FALSE, FALSE, 0);
        }
        {
            GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

            gtk_box_pack_start (GTK_BOX (row), btn_ok, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (row), btn_cancel, TRUE, TRUE, 0);
            gtk_box_pack_start (GTK_BOX (picker_box), row, FALSE, FALSE, 0);
        }
        gtk_widget_show_all (picker_box);

        grid->popover = gtk_popover_new (month_event);
        gtk_container_add (GTK_CONTAINER (grid->popover), picker_box);

        g_signal_connect (G_OBJECT (btn_ok), "clicked",
                          G_CALLBACK (cal_calendar_grid_on_picker_ok), grid);
        g_signal_connect (G_OBJECT (btn_cancel), "clicked",
                          G_CALLBACK (cal_calendar_grid_on_picker_cancel), grid);
        g_signal_connect (G_OBJECT (grid->picker_year), "changed",
                          G_CALLBACK (cal_calendar_grid_on_picker_changed),
                          grid);
        g_signal_connect (G_OBJECT (grid->picker_month), "changed",
                          G_CALLBACK (cal_calendar_grid_on_picker_changed),
                          grid);
        g_signal_connect (G_OBJECT (grid->picker_year), "activate",
                          G_CALLBACK (cal_calendar_grid_on_picker_activate),
                          grid);
        g_signal_connect (G_OBJECT (grid->picker_month), "activate",
                          G_CALLBACK (cal_calendar_grid_on_picker_activate),
                          grid);
        g_signal_connect (G_OBJECT (grid->picker_year), "scroll-event",
                          G_CALLBACK (cal_calendar_grid_on_picker_scroll),
                          NULL);
        g_signal_connect (G_OBJECT (grid->picker_month), "scroll-event",
                          G_CALLBACK (cal_calendar_grid_on_picker_scroll),
                          NULL);
    }

    /* 单元格 tooltip 共享自定义标签（阶段 10 C-8；弹窗字体经属性应用，
     * 未启用 = 主题默认） */
    grid->tooltip_label = gtk_label_new (NULL);
    g_object_ref_sink (grid->tooltip_label);
    gtk_label_set_line_wrap (GTK_LABEL (grid->tooltip_label), TRUE);
    gtk_label_set_max_width_chars (GTK_LABEL (grid->tooltip_label), 60);
    cal_calendar_grid_apply_popup_font (grid);

    /* 表头 + 42 格。列宽语义（F4 周次列）：homogeneous 关——日期列靠
     * 表头/格 hexpand 均分扩展，周次列自然宽度不扩展 */
    grid->grid = gtk_grid_new ();
    gtk_grid_set_column_homogeneous (GTK_GRID (grid->grid), FALSE);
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
        /* 周次列开关 → 网格重建（F4）；年月格式 mode 变化 → 仅刷新标签 */
        g_signal_connect_object (G_OBJECT (store), "notify::week-number",
                                 G_CALLBACK (cal_calendar_grid_on_week_number_changed),
                                 grid, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::month-label-format-mode",
                                 G_CALLBACK (cal_calendar_grid_on_month_format_changed),
                                 grid, 0);
        /* 历法切换/节日启用停用排序 → 副行立即重建（2026-11-07 反馈） */
        g_signal_connect_object (G_OBJECT (store), "notify::traditional-calendar",
                                 G_CALLBACK (cal_calendar_grid_on_sources_changed),
                                 grid, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::traditional-enabled",
                                 G_CALLBACK (cal_calendar_grid_on_sources_changed),
                                 grid, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::festival-categories",
                                 G_CALLBACK (cal_calendar_grid_on_sources_changed),
                                 grid, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::month-label-format",
                                 G_CALLBACK (cal_calendar_grid_on_month_format_changed),
                                 grid, 0);
        /* 弹窗字体变化 → 网格 tooltip 标签属性即时刷新（阶段 10 C-8） */
        g_signal_connect_object (G_OBJECT (store), "notify::popup-font",
                                 G_CALLBACK (cal_calendar_grid_on_popup_font_changed),
                                 grid, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::popup-font-enabled",
                                 G_CALLBACK (cal_calendar_grid_on_popup_font_changed),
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
cal_calendar_grid_popdown (CalCalendarGrid *grid)
{
    g_return_if_fail (CAL_IS_CALENDAR_GRID (grid));
    if (grid->popover != NULL &&
        gtk_widget_get_visible (grid->popover))
        gtk_popover_popdown (GTK_POPOVER (grid->popover));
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
    if (y < PICKER_YEAR_MIN || y > PICKER_YEAR_MAX)
        return;     /* 显示范围 = GDateTime 全功能范围（1-9999） */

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
    N_ ("Month calendar"),      /* 设置"日历布局"列表显示名（弹窗不渲染标题）；与月历板块标题同串（2026-11-20 用户定名统一） */
    "left", 0,
    month_grid_module_create,
    month_grid_module_update,
    NULL,                       /* 无显隐联动需求（修复批次 W 起的可选钩子） */
    TRUE,                       /* 常规模块：默认布局出现 */
};

const CalPopupModule *
cal_month_grid_module (void)
{
    return &month_grid_module;
}
