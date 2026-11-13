/*
 * tests/test-popup-ui.c - 弹窗两栏框架与自绘网格结构测试（design.md §3.7/§3.8/§3.19）
 *
 * 两个阶段：
 *   1. 纯逻辑（无显示依赖）：网格周起始偏移/42 格日期映射、布局串解析/编码；
 *   2. widget（gtk_init_check 成功时执行，GDK_BACKEND=broadway 离屏可用）：
 *      默认布局模块归属与顺序、用户布局覆盖、未知模块 id 忽略、
 *      未列出模块按默认位置追加、网格 49 个子件（表头 7 + 42 格）、
 *      选中日信号、副行文本呈现。
 *
 * --show：显示弹窗窗口进入主循环（供 broadway 截图人工/视觉自查）。
 */

#include <gtk/gtk.h>
#include <locale.h>
#include <string.h>

#include "panel-plugin/calendar-grid.h"
#include "panel-plugin/popup-modules.h"
#include "features/traditional/festival-data.h"
#include "features/traditional/traditional.h"
#include "features/traditional/icu-backend.h"

static gint failures = 0;

#define CHECK(expr) G_STMT_START { \
    if (!(expr)) { failures++; g_printerr ("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); } \
} G_STMT_END

static GtkWidget *find_inner_grid (GtkWidget *grid);

/* ── 阶段 1：纯逻辑 ─────────────────────────────────────────────── */

static void
test_grid_math (void)
{
    gint ws;

    /* 2026-11-01 是周日：首格偏移 = (0 - week_start + 7) % 7 */
    for (ws = 0; ws <= 6; ws++)
        g_assert_cmpint (cal_calendar_grid_first_cell_offset (2026, 11, ws),
                         ==, (7 - ws) % 7);

    /* 2026-02-01 是周日；2026-07-01 是周三 */
    g_assert_cmpint (cal_calendar_grid_first_cell_offset (2026, 2, 0), ==, 0);
    g_assert_cmpint (cal_calendar_grid_first_cell_offset (2026, 7, 0), ==, 3);

    /* 42 格映射：index 0 = 首格（可能上月末日），index = offset → 1 日 */
    {
        gint y, m, d;

        cal_calendar_grid_cell_date (2026, 11, 0, 0, &y, &m, &d);
        g_assert_cmpint (y, ==, 2026); g_assert_cmpint (m, ==, 11);
        g_assert_cmpint (d, ==, 1);    /* 11/1 是周日，周日起始首格即 1 日 */

        cal_calendar_grid_cell_date (2026, 11, 0, 7, &y, &m, &d);
        g_assert_cmpint (m, ==, 11); g_assert_cmpint (d, ==, 8);

        cal_calendar_grid_cell_date (2026, 11, 0, 41, &y, &m, &d);
        g_assert_cmpint (m, ==, 12); g_assert_cmpint (d, ==, 12);

        /* 周一起始（ws=1）：首格 = 10/26 */
        cal_calendar_grid_cell_date (2026, 11, 1, 0, &y, &m, &d);
        g_assert_cmpint (m, ==, 10); g_assert_cmpint (d, ==, 26);
    }

    /* 跨年：2026-12 → 2027-01 */
    {
        gint y, m, d;

        cal_calendar_grid_cell_date (2026, 12, 0, 35, &y, &m, &d);
        g_assert_cmpint (y, ==, 2027); g_assert_cmpint (m, ==, 1);
    }
}

static void
test_layout_parse (void)
{
    GPtrArray *items;
    gchar *encoded;

    /* NULL/空 = 默认布局（空数组） */
    items = cal_popup_layout_parse (NULL);
    g_assert_cmpuint (items->len, ==, 0);
    g_ptr_array_unref (items);
    items = cal_popup_layout_parse ("");
    g_assert_cmpuint (items->len, ==, 0);
    g_ptr_array_unref (items);

    /* 正常解析（旧三段式编码；重编码升级为 v2 四段式） */
    items = cal_popup_layout_parse (
        "L:0:month-grid,R:0:date-detail,R:1:festival-info");
    g_assert_cmpuint (items->len, ==, 3);
    g_assert_cmpstr (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->module_id, ==, "month-grid");
    g_assert_cmpint (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->column, ==, 'L');
    g_assert_cmpint (((CalPopupLayoutItem *) g_ptr_array_index (items, 2))->order, ==, 1);
    encoded = cal_popup_layout_encode (items);
    g_assert_cmpstr (encoded, ==,
        "L:0:month-grid:1,R:0:date-detail:1,R:1:festival-info:1");
    g_free (encoded);
    g_ptr_array_unref (items);

    /* 非法片段被忽略（警告预期内） */
    items = cal_popup_layout_parse ("X:0:foo,5:bar,L:9999:baz,L:1:month-grid");
    g_assert_cmpuint (items->len, ==, 1);       /* 仅 L:1:month-grid 合法 */
    g_assert_cmpstr (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->module_id, ==, "month-grid");
    g_ptr_array_unref (items);
}

/* ── 阶段 4 批次 A：v2 编码（末段 enabled 开关） ───────────────── */

static void
test_layout_parse_v2 (void)
{
    GPtrArray *items;
    gchar *encoded;

    /* v2 四段式：解析 enabled 位 */
    items = cal_popup_layout_parse (
        "L:0:month-grid:1,R:0:date-detail:0,R:1:festival-info:1");
    g_assert_cmpuint (items->len, ==, 3);
    g_assert_true (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->enabled);
    g_assert_false (((CalPopupLayoutItem *) g_ptr_array_index (items, 1))->enabled);
    g_assert_true (((CalPopupLayoutItem *) g_ptr_array_index (items, 2))->enabled);
    encoded = cal_popup_layout_encode (items);
    g_assert_cmpstr (encoded, ==,
        "L:0:month-grid:1,R:0:date-detail:0,R:1:festival-info:1");
    g_free (encoded);
    g_ptr_array_unref (items);

    /* 旧三段式 → enabled=TRUE；重编码为 v2 */
    items = cal_popup_layout_parse ("L:0:month-grid");
    g_assert_cmpuint (items->len, ==, 1);
    g_assert_true (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->enabled);
    encoded = cal_popup_layout_encode (items);
    g_assert_cmpstr (encoded, ==, "L:0:month-grid:1");
    g_free (encoded);
    g_ptr_array_unref (items);

    /* 开关位非法（非 0/1、多字符）→ 片段忽略 */
    items = cal_popup_layout_parse ("L:0:foo:x,L:0:month-grid:10,L:1:month-grid");
    g_assert_cmpuint (items->len, ==, 1);
    g_ptr_array_unref (items);
}

/* ── 阶段 2：widget（需要显示） ─────────────────────────────────── */

static GtkWidget *
find_grid_in (GtkBox *box)
{
    GList *children, *iter;
    GtkWidget *found = NULL;

    children = gtk_container_get_children (GTK_CONTAINER (box));
    for (iter = children; iter != NULL && found == NULL; iter = iter->next)
    {
        const CalPopupModule *m = g_object_get_data (G_OBJECT (iter->data),
                                                     "cal-module");

        if (m != NULL && g_strcmp0 (m->module_id, "month-grid") == 0)
            found = g_object_get_data (G_OBJECT (iter->data),
                                       "cal-module-content");
    }
    g_list_free (children);
    return found;
}

/* 只统计模块行（跳过模块间分割线，2026-11-07 起栏内含 GtkSeparator） */
static gsize
column_module_count (GtkBox *box)
{
    GList *children = gtk_container_get_children (GTK_CONTAINER (box));
    GList *iter;
    gsize n = 0;

    for (iter = children; iter != NULL; iter = iter->next)
        if (g_object_get_data (G_OBJECT (iter->data), "cal-module") != NULL)
            n++;
    g_list_free (children);
    return n;
}

static void
test_build_panel (void)
{
    GtkWidget *paned, *lbox, *rbox;
    GtkWidget *grid;

    /* 默认布局（2026-11-08 用户定稿）：左 1（month-grid），右 3
     * （world-clock → date-detail → festival-info） */
    paned = cal_popup_modules_build_panel (NULL, NULL, &lbox, &rbox);
    g_assert_true (GTK_IS_BOX (paned));   /* 阶段 6 U-2：Paned → Box+Separator */
    g_assert_cmpuint (column_module_count (GTK_BOX (lbox)), ==, 1);
    g_assert_cmpuint (column_module_count (GTK_BOX (rbox)), ==, 3);
    {
        GList *children = gtk_container_get_children (GTK_CONTAINER (rbox));
        GList *iter;
        const gchar *ids[3];
        gint i = 0;

        for (iter = children; iter != NULL; iter = iter->next)
        {
            const CalPopupModule *m = g_object_get_data (G_OBJECT (iter->data),
                                                         "cal-module");

            if (m != NULL)
                ids[i++] = m->module_id;
        }
        g_assert_cmpstr (ids[0], ==, "world-clock");
        g_assert_cmpstr (ids[1], ==, "date-detail");
        g_assert_cmpstr (ids[2], ==, "festival-info");
        g_list_free (children);
    }

    /* v2 布局（批次 A）：enabled=FALSE 的模块不构建（§3.19 复选框语义）；
     * 禁用 world-clock 后右栏 = 未列出的 date-detail/festival-info 按默认
     * 位置追加 */
    {
        GtkWidget *p2, *l2, *r2;

        p2 = cal_popup_modules_build_panel (NULL, "R:0:world-clock:0",
                                            &l2, &r2);
        g_assert_cmpuint (column_module_count (GTK_BOX (l2)), ==, 1);
        g_assert_cmpuint (column_module_count (GTK_BOX (r2)), ==, 2);
        {
            GList *children = gtk_container_get_children (GTK_CONTAINER (r2));
            const CalPopupModule *m = g_object_get_data (G_OBJECT (children->data),
                                                         "cal-module");

            g_assert_cmpstr (m->module_id, ==, "date-detail");
            g_list_free (children);
        }
        gtk_widget_destroy (p2);
    }

    /* 网格结构：表头 7 + 42 格 = 49 子件 */
    grid = find_grid_in (GTK_BOX (lbox));
    g_assert_true (grid != NULL);
    {
        GtkWidget *inner = find_inner_grid (grid);
        GList *cells = gtk_container_get_children (GTK_CONTAINER (inner));

        g_assert_cmpuint (g_list_length (cells), ==, 49);
        g_list_free (cells);
    }

    /* 用户布局：date-detail 移到左栏（未知 id 忽略；未列出模块按默认
     * 位置追加——右栏 = world-clock + festival-info） */
    g_object_unref (paned);
    paned = cal_popup_modules_build_panel (NULL,
        "L:0:month-grid,L:1:date-detail,L:9:nonexistent", &lbox, &rbox);
    g_assert_cmpuint (column_module_count (GTK_BOX (lbox)), ==, 2);
    g_assert_cmpuint (column_module_count (GTK_BOX (rbox)), ==, 2);
    g_object_unref (paned);
}

static void
count_day_selected (GtkWidget *g, GDateTime *d, gint *p)
{
    (void) g;
    (void) d;
    (*p)++;
}

static GtkWidget *
find_inner_grid (GtkWidget *grid)
{
    GList *children = gtk_container_get_children (GTK_CONTAINER (grid));
    GList *iter;
    GtkWidget *inner = NULL;

    for (iter = children; iter != NULL && inner == NULL; iter = iter->next)
        if (GTK_IS_GRID (iter->data))
            inner = GTK_WIDGET (iter->data);
    g_list_free (children);
    return inner;
}

/* 递归统计子树中的 GtkComboBox 及其条目数 */
static void
count_widgets (GtkWidget *widget, gint *combos, gint *combo_items)
{
    GList *children, *iter;

    if (GTK_IS_COMBO_BOX (widget))
    {
        GtkTreeModel *model = gtk_combo_box_get_model (GTK_COMBO_BOX (widget));

        (*combos)++;
        if (combo_items != NULL)
            *combo_items = gtk_tree_model_iter_n_children (model, NULL);
        return;
    }
    if (!GTK_IS_CONTAINER (widget))
        return;
    children = gtk_container_get_children (GTK_CONTAINER (widget));
    for (iter = children; iter != NULL; iter = iter->next)
        count_widgets (GTK_WIDGET (iter->data), combos, combo_items);
    g_list_free (children);
}

static void
test_traditional_settings_block (void)
{
    const CalFeature * const *features;
    gsize n, i;
    GtkWidget *block = NULL;
    gint combos = 0;
    gint enabled_rows = 0;

    cal_trad_icu_init ();

    features = cal_features_get_all (&n);
    for (i = 0; i < n; i++)
    {
        if (g_strcmp0 (features[i]->id, "traditional") == 0
            && features[i]->create_settings_block != NULL)
            block = features[i]->create_settings_block (NULL);
    }
    g_assert_true (block != NULL);

    {
        GPtrArray *cats = cal_festival_data_get_categories (
            cal_festival_data_get_default ());
        guint ci;

        g_printerr ("[dbg] categories=%u:", cats->len);
        for (ci = 0; ci < cats->len; ci++)
            g_printerr (" %s", ((CalFestivalCategory *)
                        g_ptr_array_index (cats, ci))->type_id);
        g_printerr ("\n");
        g_ptr_array_unref (cats);
    }

    /* 结构（阶段 6 U-1 拆分后）：本块 = 节日选择（双列表），无下拉；
     * 传统历法行（勾选+下拉）移入"月历面板"块（create_settings_row） */
    count_widgets (block, &combos, NULL);
    g_assert_cmpint (combos, ==, 0);

    {
        GtkWidget *list_e = NULL, *list_d = NULL;
        GList *rows_e, *rows_d;
        CalSettingsStore *store;

        g_assert_true (cal_traditional_settings_get_lists (block, &list_e, &list_d));
        rows_e = gtk_container_get_children (GTK_CONTAINER (list_e));
        rows_d = gtk_container_get_children (GTK_CONTAINER (list_d));
        enabled_rows = g_list_length (rows_e) + g_list_length (rows_d);
        /* store 为 NULL → 无优先级设置 → 全部类别在启用列表 */
        g_assert_cmpuint (g_list_length (rows_e), ==, enabled_rows);
        g_assert_cmpuint (enabled_rows, >=, 3);
        g_list_free (rows_e);
        g_list_free (rows_d);

        /* 批次 N（阶段 5）：非空存储序 → 启用行按存储顺序渲染
         * （此前按发现序忽略存储序，重开设置回到字母序的显示 bug）；
         * 未列出的类别进停用列表。store 经 g_object_new 直建（无面板
         * 依赖；xfconf 绑定在 _new 中，此处不涉及） */
        store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
        g_object_set (store, "day-text-priority",
                      "chinese-traditional-festival,chinese-solar-term-hko,"
                      "chinese-modern-observance", NULL);
        {
            GtkWidget *block2 =
                cal_feature_traditional ()->create_settings_block (store);
            GtkWidget *le = NULL, *ld = NULL;
            const gchar *want[] = { "chinese-traditional-festival",
                                    "chinese-solar-term-hko",
                                    "chinese-modern-observance" };
            gsize wi;

            g_assert_true (cal_traditional_settings_get_lists (block2,
                                                               &le, &ld));
            rows_e = gtk_container_get_children (GTK_CONTAINER (le));
            g_assert_cmpuint (g_list_length (rows_e), ==, 3);
            for (wi = 0; wi < G_N_ELEMENTS (want); wi++, rows_e = rows_e->next)
            {
                const gchar *id = g_object_get_data (
                    G_OBJECT (rows_e->data), "cal-category-id");

                g_assert_cmpstr (id, ==, want[wi]);
            }
            g_list_free (rows_e);
            rows_d = gtk_container_get_children (GTK_CONTAINER (ld));
            g_assert_cmpuint (g_list_length (rows_d), >=, 2);
            g_list_free (rows_d);
            gtk_widget_destroy (block2);
        }
        g_object_unref (store);
    }

    gtk_widget_destroy (block);
}

/* ── 阶段 6 批次 A：传统历法行（启用勾选 + 历法下拉，U-1） ─────── */

static void
test_traditional_calendar_row (void)
{
    GtkWidget *row, *check = NULL, *combo = NULL;
    GList *children, *iter;
    CalSettingsStore *store;

    cal_trad_icu_init ();

    /* NULL store：缺省未启用 + 缺省历法；下拉无"无"选项 */
    row = cal_traditional_create_calendar_row (NULL);
    children = gtk_container_get_children (GTK_CONTAINER (row));
    iter = children;
    check = GTK_WIDGET (iter->data);
    iter = iter->next;
    iter = iter->next;              /* [check][label][combo] */
    combo = GTK_WIDGET (iter->data);
    g_list_free (children);

    g_assert_true (GTK_IS_CHECK_BUTTON (check));
    g_assert_false (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (check)));
    g_assert_cmpuint (
        gtk_tree_model_iter_n_children (
            gtk_combo_box_get_model (GTK_COMBO_BOX (combo)), NULL), ==, 3);
    gtk_widget_destroy (row);

    /* 有 store：启用 + 已选 ICU 历法 → 勾选态与下拉选中一致 */
    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    g_object_set (store, "traditional-enabled", TRUE,
                  "traditional-calendar", "icu:chinese", NULL);
    row = cal_traditional_create_calendar_row (store);
    children = gtk_container_get_children (GTK_CONTAINER (row));
    iter = children;
    check = GTK_WIDGET (iter->data);
    iter = iter->next;
    iter = iter->next;
    combo = GTK_WIDGET (iter->data);
    g_list_free (children);

    g_assert_true (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (check)));
    g_assert_cmpint (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)), ==, 1);
    gtk_widget_destroy (row);
    g_object_unref (store);
}

