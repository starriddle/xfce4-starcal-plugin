/* SPDX-License-Identifier: GPL-2.0-or-later */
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
#include <libintl.h>
#include <string.h>
#include "config.h"

#include "panel-plugin/calendar-grid.h"
#include "panel-plugin/popup-modules.h"
#include "panel-plugin/format-row.h"
#include "features/traditional/festival-data.h"
#include "features/traditional/traditional.h"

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

    /* NULL/空 = 默认布局（空数组） */
    items = cal_popup_layout_parse (NULL);
    g_assert_cmpuint (items->len, ==, 0);
    g_ptr_array_unref (items);
    items = cal_popup_layout_parse ("");
    g_assert_cmpuint (items->len, ==, 0);
    g_ptr_array_unref (items);

    /* 旧四段逗号式不再兼容（阶段 10 用户定夺）：非法片段全部警告忽略
     * → 空数组（调用方回退默认布局） */
    items = cal_popup_layout_parse (
        "L:0:month-grid:1,R:0:date-detail:1,R:1:festival-info:1");
    g_assert_cmpuint (items->len, ==, 0);
    g_ptr_array_unref (items);

    /* 非法片段被忽略（警告预期内；坏栏别/缺段/标志非法，仅合法三段式
     * 入选——含 enabled=0 开关位） */
    items = cal_popup_layout_parse ("X|foo|1\n5|bar|1\nL|month-grid|0");
    g_assert_cmpuint (items->len, ==, 1);       /* 仅 L|month-grid|0 合法 */
    g_assert_cmpstr (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->module_id, ==, "month-grid");
    g_assert_false (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->enabled);
    g_assert_cmpint (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->order, ==, 0);
    g_ptr_array_unref (items);
}

/* ── 阶段 10：统一编码（栏别|模块id|标志，栏内序 = 位置） ───────── */

