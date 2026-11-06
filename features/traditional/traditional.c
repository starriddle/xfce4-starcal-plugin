/*
 * features/traditional/traditional.c - 传统历法 feature 实现（design.md §3.6/§3.10）
 *
 * - traditional-detail：选中日的传统历法详情（当前 = 内置农历；批次 E 接入
 *   traditional-calendar 设置后按所选后端格式化）+ 命中节日时追加"· 节日名"。
 * - special-days（"节日信息"）：选中日全部命中逐行列出（类别标注），无命中
 *   显示"—"；custom 条目标注"自定义"。
 * - 网格副行文本：festival-data 源链解析（custom → 启用类别按优先级 →
 *   农历日名兜底）；批次 B 阶段优先级与兜底开关待批次 E 从 store 读取。
 * - 数据热重载：GFileMonitor → "reloaded" 信号 → 各模块即时刷新。
 */

#include "traditional.h"
#include "festival-data.h"
#include "chinese-lunar.h"
#include <glib/gi18n.h>

/* ── 模块状态 ─────────────────────────────────────────────────── */

typedef struct
{
    CalSettingsStore *store;    /* 批次 E 起读取 traditional-calendar/day-text-priority */
    GtkWidget *label;           /* traditional-detail：单行详情 */
    GtkWidget *lines;           /* special-days：逐行命中的 GtkBox */
    GDateTime *last_selected;   /* 最近一次选中日（热重载刷新用，NULL=今天） */
    gboolean   is_detail;       /* detail 模块或 special-days 模块 */
} TradModuleState;

static void
trad_module_state_free (gpointer user_data)
{
    TradModuleState *state = user_data;

    if (state->store != NULL)
        g_object_unref (state->store);
    if (state->last_selected != NULL)
        g_date_time_unref (state->last_selected);
    g_slice_free (TradModuleState, state);
}

void cal_traditional_module_update (CalSettingsStore *store,
                                    GtkWidget        *widget,
                                    GDateTime        *selected);
static TradModuleState *trad_module_get_state (GtkWidget *widget);

/* 数据热重载：以上次选中日（缺省今天）重渲染本模块 */
static void
on_data_reloaded (CalFestivalData *data, GtkWidget *widget)
{
    TradModuleState *state = trad_module_get_state (widget);
    GDateTime *selected;

    (void) data;
    if (state == NULL)
        return;

    selected = (state->last_selected != NULL)
        ? g_date_time_ref (state->last_selected)
        : g_date_time_new_now_local ();
    cal_traditional_module_update (state->store, widget, selected);
    g_date_time_unref (selected);
}

static TradModuleState *
trad_module_get_state (GtkWidget *widget)
{
    return g_object_get_data (G_OBJECT (widget), "cal-trad-state");
}

/* 数据热重载连接：widget 销毁自动断开 */

/* ── 文本构建 ─────────────────────────────────────────────────── */

static gchar *build_detail_text (CalSettingsStore *store, GDateTime *selected);

gchar *
cal_traditional_build_detail_text (CalSettingsStore *store, GDateTime *day)
{
    return build_detail_text (store, day);
}

static gchar *
build_detail_text (CalSettingsStore *store, GDateTime *selected)
{
    CalTradBackend *lunar = (CalTradBackend *) cal_trad_backend_lunar_zh ();
    CalFestivalData *data = cal_festival_data_get_default ();
    CalTradDate ld = { 0, };
    gchar *detail = NULL;
    GPtrArray *hits;
    gchar *text;

    (void) store;   /* 批次 E：按 store 的 traditional-calendar 选择后端 */

    if (lunar->convert (lunar, selected, &ld))
        detail = lunar->format_detail (lunar, &ld);
    else
        detail = g_strdup (_("Out of supported range (1900-2100)"));

    hits = cal_festival_data_get_hits (data, selected, NULL);
    if (hits->len > 0)
    {
        CalFestivalItem *first = g_ptr_array_index (hits, 0);
        gchar *joined = g_strconcat (detail, " · ", first->name, NULL);

        g_free (detail);
        detail = joined;
    }
    g_ptr_array_unref (hits);

    text = g_steal_pointer (&detail);
    return text;
}

static GtkWidget *
special_days_line_new (const gchar *text)
{
    GtkWidget *label = gtk_label_new (text);

    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (label), 0.0);
    gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
    return label;
}