/* 缺失备注（U-1）：ICU 探测失败 → 所选 ICU 历法附 (Missing) 保留并选中 */
static void
test_traditional_calendar_row_missing (void)
{
    GtkWidget *row, *combo = NULL;
    GList *children, *iter;
    CalSettingsStore *store;

    /* 注入降级路径（探测失败），随行构建的 refresh 走缺失备注分支 */
    {
        const gchar *failing[] = { "libcal-no-such-icu.so", NULL };

        cal_trad_icu_set_candidates (failing);
        cal_trad_icu_refresh ();
    }

    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    g_object_set (store, "traditional-enabled", TRUE,
                  "traditional-calendar", "icu:buddhist", NULL);
    row = cal_traditional_create_calendar_row (store);
    children = gtk_container_get_children (GTK_CONTAINER (row));
    for (iter = children; iter != NULL; iter = iter->next)
        if (GTK_IS_COMBO_BOX_TEXT (iter->data))
            combo = GTK_WIDGET (iter->data);
    g_list_free (children);

    g_assert_true (combo != NULL);
    /* 内置农历（恒列出）+ 缺失备注的所选 ICU 项（仅此一项保留）= 2 */
    g_assert_cmpuint (
        gtk_tree_model_iter_n_children (
            gtk_combo_box_get_model (GTK_COMBO_BOX (combo)), NULL), ==, 2);
    g_assert_cmpint (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)), ==, 1);
    {
        gchar *text = gtk_combo_box_text_get_active_text (
            GTK_COMBO_BOX_TEXT (combo));

        g_assert_nonnull (strstr (text, "Missing"));
        g_free (text);
    }
    gtk_widget_destroy (row);
    g_object_unref (store);

    /* 恢复可用路径（本进程后续测试依赖） */
    cal_trad_icu_set_candidates (NULL);
    cal_trad_icu_refresh ();
}