static void
test_layout_parse_v2 (void)
{
    GPtrArray *items;
    gchar *encoded;

    /* 统一三段式：解析 enabled 位；栏内序按栏独立计数（位置序） */
    items = cal_popup_layout_parse (
        "L|month-grid|1\nR|world-clock|1\nR|date-detail|0");
    g_assert_cmpuint (items->len, ==, 3);
    g_assert_true (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->enabled);
    g_assert_false (((CalPopupLayoutItem *) g_ptr_array_index (items, 2))->enabled);
    g_assert_cmpint (((CalPopupLayoutItem *) g_ptr_array_index (items, 0))->order, ==, 0);
    g_assert_cmpint (((CalPopupLayoutItem *) g_ptr_array_index (items, 1))->order, ==, 0);
    g_assert_cmpint (((CalPopupLayoutItem *) g_ptr_array_index (items, 2))->order, ==, 1);
    encoded = cal_popup_layout_encode (items);
    g_assert_cmpstr (encoded, ==,
        "L|month-grid|1\nR|world-clock|1\nR|date-detail|0");
    g_free (encoded);
    g_ptr_array_unref (items);

    /* 旧四段逗号式被拒（阶段 10 起不再兼容） */
    items = cal_popup_layout_parse ("L:0:month-grid:1");
    g_assert_cmpuint (items->len, ==, 0);
    g_ptr_array_unref (items);

    /* 开关位非法（非 0/1）、缺段 → 片段忽略 */
    items = cal_popup_layout_parse ("L|foo|x\nL|month-grid|10\nL|month-grid");
    g_assert_cmpuint (items->len, ==, 0);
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

    /* 默认布局（批次 E：festival-info 撤销，节日并入 date-detail）：
     * 左 1（month-grid），右 2（world-clock → date-detail） */
    paned = cal_popup_modules_build_panel (NULL, NULL, &lbox, &rbox);
    g_assert_true (GTK_IS_BOX (paned));   /* 阶段 6 U-2：Paned → Box+Separator */
    g_assert_cmpuint (column_module_count (GTK_BOX (lbox)), ==, 1);
    g_assert_cmpuint (column_module_count (GTK_BOX (rbox)), ==, 2);
    {
        GList *children = gtk_container_get_children (GTK_CONTAINER (rbox));
        GList *iter;
        const gchar *ids[2];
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
        g_list_free (children);
    }

    /* v2 布局（批次 A）：enabled=FALSE 的模块不构建（§3.19 复选框语义）；
     * 禁用 world-clock 后右栏 = 未列出的 date-detail 按默认位置追加 */
    {
        GtkWidget *p2, *l2, *r2;

        p2 = cal_popup_modules_build_panel (NULL, "R|world-clock|0",
                                            &l2, &r2);
        g_assert_cmpuint (column_module_count (GTK_BOX (l2)), ==, 1);
        g_assert_cmpuint (column_module_count (GTK_BOX (r2)), ==, 1);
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
     * 位置追加——右栏 = world-clock；阶段 10 起布局串统一三段式） */
    g_object_unref (paned);
    paned = cal_popup_modules_build_panel (NULL,
        "L|month-grid|1\nL|date-detail|1\nL|nonexistent|1", &lbox, &rbox);
    g_assert_cmpuint (column_module_count (GTK_BOX (lbox)), ==, 2);
    g_assert_cmpuint (column_module_count (GTK_BOX (rbox)), ==, 1);
    g_object_unref (paned);
}

static void
drain_events (void)
{
    int i;

    /* 让 map/idle 的尺寸协商与窗口重排跑完 */
    for (i = 0; i < 20; i++)
    {
        while (gtk_events_pending ())
            gtk_main_iteration ();
        g_usleep (1000);
    }
}

/* 两栏等宽回归（2026-12-22）：不能靠首次 map 时补一次性垫片——天气
 * 异步刷新、日期详情/城市列表变宽后，内容变宽的一栏会单独撑开。
 * 用 GtkSizeGroup 后，运行期向任一侧追加更宽内容，两栏仍恒等宽。 */
static void
test_columns_equal_width (void)
{
    GtkWidget *win, *panel, *lbox, *rbox, *extra;
    gint lw, rw;

    panel = cal_popup_modules_build_panel (NULL, NULL, &lbox, &rbox);
    win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size (GTK_WINDOW (win), 360, 320);
    gtk_container_add (GTK_CONTAINER (win), panel);
    gtk_widget_show_all (win);
    drain_events ();

    lw = gtk_widget_get_allocated_width (lbox);
    rw = gtk_widget_get_allocated_width (rbox);
    CHECK (lw > 0);
    CHECK (ABS (lw - rw) <= 1);

    /* 模拟右栏动态内容变宽（天气三行文本拉取完成 / 节日命中行增加） */
    extra = gtk_label_new (
        "右栏动态变宽内容 1234567890 right column dynamic content");
    gtk_box_pack_start (GTK_BOX (rbox), extra, FALSE, FALSE, 0);
    gtk_widget_show (extra);
    drain_events ();

    lw = gtk_widget_get_allocated_width (lbox);
    rw = gtk_widget_get_allocated_width (rbox);
    CHECK (ABS (lw - rw) <= 1);
    gtk_widget_destroy (win);
}

/* 修复批次 W：set_active 广播往返——重复 TRUE/FALSE 各幂等（世界时钟
 * 时钟启停守卫），随面板销毁由 wc_state_free 兜底释放 */
static void
test_set_active_roundtrip (void)
{
    GtkWidget *paned, *lbox, *rbox;

    paned = cal_popup_modules_build_panel (NULL, NULL, &lbox, &rbox);
    cal_popup_modules_set_active_all (paned, TRUE);
    cal_popup_modules_set_active_all (paned, TRUE);   /* 幂等：时钟已在 */
    cal_popup_modules_set_active_all (paned, FALSE);
    cal_popup_modules_set_active_all (paned, FALSE);  /* 幂等：已停止 */
    cal_popup_modules_set_active_all (paned, TRUE);   /* 可再次启动 */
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

/* 读单树第 index 行（id/启用标志；越界返回 FALSE） */
static gboolean
trad_row_at (GtkListStore *model, gint index,
             gchar **id_out, gboolean *enabled_out)
{
    GtkTreeIter iter;
    gint i = 0;
    gboolean valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (model),
                                                    &iter);

    while (valid)
    {
        if (i == index)
        {
            gtk_tree_model_get (GTK_TREE_MODEL (model), &iter,
                                0, enabled_out, 2, id_out, -1);
            return TRUE;
        }
        i++;
        valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (model), &iter);
    }
    return FALSE;
}

