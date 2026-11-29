/* 对齐探针（仓库外不入库）：复刻 settings-dialog ①②③统一网格装配，
 * 实测各行 col 0/1/2/3 真实分配 x，验证勾选框/文案/控件跨行跨板块对齐 */
#include <gtk/gtk.h>

static void
print_row (GtkGrid *grid, gint row, const gchar *tag)
{
    GtkWidget *c0 = gtk_grid_get_child_at (grid, 0, row);
    GtkWidget *c1 = gtk_grid_get_child_at (grid, 1, row);
    GtkWidget *c2 = gtk_grid_get_child_at (grid, 2, row);
    GtkWidget *c3 = gtk_grid_get_child_at (grid, 3, row);
    GtkAllocation a0 = {0}, a1 = {0}, a2 = {0}, a3 = {0};

    if (c0) gtk_widget_get_allocation (c0, &a0);
    if (c1) gtk_widget_get_allocation (c1, &a1);
    if (c2) gtk_widget_get_allocation (c2, &a2);
    if (c3) gtk_widget_get_allocation (c3, &a3);
    g_print ("%-14s col0=%4d col1=%4d col2=%4s col3=%4s\n", tag,
             a0.x, a1.x,
             c2 ? "—" : "", c3 ? "—" : "");
    if (c2 || c3)
        g_print ("%14s col2=%4d col3=%4d\n", "", a2.x, a3.x);
}

int
main (int argc, char **argv)
{
    GtkWidget *win, *vbox, *grid, *w;
    int i;

    gtk_init (&argc, &argv);
    win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size (GTK_WINDOW (win), 520, -1);
    vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_add (GTK_CONTAINER (win), vbox);

    grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 8);
    gtk_widget_set_hexpand (grid, TRUE);
    gtk_box_pack_start (GTK_BOX (vbox), grid, FALSE, FALSE, 0);

    /* 行 0：字体行（同构） */
    w = gtk_check_button_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 0, 0, 1, 1);
    w = gtk_label_new ("面板字体：");
    gtk_widget_set_halign (w, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), w, 1, 0, 1, 1);
    w = gtk_font_button_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 2, 0, 2, 1);

    /* 行 1：标签格式 */
    w = gtk_label_new ("标签格式：");
    gtk_widget_set_halign (w, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), w, 1, 1, 1, 1);
    w = gtk_combo_box_text_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 2, 1, 1, 1);
    w = gtk_entry_new ();
    gtk_entry_set_width_chars (GTK_ENTRY (w), 14);
    gtk_widget_set_hexpand (w, TRUE);
    gtk_grid_attach (GTK_GRID (grid), w, 3, 1, 1, 1);

    /* 行 2：显示提示（裸勾选 + 文案） */
    w = gtk_check_button_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 0, 2, 1, 1);
    w = gtk_label_new ("显示提示");
    gtk_widget_set_halign (w, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), w, 1, 2, 1, 1);

    /* 行 3：提示格式 */
    w = gtk_label_new ("提示格式：");
    gtk_widget_set_halign (w, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), w, 1, 3, 1, 1);
    w = gtk_combo_box_text_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 2, 3, 1, 1);
    w = gtk_entry_new ();
    gtk_entry_set_width_chars (GTK_ENTRY (w), 14);
    gtk_widget_set_hexpand (w, TRUE);
    gtk_grid_attach (GTK_GRID (grid), w, 3, 3, 1, 1);

    /* 行 5：弹窗布局标题（span 4） */
    w = gtk_label_new ("弹窗布局 ────────────");
    gtk_grid_attach (GTK_GRID (grid), w, 0, 5, 4, 1);

    /* 行 9：周次（裸勾选 + 文案）+ 周起始（END 文案 + 下拉） */
    w = gtk_check_button_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 0, 9, 1, 1);
    w = gtk_label_new ("周次");
    gtk_widget_set_halign (w, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), w, 1, 9, 1, 1);
    w = gtk_label_new ("周起始：");
    gtk_widget_set_halign (w, GTK_ALIGN_END);
    gtk_grid_attach (GTK_GRID (grid), w, 2, 9, 1, 1);
    w = gtk_combo_box_text_new ();
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (w), "星期日");
    gtk_grid_attach (GTK_GRID (grid), w, 3, 9, 1, 1);

    /* 行 10：月历标签格式 */
    w = gtk_label_new ("月历标签格式：");
    gtk_widget_set_halign (w, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), w, 1, 10, 1, 1);
    w = gtk_combo_box_text_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 2, 10, 1, 1);
    w = gtk_entry_new ();
    gtk_entry_set_width_chars (GTK_ENTRY (w), 14);
    gtk_widget_set_hexpand (w, TRUE);
    gtk_grid_attach (GTK_GRID (grid), w, 3, 10, 1, 1);

    /* 行 11：传统历法（裸勾选 + 文案 + 下拉 span 2） */
    w = gtk_check_button_new ();
    gtk_grid_attach (GTK_GRID (grid), w, 0, 11, 1, 1);
    w = gtk_label_new ("传统历法：");
    gtk_widget_set_halign (w, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), w, 1, 11, 1, 1);
    w = gtk_combo_box_text_new ();
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (w), "中国农历");
    gtk_widget_set_hexpand (w, TRUE);
    gtk_grid_attach (GTK_GRID (grid), w, 2, 11, 2, 1);

    gtk_widget_show_all (win);
    while (gtk_events_pending ())
        gtk_main_iteration ();

    g_print ("== 真实分配 x（窗口宽 520）==\n");
    print_row (GTK_GRID (grid), 0, "字体行");
    print_row (GTK_GRID (grid), 1, "标签格式");
    print_row (GTK_GRID (grid), 2, "显示提示");
    print_row (GTK_GRID (grid), 3, "提示格式");
    print_row (GTK_GRID (grid), 9, "周次+周起始");
    print_row (GTK_GRID (grid), 10, "月历标签格式");
    print_row (GTK_GRID (grid), 11, "传统历法");
    return 0;
}