/* ── 阶段 6 批次 C：U-4 农历详情新格式（design.md §3.22） ──────── */

static void
test_lunar_detail_format (void)
{
    CalSettingsStore *store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    struct { gint y, m, d; const gchar *want; } cases[] = {
        /* 锚点经 lunar_python（寿星）核对：2026-11-19 十月十一/丁酉日；
         * 2026-04-05 清明交节日 → 辰月起（壬辰）；2027-02-04 立春日 →
         * 寅月起（壬寅，月段属丁未年），农历年段仍丙午；2025-08-10
         * 闰六月 */
        { 2026, 11, 19, "农历 · 马年十月十一 · 丙午年己亥月丁酉日" },
        { 2026,  4,  5, "农历 · 马年二月十八 · 丙午年壬辰月己酉日" },
        { 2027,  2,  4, "农历 · 马年腊月廿八 · 丙午年壬寅月甲寅日" },
        { 2025,  8, 10, "农历 · 蛇年闰六月十七 · 乙巳年甲申月辛亥日" },
    };
    gsize i;

    g_object_set (store, "traditional-enabled", TRUE,
                  "traditional-calendar", "lunar-zh", NULL);

    for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        GDateTime *day = g_date_time_new_local (cases[i].y, cases[i].m,
                                                cases[i].d, 12, 0, 0);
        gchar *text = cal_traditional_build_detail_text (store, day);

        g_assert_cmpstr (text, ==, cases[i].want);
        g_free (text);
        g_date_time_unref (day);
    }

    /* 范围外（节气数据 2021–2028 之外）→ 省略月干支段 */
    {
        GDateTime *day = g_date_time_new_local (2035, 11, 19, 12, 0, 0);
        gchar *text = cal_traditional_build_detail_text (store, day);

        g_assert_false (strstr (text, "月") == NULL);
        g_assert_true (g_str_has_prefix (text, "农历 "));
        g_assert_true (strstr (text, "年") != NULL);
        g_free (text);
        g_date_time_unref (day);
    }

    g_object_unref (store);
}