static void
test_traditional_settings_block (void)
{
    const CalFeature * const *features;
    gsize n, i;
    GtkWidget *block = NULL;
    gint combos = 0;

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

    /* 结构（阶段 10 单树勾选化）：本块 = 节日选择（启用|类别 TreeView），
     * 无下拉；传统历法行（勾选+下拉）移入"月历面板"块（create_settings_row） */
    count_widgets (block, &combos, NULL);
    g_assert_cmpint (combos, ==, 0);

    {
        GtkWidget *treeview = NULL;
        GtkListStore *model;
        gint rows = 0;
        gboolean valid;
        GtkTreeIter iter;
        CalSettingsStore *store;

        g_assert_true (cal_traditional_settings_get_list (block, &treeview));
        model = GTK_LIST_STORE (gtk_tree_view_get_model (GTK_TREE_VIEW (treeview)));

        /* store 为 NULL → 无设置 → 全部类别启用（发现序，custom 不入列表） */
        valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (model), &iter);
        while (valid)
        {
            gchar *id;
            gboolean enabled;

            gtk_tree_model_get (GTK_TREE_MODEL (model), &iter,
                                0, &enabled, 2, &id, -1);
            g_assert_true (enabled);
            g_assert_cmpstr (id, !=, "custom");
            g_free (id);
            rows++;
            valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (model), &iter);
        }
        g_assert_cmpuint (rows, >=, 3);

        /* 阶段 10 统一编码 + 规范段序：启用序按存储序渲染（批次 N 语义
         * 保留）、停用序其后、未列出类别（发现序）追加且未勾选；非规范
         * 存储序（混排输入）按稳定分段显示。store 经 g_object_new 直建 */
        store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
        g_object_set (store, "festival-categories",
                      "chinese-traditional-festival|1\n"
                      "chinese-modern-observance|0", NULL);
        {
            GtkWidget *block2 =
                cal_feature_traditional ()->create_settings_block (store);
            GtkWidget *tv = NULL;
            GtkListStore *m2;
            gchar *id;
            gboolean enabled;

            g_assert_true (cal_traditional_settings_get_list (block2, &tv));
            m2 = GTK_LIST_STORE (gtk_tree_view_get_model (GTK_TREE_VIEW (tv)));

            /* 启用组在前（存储序）→ 停用组在后 → 未列出（发现序，未勾） */
            g_assert_true (trad_row_at (m2, 0, &id, &enabled));
            g_assert_cmpstr (id, ==, "chinese-traditional-festival");
            g_assert_true (enabled);
            g_free (id);
            g_assert_true (trad_row_at (m2, 1, &id, &enabled));
            g_assert_cmpstr (id, ==, "chinese-modern-observance");
            g_assert_false (enabled);   /* 存储 = |0（hko 行移除后改禁用样例） */
            g_free (id);
            g_assert_true (trad_row_at (m2, 2, &id, &enabled));
            g_assert_cmpstr (id, ==, "international-days");
            g_assert_false (enabled);
            g_free (id);

            /* 勾选切换回写：emit toggled 翻转首行（启用→停用，移到停用组
             * 末尾）→ commit 按行序直写（启用序在前、停用序在后；原未列出
             * 类别随首次 commit 显式落盘为停用，此处用前缀/后缀断言对
             * 类别发现序稳健） */
            {
                GtkTreeViewColumn *col = gtk_tree_view_get_column (
                    GTK_TREE_VIEW (tv), 0);
                GList *cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (col));
                const gchar *committed;

                g_assert_true (cells != NULL);
                g_signal_emit_by_name (cells->data, "toggled", "0");
                g_list_free (cells);

                committed = cal_settings_store_get_festival_categories (store);
                g_assert_true (g_str_has_prefix (committed,
                                                 "chinese-modern-observance|0\n"));
                g_assert_true (g_str_has_suffix (committed,
                                                 "chinese-traditional-festival|0"));
            }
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
    GtkWidget *grid, *check = NULL, *combo = NULL;
    CalSettingsStore *store;

    /* NULL store：缺省未启用 + 缺省历法（批次 F3 起两项：中国农历/
     * 寿星农历）；网格形态（对齐改版）：col 0 勾选 / col 1 文案 /
     * col 2 下拉 */
    grid = gtk_grid_new ();
    cal_traditional_create_calendar_row (NULL, GTK_GRID (grid), 0);
    check = gtk_grid_get_child_at (GTK_GRID (grid), 0, 0);
    combo = gtk_grid_get_child_at (GTK_GRID (grid), 2, 0);

    g_assert_true (GTK_IS_CHECK_BUTTON (check));
    g_assert_false (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (check)));
    g_assert_cmpuint (
        gtk_tree_model_iter_n_children (
            gtk_combo_box_get_model (GTK_COMBO_BOX (combo)), NULL), ==, 2);
    gtk_widget_destroy (grid);

    /* 有 store：启用 + 已选内置农历 → 勾选态与下拉选中一致 */
    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    g_object_set (store, "traditional-enabled", TRUE,
                  "traditional-calendar", "chinese-lunar", NULL);
    grid = gtk_grid_new ();
    cal_traditional_create_calendar_row (store, GTK_GRID (grid), 0);
    check = gtk_grid_get_child_at (GTK_GRID (grid), 0, 0);
    combo = gtk_grid_get_child_at (GTK_GRID (grid), 2, 0);

    g_assert_true (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (check)));
    g_assert_cmpint (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)), ==, 0);
    gtk_widget_destroy (grid);
    g_object_unref (store);
}