static void
fill_special_days (GtkWidget *lines, GDateTime *selected)
{
    CalFestivalData *data = cal_festival_data_get_default ();
    GPtrArray *hits;
    GList *children, *iter;
    guint i;

    /* 清空旧行 */
    children = gtk_container_get_children (GTK_CONTAINER (lines));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (lines), GTK_WIDGET (iter->data));
    g_list_free (children);

    hits = cal_festival_data_get_hits (data, selected, NULL);
    if (hits->len == 0)
    {
        gtk_box_pack_start (GTK_BOX (lines), special_days_line_new ("—"),
                            FALSE, FALSE, 0);
    }
    else
    {
        for (i = 0; i < hits->len; i++)
        {
            CalFestivalItem *item = g_ptr_array_index (hits, i);
            gchar *text;
            const gchar *category;

            if (item->is_custom)
                category = _ ("Custom");
            else
            {
                /* 类别标注：数据文件的类型显示名（locale 已解析） */
                GPtrArray *cats = cal_festival_data_get_categories (data);
                guint j;

                category = item->type_id;
                for (j = 0; j < cats->len; j++)
                {
                    CalFestivalCategory *cat = g_ptr_array_index (cats, j);

                    if (g_strcmp0 (cat->type_id, item->type_id) == 0)
                    {
                        category = cat->display_name;
                        break;
                    }
                }
                g_ptr_array_unref (cats);
            }

            text = g_strconcat (category, " · ", item->name, NULL);
            gtk_box_pack_start (GTK_BOX (lines), special_days_line_new (text),
                                FALSE, FALSE, 0);
            g_free (text);
        }
    }
    g_ptr_array_unref (hits);

    gtk_widget_show_all (lines);
}

/* ── 模块 create / update ─────────────────────────────────────── */

static GtkWidget *
trad_module_create (CalSettingsStore *store, gboolean is_detail)
{
    TradModuleState *state;
    GtkWidget *widget;

    state = g_slice_new0 (TradModuleState);
    state->store = (store != NULL) ? g_object_ref (store) : NULL;
    state->is_detail = is_detail;

    if (is_detail)
    {
        state->label = gtk_label_new (NULL);
        gtk_widget_set_halign (state->label, GTK_ALIGN_START);
        gtk_label_set_xalign (GTK_LABEL (state->label), 0.0);
        gtk_label_set_line_wrap (GTK_LABEL (state->label), TRUE);
        widget = state->label;
    }
    else
    {
        state->lines = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
        widget = state->lines;
    }

    g_object_set_data_full (G_OBJECT (widget), "cal-trad-state", state,
                            trad_module_state_free);

    /* 数据热重载 → 本模块即时刷新（widget 销毁自动断开） */
    g_signal_connect_object (cal_festival_data_get_default (),
                             CAL_FESTIVAL_DATA_SIGNAL_RELOADED,
                             G_CALLBACK (on_data_reloaded),
                             widget, 0);

    return widget;
}

GtkWidget *
cal_traditional_module_create_detail (CalSettingsStore *store)
{
    return trad_module_create (store, TRUE);
}

GtkWidget *
cal_traditional_module_create_special_days (CalSettingsStore *store)
{
    return trad_module_create (store, FALSE);
}

void
cal_traditional_module_update (CalSettingsStore *store,
                               GtkWidget        *widget,
                               GDateTime        *selected)
{
    TradModuleState *state;

    g_return_if_fail (widget != NULL);
    g_return_if_fail (selected != NULL);

    state = trad_module_get_state (widget);
    if (state == NULL)
        return;

    /* 记住选中日（热重载时按它重渲染） */
    if (state->last_selected != NULL)
        g_date_time_unref (state->last_selected);
    state->last_selected = g_date_time_ref (selected);

    if (state->is_detail)
    {
        gchar *text = build_detail_text (store, selected);

        gtk_label_set_text (GTK_LABEL (state->label), text);
        g_free (text);
    }
    else
    {
        fill_special_days (state->lines, selected);
    }
}

/* ── 模块表与 feature ─────────────────────────────────────────── */

static const CalPopupModule traditional_modules[] =
{
    {
        "traditional-detail",
        N_ ("Traditional Calendar"),
        "right", 1,
        cal_traditional_module_create_detail,
        cal_traditional_module_update,
    },
    {
        "special-days",
        N_ ("Festival Info"),
        "right", 2,
        cal_traditional_module_create_special_days,
        cal_traditional_module_update,
    },
};

static const CalPopupModule *
traditional_get_popup_modules (gsize *n)
{
    if (n != NULL)
        *n = G_N_ELEMENTS (traditional_modules);
    return traditional_modules;
}

static gchar *
traditional_get_day_text (CalSettingsStore *store, GDateTime *day)
{
    CalFestivalData *data = cal_festival_data_get_default ();

    /* 批次 E：enabled_order/day-text-priority 与农历兜底开关接 store；
     * 批次 B 阶段 = 全部类别按默认序 + 无兜底（默认 traditional-calendar=none） */
    (void) store;
    return cal_festival_data_resolve_day_text (data, day, NULL, NULL);
}

static GtkWidget *
traditional_create_settings_block (CalSettingsStore *store)
{
    /* 批次 E（3.9/3.11）：传统历法区块（合并下拉）+ 副行优先级双列表 */
    (void) store;
    return NULL;
}

static const CalFeature traditional_feature =
{
    "traditional",
    N_ ("Traditional Calendar"),
    traditional_get_popup_modules,
    traditional_get_day_text,
    traditional_create_settings_block,
};

const CalFeature *
cal_feature_traditional (void)
{
    return &traditional_feature;
}