static void
test_grid_selection_signal (void)
{
    GtkWidget *grid = cal_calendar_grid_new (NULL);
    gint emitted = 0;
    GDateTime *day;

    g_signal_connect (grid, CAL_CALENDAR_GRID_SIGNAL_DAY_SELECTED,
                      G_CALLBACK (count_day_selected), &emitted);

    day = g_date_time_new_local (2026, 11, 7, 12, 0, 0);
    cal_calendar_grid_set_selected (CAL_CALENDAR_GRID (grid), day);
    g_assert_cmpint (emitted, ==, 1);
    cal_calendar_grid_set_selected (CAL_CALENDAR_GRID (grid), day);   /* 同日不重发 */
    g_assert_cmpint (emitted, ==, 1);

    /* 选中日信息可见（tooltip 非空 = 传统历法描述已接通） */
    {
        GList *children = gtk_container_get_children (
            GTK_CONTAINER (find_inner_grid (grid)));
        GList *iter;
        gint with_tooltip = 0;

        for (iter = children; iter != NULL; iter = iter->next)
            if (gtk_widget_get_tooltip_text (GTK_WIDGET (iter->data)) != NULL)
                with_tooltip++;
        g_assert_cmpint (with_tooltip, ==, 42);
        g_list_free (children);
    }

    g_date_time_unref (day);
    gtk_widget_destroy (grid);
}