/* （原 test_traditional_calendar_row_missing / ICU 缺失备注测试随批次 G
 * ICU 移除废止——旧配置残留的历法 id 由 backend_by_id 回退内置农历） */

/* ── 阶段 6 批次 C：U-4 农历详情新格式（design.md §3.22） ──────── */

static void
test_lunar_detail_format (void)
{
    CalSettingsStore *store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    struct { gint y, m, d; const gchar *want; } cases[] = {
        /* 锚点经寿星（tyme4py，批次 F2 基底）核对农历字段与月大小，
         * 格式按批次 H（2026-11-14）+ 批次 F2（2026-11-30 建{月建}段
         * 移除）：{历法显示名}・干支年（生肖）年，月名（大/小），日名
         * （日干支）。批次 F3 双后端：中国农历（CAS，1821–2027）取
         * 2026-11-14（用户示例）等 4 例；寿星农历（shouxing-lunar，
         * 763–2056）取 2027-02-04（立春日不随立春切换，丙午腊月）与
         * 2035-11-19（超出节气数据范围仍全段显示，零数据依赖） */
        { 2026, 11, 14, "中国农历・丙午(马)年 十月(大) 初六(壬辰)" },
        { 2026, 11, 19, "中国农历・丙午(马)年 十月(大) 十一(丁酉)" },
        { 2026,  4,  5, "中国农历・丙午(马)年 二月(小) 十八(己酉)" },
        { 2025,  8, 10, "中国农历・乙巳(蛇)年 闰六月(小) 十七(辛亥)" },
    };
    /* 批次 I：未启用 / 超出支持范围 → build_detail_text 返回 NULL
     * （date-detail 隐藏农历行，不显示"—"/"超出支持范围"/空行） */
    {
        CalSettingsStore *off = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
        GDateTime *day = g_date_time_new_local (2035, 11, 19, 12, 0, 0);
        gchar *text;

        g_object_set (off, "traditional-enabled", FALSE,
                      "traditional-calendar", "chinese-lunar", NULL);
        text = cal_traditional_build_detail_text (off, day);
        g_assert_null (text);
        g_free (text);
        g_object_unref (off);
        g_date_time_unref (day);

        CalSettingsStore *store2 = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);

        g_object_set (store2, "traditional-enabled", TRUE,
                      "traditional-calendar", "chinese-lunar", NULL);
        day = g_date_time_new_local (762, 12, 31, 12, 0, 0);
        text = cal_traditional_build_detail_text (store2, day);
        g_assert_null (text);
        g_free (text);
        g_date_time_unref (day);
        g_object_unref (store2);
    }
    gsize i;

    g_object_set (store, "traditional-enabled", TRUE,
                  "traditional-calendar", "chinese-lunar", NULL);

    for (i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        GDateTime *day = g_date_time_new_local (cases[i].y, cases[i].m,
                                                cases[i].d, 12, 0, 0);
        gchar *text = cal_traditional_build_detail_text (store, day);

        g_assert_cmpstr (text, ==, cases[i].want);
        g_free (text);
        g_date_time_unref (day);
    }

    /* 批次 F3：寿星农历（shouxing-lunar，763–2056）——独立于 CAS 的
     * 立春日锚点（2027-02-04）与超出 CAS 覆盖年份（2035-11-19） */
    {
        struct { gint y, m, d; const gchar *want; } sx_cases[] = {
            { 2027,  2,  4, "寿星农历・丙午(马)年 腊月(小) 廿八(甲寅)" },
            { 2035, 11, 19, "寿星农历・乙卯(兔)年 十月(大) 二十(甲申)" },
        };
        CalSettingsStore *sx_store = g_object_new (CAL_TYPE_SETTINGS_STORE,
                                                   NULL);
        g_object_set (sx_store, "traditional-enabled", TRUE,
                      "traditional-calendar", "shouxing-lunar", NULL);
        for (i = 0; i < G_N_ELEMENTS (sx_cases); i++)
        {
            GDateTime *day = g_date_time_new_local (sx_cases[i].y,
                                                    sx_cases[i].m,
                                                    sx_cases[i].d, 12, 0, 0);
            gchar *text = cal_traditional_build_detail_text (sx_store, day);

            g_assert_cmpstr (text, ==, sx_cases[i].want);
            g_free (text);
            g_date_time_unref (day);
        }
        g_object_unref (sx_store);
    }

    /* 历法格式（2026-12-21）：标签 %C/%Y/%y/%M/%m/%d/%D + 默认/自定义
     * 双态 + 校验/回退（仅农历类历法消费；默认格式 = 原固定形态） */
    {
        const gchar *custom = "%C|%Y|%y|%M|%m|%d|%D";
        struct { gint y, m, d; const gchar *want; } fmt_cases[] = {
            { 2026, 11, 14, "中国农历|丙午|马|十|大|初六|壬辰" },
            { 2025,  8, 10, "中国农历|乙巳|蛇|闰六|小|十七|辛亥" },
        };
        GDateTime *day;
        gchar *text, *err;

        g_assert_cmpstr (cal_settings_store_get_default_calendar_format (),
                         ==, "%C・%Y(%y)年 %M月(%m) %d(%D)");
        err = cal_settings_store_calendar_format_error (
            cal_settings_store_get_default_calendar_format ());
        g_assert_null (err);
        g_free (err);
        err = cal_settings_store_calendar_format_error ("%C %Y %y %M %m %d %D");
        g_assert_null (err);
        g_free (err);
        err = cal_settings_store_calendar_format_error ("%C %H");
        g_assert_nonnull (err);
        g_free (err);
        err = cal_settings_store_calendar_format_error ("%M %l");
        g_assert_nonnull (err);
        g_free (err);

        /* 非法自定义值：生效 getter 与渲染均回退默认格式 */
        g_object_set (store, "calendar-format-mode", "custom",
                      "calendar-format", "%C %H", NULL);
        g_assert_cmpstr (cal_settings_store_get_effective_calendar_format (store),
                         ==,
                         cal_settings_store_get_default_calendar_format ());
        day = g_date_time_new_local (2026, 11, 14, 12, 0, 0);
        text = cal_traditional_build_detail_text (store, day);
        g_assert_cmpstr (text, ==,
                         "中国农历・丙午(马)年 十月(大) 初六(壬辰)");
        g_free (text);
        g_date_time_unref (day);

        /* 合法自定义值：立即按新格式渲染（含闰月） */
        g_object_set (store, "calendar-format", custom, NULL);
        g_assert_cmpstr (cal_settings_store_get_effective_calendar_format (store),
                         ==, custom);
        for (i = 0; i < G_N_ELEMENTS (fmt_cases); i++)
        {
            day = g_date_time_new_local (fmt_cases[i].y, fmt_cases[i].m,
                                         fmt_cases[i].d, 12, 0, 0);
            text = cal_traditional_build_detail_text (store, day);
            g_assert_cmpstr (text, ==, fmt_cases[i].want);
            g_free (text);
            g_date_time_unref (day);
        }

        /* %C 随历法后端取显示名（寿星农历同格式） */
        g_object_set (store, "traditional-calendar", "shouxing-lunar",
                      "calendar-format", "%C|%Y|%y|%M|%m|%d|%D", NULL);
        day = g_date_time_new_local (2027, 2, 4, 12, 0, 0);
        text = cal_traditional_build_detail_text (store, day);
        g_assert_cmpstr (text, ==, "寿星农历|丙午|马|腊|小|廿八|甲寅");
        g_free (text);
        g_date_time_unref (day);
        g_object_set (store, "traditional-calendar", "chinese-lunar",
                      "calendar-format-mode", "default", NULL);
    }

    /* 月建显示已随批次 F2 整体退役（2026-11-30 用户定夺）；
     * 2035-11-19 案例已入上表，超出 HKO 数据范围仍全段显示 */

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

    /* 选中日信息可见（42 格均有 tooltip = 传统历法描述已接通；阶段 10
     * C-8 起文本缓存在 "cal-tip" 数据键、经共享自定义标签渲染，
     * gtk_widget_get_tooltip_text 恒 NULL） */
    {
        GList *children = gtk_container_get_children (
            GTK_CONTAINER (find_inner_grid (grid)));
        GList *iter;
        gint with_tooltip = 0, with_tip_text = 0;

        for (iter = children; iter != NULL; iter = iter->next)
        {
            if (gtk_widget_get_has_tooltip (GTK_WIDGET (iter->data)))
                with_tooltip++;
            if (g_object_get_data (G_OBJECT (iter->data), "cal-tip") != NULL)
                with_tip_text++;
        }
        g_assert_cmpint (with_tooltip, ==, 42);
        g_assert_cmpint (with_tip_text, ==, 42);
        g_list_free (children);
    }

    g_date_time_unref (day);
    gtk_widget_destroy (grid);
}

/* 双态格式行（验收调整批次 F3 通用组件）：初始同步、置灰语义、mode/
 * 值分离回显、模拟点击（emit changed）回写——抓"构建态不同步 +
 * connect_object user_data 类型混淆"两类回归 */
static void
test_format_row (void)
{
    CalSettingsStore *store;
    GtkWidget *grid, *hbox, *entry, *combo;
    GtkGrid *g;

    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    grid = gtk_grid_new ();
    g = GTK_GRID (grid);

    /* 网格形态（面板标签两行同款） */
    cal_format_mode_row_attach (store, "L:", "label-format",
                                "label-format-mode",
                                cal_settings_store_get_default_format (),
                                g, 0, NULL);

    /* 初始同步（构建态必须主动回填一次）：默认态 = 选中默认 + 文本 =
     * 默认格式串 + 置灰 */
    combo = gtk_grid_get_child_at (g, 2, 0);
    entry = gtk_grid_get_child_at (g, 3, 0);
    g_assert_true (GTK_IS_COMBO_BOX (combo) && GTK_IS_ENTRY (entry));
    g_assert_cmpstr (gtk_combo_box_get_active_id (GTK_COMBO_BOX (combo)),
                     ==, "default");
    g_assert_cmpstr (gtk_entry_get_text (GTK_ENTRY (entry)), ==,
                     cal_settings_store_get_default_format ());
    g_assert_false (gtk_widget_get_sensitive (entry));

    /* 节日格式校验：%O 旧历书日期合法（默认串含旧历书条件组零报错）；
     * 年月日时分秒独立标签暂不开放（%H 应报无法识别） */
    {
        gchar *err = cal_settings_store_festival_format_error (
            "%F・%N%l [%l%T%r]%r%l（旧历书 %l%O%r）%r");

        g_assert_null (err);
        g_free (err);
        err = cal_settings_store_festival_format_error ("%N %T %O");
        g_assert_null (err);
        g_free (err);
        err = cal_settings_store_festival_format_error ("%N %H");
        g_assert_nonnull (err);
        g_free (err);
    }

    /* 模拟点击"自定义"（combo changed → 写 mode 键 → notify 回填） */
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (combo), "custom");
    g_assert_cmpstr (cal_settings_store_get_label_format_mode (store), ==,
                     "custom");
    g_assert_true (gtk_widget_get_sensitive (entry));
    g_assert_cmpstr (gtk_entry_get_text (GTK_ENTRY (entry)), ==, "");

    /* 程序化写值（外部 xfconf 编辑同路径）→ 行回显 */
    g_object_set (store, "label-format", "%H:%M:%S", NULL);
    g_assert_cmpstr (gtk_entry_get_text (GTK_ENTRY (entry)), ==, "%H:%M:%S");

    /* 切回默认：置灰 + 默认串回显；自定义值不清除 */
    g_object_set (store, "label-format-mode", "default", NULL);
    g_assert_false (gtk_widget_get_sensitive (entry));
    g_assert_cmpstr (gtk_entry_get_text (GTK_ENTRY (entry)), ==,
                     cal_settings_store_get_default_format ());
    g_assert_cmpstr (cal_settings_store_get_label_format (store), ==,
                     "%H:%M:%S");

    /* hbox 形态（年月/时钟行同款）：初始同步 + 点击回写 */
    hbox = cal_format_mode_row_new (store, "C:", "worldclock-time-format",
                                    "worldclock-time-format-mode",
                                    cal_settings_store_get_default_worldclock_time_format ());
    {
        GList *children = gtk_container_get_children (GTK_CONTAINER (hbox));

        combo = g_list_nth_data (children, 1);   /* [label][combo][entry] */
        entry = GTK_WIDGET (g_list_nth_data (children, 2));
        g_assert_true (GTK_IS_COMBO_BOX (combo) && GTK_IS_ENTRY (entry));
        g_assert_cmpstr (gtk_entry_get_text (GTK_ENTRY (entry)), ==,
                         cal_settings_store_get_default_worldclock_time_format ());
        g_list_free (children);
    }
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (combo), "custom");
    g_assert_cmpstr (cal_settings_store_get_worldclock_time_format_mode (store),
                     ==, "custom");
    g_assert_true (gtk_widget_get_sensitive (entry));

    gtk_widget_destroy (grid);
    gtk_widget_destroy (hbox);
    g_object_unref (store);
}