int
main (int argc, char *argv[])
{
    gboolean show = FALSE;
    int i;

    setlocale (LC_ALL, "");
    for (i = 1; i < argc; i++)
        if (g_strcmp0 (argv[i], "--show") == 0)
            show = TRUE;

    test_grid_math ();
    test_layout_parse ();
    test_layout_parse_v2 ();

    if (gtk_init_check (&argc, &argv))    /* --show 亦需先初始化显示 */
    {
        test_build_panel ();
        test_grid_selection_signal ();
        test_traditional_settings_block ();
        test_traditional_calendar_row ();
        test_traditional_calendar_row_missing ();
        test_lunar_detail_format ();

        if (show)
        {
            GtkWidget *win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
            GtkWidget *paned = cal_popup_modules_build_panel (NULL, NULL,
                                                              NULL, NULL);
            GtkWidget *grid;

            gtk_window_set_title (GTK_WINDOW (win), "popup-ui");
            gtk_window_set_default_size (GTK_WINDOW (win), 640, 420);
            gtk_container_add (GTK_CONTAINER (win), paned);
            gtk_widget_show_all (win);

            /* 预选今天让详情模块有内容 */
            grid = find_grid_in (GTK_BOX (
                g_object_get_data (G_OBJECT (paned), "cal-left-box")));
            if (grid != NULL)
                cal_calendar_grid_select_today (CAL_CALENDAR_GRID (grid));
            cal_popup_modules_update_all (paned, NULL,
                                          g_date_time_new_now_local ());
            g_signal_connect (win, "destroy", gtk_main_quit, NULL);
            gtk_main ();
        }
    }
    else
    {
        g_print ("（无显示环境：widget 阶段跳过）\n");
    }

    if (failures > 0)
    {
        g_printerr ("FAILED: %d 处\n", failures);
        return 1;
    }
    g_print ("OK: popup-ui 结构测试通过\n");
    return 0;
}