/* 周次列（验收调整批次 F4）：开启后 = 7 表头 + 42 格 + 6 周次标签
 * （无 hexpand 的纯数字 label），共 55 子件；关闭 = 49（回归） */
static void
test_week_number_column (void)
{
    CalSettingsStore *store;
    GtkWidget *grid, *inner;
    GList *children, *iter;
    gint n = 0, numeric = 0;

    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    g_object_set (store, "week-number", TRUE, NULL);
    grid = cal_calendar_grid_new (store);
    inner = find_inner_grid (grid);
    g_assert_true (inner != NULL);

    children = gtk_container_get_children (GTK_CONTAINER (inner));
    for (iter = children; iter != NULL; iter = iter->next)
    {
        n++;
        /* 周次标签 = 无 hexpand 的 label（表头 hexpand TRUE、格为
         * EventBox），文本为数字 */
        if (GTK_IS_LABEL (iter->data)
            && !gtk_widget_get_hexpand (GTK_WIDGET (iter->data)))
        {
            const gchar *text = gtk_label_get_text (GTK_LABEL (iter->data));

            if (text != NULL && g_ascii_isdigit (text[0]))
                numeric++;
        }
    }
    g_assert_cmpint (n, ==, 55);
    g_assert_cmpint (numeric, ==, 6);
    g_list_free (children);
    gtk_widget_destroy (grid);
    g_object_unref (store);
}

/* 天气模块（2026-12-22）：注册/provider 默认不出现；store 默认源/新
 * 键；空城市与未实现源不触发网络、set_active 幂等 */
static void
test_weather_module (void)
{
    CalSettingsStore *store;
    GtkWidget *paned, *lbox, *rbox;
    const CalPopupModule * const *mods;
    gsize n = 0, i;
    gboolean found = FALSE;

    mods = cal_popup_modules_get_registered (&n);
    for (i = 0; i < n; i++)
        if (mods[i] != NULL && g_strcmp0 (mods[i]->module_id, "weather") == 0)
        {
            found = TRUE;
            CHECK (mods[i]->default_enabled == FALSE);
        }
    CHECK (found);

    store = g_object_new (CAL_TYPE_SETTINGS_STORE, NULL);
    CHECK (g_strcmp0 (cal_settings_store_get_weather_source (store),
                      "weather-com-cn") == 0);
    CHECK (g_strcmp0 (cal_settings_store_get_weather_city (store), "") == 0);
    CHECK (g_strcmp0 (cal_settings_store_get_weather_city_id (store), "") == 0);
    g_object_set (store, "weather-city", "乌镇镇 · 桐乡 · 浙江",
                  "weather-city-id", "101210304010", NULL);
    CHECK (g_strcmp0 (cal_settings_store_get_weather_city_id (store),
                      "101210304010") == 0);

    /* 预留未实现源：弹窗显示占位，不触发网络 */
    g_object_set (store, "weather-source", "open-meteo",
                  "weather-city", "", "weather-city-id", "", NULL);
    paned = cal_popup_modules_build_panel (store, "R|weather|1", &lbox, &rbox);
    CHECK (column_module_count (GTK_BOX (rbox)) >= 1);
    cal_popup_modules_set_active_all (paned, TRUE);
    cal_popup_modules_set_active_all (paned, TRUE);
    cal_popup_modules_set_active_all (paned, FALSE);
    g_object_unref (paned);

    /* 中国天气网 + 空城市：未设置城市分支，不联网 */
    g_object_set (store, "weather-source", "weather-com-cn", NULL);
    paned = cal_popup_modules_build_panel (store, "R|weather|1", &lbox, &rbox);
    cal_popup_modules_set_active_all (paned, TRUE);
    cal_popup_modules_set_active_all (paned, FALSE);
    g_object_unref (paned);
    g_object_unref (store);
}

int
main (int argc, char *argv[])
{
    gboolean show = FALSE;
    int i;

    setlocale (LC_ALL, "");
    /* 复刻 plugin.c construct 的 xfce_textdomain 三步：gi18n.h 的 _() 是
     * 无域名参数的 plain gettext（默认域 "messages"），插件进程内由
     * xfce_textdomain 把默认域设为本插件包——测试进程须同样设置，
     * 否则历法显示名等 _() 查不到目录 */
    bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
    textdomain (GETTEXT_PACKAGE);
    for (i = 1; i < argc; i++)
        if (g_strcmp0 (argv[i], "--show") == 0)
            show = TRUE;

    /* 阶段 9：扩展节日数据不再内置——把 data-extra/festivals 下的 .conf
     * 预填进临时用户目录并经 CAL_FESTIVAL_USER_DIR 注入单例，模拟"用户已
     * 安装扩展"；必须在任何 get_default 懒加载之前完成 */
    {
        const gchar *extra = g_getenv ("FESTIVAL_EXTRA_DIR");
        gchar *tmp = g_dir_make_tmp ("cal-popup-ui-usr-XXXXXX", NULL);

        if (extra != NULL && tmp != NULL)
        {
            GDir *d = g_dir_open (extra, 0, NULL);
            const gchar *name;

            while (d != NULL && (name = g_dir_read_name (d)) != NULL)
                if (g_str_has_suffix (name, ".conf"))
                {
                    gchar *src = g_build_filename (extra, name, NULL);
                    gchar *dst = g_build_filename (tmp, name, NULL);
                    gchar *content;
                    gsize len;

                    if (g_file_get_contents (src, &content, &len, NULL))
                        g_file_set_contents (dst, content, len, NULL);
                    g_free (content);
                    g_free (src);
                    g_free (dst);
                }
            if (d != NULL)
                g_dir_close (d);
            g_setenv ("CAL_FESTIVAL_USER_DIR", tmp, TRUE);
        }
        g_free (tmp);
    }

    test_grid_math ();
    test_layout_parse ();
    test_layout_parse_v2 ();

    if (gtk_init_check (&argc, &argv))    /* --show 亦需先初始化显示 */
    {
        test_build_panel ();
        test_columns_equal_width ();
        test_set_active_roundtrip ();
        test_grid_selection_signal ();
        test_format_row ();
        test_week_number_column ();
        test_traditional_settings_block ();
        test_traditional_calendar_row ();
        test_lunar_detail_format ();
        test_weather_module ();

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
