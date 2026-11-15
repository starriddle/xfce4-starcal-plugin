/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/worldclock/worldclock-settings.c - 世界时钟设置区块
 * （design.md §3.20；阶段 10 勾选化改版）
 *
 * 列表框四列（启用勾选 | 名称 | IANA 时区名 | UTC 偏移量）+ 右侧符号
 * 按钮列（添加 + / 删除 − / 上移 ↑ / 下移 ↓；无编辑按钮——改 = 删 + 加）。
 * 启用/停用（阶段 10 用户定夺）：勾选切换后行立即移到所属新组末尾
 * （启用 = 首个停用行之前；停用 = 列表末尾），列表恒为"启用组在前、
 * 停用组在后"；↑↓ 仅组内移动（跨组边界禁用）；新城市 = 启用态插入
 * 启用组末尾。所有改动即时写 store（弹窗模块 notify 即时生效）。
 *
 * 添加对话框：底部 确定/取消；三行——名称（自定义，未动过时随所选城市
 * 自动填充）；IANA = 区域下拉 + 城市可编辑下拉（手动输入仅用于筛选，
 * 确定时必须与某候选完全匹配——"只能点选候选确定城市"）；UTC 只读行
 * （IANA 确定后自动显示 UTC±HH:MM）。
 */

#include "worldclock.h"
#include "worldclock-module.h"
#include "../../panel-plugin/settings-store.h"
#include "../../panel-plugin/format-row.h"
#include <gtk/gtk.h>
#include <glib/gi18n.h>

/* ── 区块状态 ───────────────────────────────────────────────────── */

typedef struct
{
    CalSettingsStore *store;    /* 引用（区块销毁时解） */
    GtkWidget *treeview;
    GtkListStore *model;        /* 列：0 启用 / 1 名称 / 2 IANA / 3 UTC 偏移 */
    GtkWidget *btn_add, *btn_del, *btn_up, *btn_down;
    GPtrArray *zones;           /* 候选表（区块生命周期缓存） */
} CalWcSettingsState;

/* 读一行启用标志 */
static gboolean
wc_settings_row_enabled (CalWcSettingsState *state, GtkTreeIter *iter)
{
    gboolean enabled = TRUE;

    gtk_tree_model_get (GTK_TREE_MODEL (state->model), iter, 0, &enabled, -1);
    return enabled;
}

static void wc_settings_buttons_update (CalWcSettingsState *state);

static void
wc_settings_state_free (gpointer data)
{
    CalWcSettingsState *state = data;

    g_ptr_array_unref (state->zones);
    g_clear_object (&state->store);
    g_slice_free (CalWcSettingsState, state);
}

/* store → 列表模型（仅区块构建时的初始填充）。**不做 store 反向同步**
 * （批次 L，与节日选择/弹窗布局列表完全一致）：本区块是该值唯一写入者，
 * 自身操作直接改模型；外部 xfconf 编辑的兜底 = 重开对话框/重载面板。
 * 历史：批次 D 曾加防御性监听（持久化路径两度出问题的伤疤）+ 批次 H
 * 的回显抑制——J 改单字符串根治后两者一并移除。弹窗模块的 store 监听
 * 保留（常驻视图，性质不同）。
 * 填充做稳定分段（启用组在前、停用组在后，两组各保相对序）——对非规范
 * 存储序（手工 xfconf 编辑）稳健，规范存储序下为无操作。 */
static void
wc_settings_refresh (CalWcSettingsState *state)
{
    GtkTreeIter iter;
    const gchar *encoded;
    GPtrArray *entries;
    guint i;
    gint pass;

    gtk_list_store_clear (state->model);
    encoded = cal_settings_store_get_worldclock_cities (state->store);
    entries = cal_worldclock_entries_parse (encoded);
    /* 两遍填充 = 稳定分区：先启用组、后停用组 */
    for (pass = 0; pass < 2; pass++)
    {
        for (i = 0; i < entries->len; i++)
        {
            CalWorldclockEntry *entry = g_ptr_array_index (entries, i);
            gchar *offset;

            if ((pass == 0) != entry->enabled)
                continue;
            offset = cal_worldclock_utc_offset_string (entry->tz_id, NULL);
            gtk_list_store_append (state->model, &iter);
            gtk_list_store_set (state->model, &iter,
                                0, entry->enabled, 1, entry->name,
                                2, entry->tz_id,
                                3, offset != NULL ? offset : "—", -1);
            g_free (offset);
        }
    }
    g_ptr_array_unref (entries);
}

/* 列表模型 → store（所有按钮操作的共同出口）。列表恒为规范段序
 * （勾选/添加路径实时移行），按行序直写即可 */
static void
wc_settings_commit (CalWcSettingsState *state)
{
    GtkTreeIter iter;
    gboolean valid;
    GPtrArray *entries = cal_worldclock_entries_new ();
    gchar *encoded;

    valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (state->model),
                                           &iter);
    while (valid)
    {
        CalWorldclockEntry *entry = g_slice_new0 (CalWorldclockEntry);

        gtk_tree_model_get (GTK_TREE_MODEL (state->model), &iter,
                            0, &entry->enabled, 1, &entry->name,
                            2, &entry->tz_id, -1);
        g_ptr_array_add (entries, entry);
        valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (state->model),
                                          &iter);
    }
    encoded = cal_worldclock_entries_encode (entries);
    g_ptr_array_unref (entries);

    cal_settings_store_set_worldclock_cities (state->store, encoded);
    g_free (encoded);
}

/* 移到所属新组末尾（阶段 10）：停用 = 列表末尾；启用 = 首个停用行之前
 * （无停用行 = 列表末尾）。iter 随行引用自动跟随 */
static void
wc_settings_move_to_group_end (CalWcSettingsState *state,
                               GtkTreeIter *iter, gboolean enabled)
{
    GtkTreeIter scan, target;
    gboolean valid, have_target = FALSE;

    if (!enabled)
    {
        gtk_list_store_move_before (state->model, iter, NULL);
        return;
    }
    valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (state->model),
                                           &scan);
    while (valid)
    {
        if (!wc_settings_row_enabled (state, &scan))
        {
            target = scan;
            have_target = TRUE;
            break;
        }
        valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (state->model),
                                          &scan);
    }
    if (have_target)
        gtk_list_store_move_before (state->model, iter, &target);
    else
        gtk_list_store_move_before (state->model, iter, NULL);
}

/* 勾选切换：翻标志 → 移到所属新组末尾 → 提交（弹窗 notify 即时生效） */
static void
wc_settings_enabled_toggled (GtkCellRendererToggle *cell,
                             gchar *path_str, gpointer user_data)
{
    CalWcSettingsState *state = user_data;
    GtkTreeIter iter, moved;
    GtkTreePath *path;

    (void) cell;
    path = gtk_tree_path_new_from_string (path_str);
    if (!gtk_tree_model_get_iter (GTK_TREE_MODEL (state->model), &iter, path))
    {
        gtk_tree_path_free (path);
        return;
    }
    gtk_tree_path_free (path);

    gtk_list_store_set (state->model, &iter, 0,
                        !wc_settings_row_enabled (state, &iter), -1);
    moved = iter;
    wc_settings_move_to_group_end (state, &moved,
                                   wc_settings_row_enabled (state, &moved));
    /* 恢复选中（选中行随 iter 跟随，但敏感态须显式刷新，批次 K 同源） */
    gtk_tree_selection_select_iter (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        &moved);
    wc_settings_buttons_update (state);
    wc_settings_commit (state);
}

/* 选中行（无选中 → FALSE） */
static gboolean
wc_settings_selected (CalWcSettingsState *state, GtkTreeIter *iter)
{
    GtkTreeSelection *sel =
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview));

    return gtk_tree_selection_get_selected (sel, NULL, iter);
}

/* ── 按钮动作 ───────────────────────────────────────────────────── */

static void
wc_settings_remove (GtkButton *button, gpointer user_data)
{
    CalWcSettingsState *state = user_data;
    GtkTreeIter iter;

    (void) button;
    if (!wc_settings_selected (state, &iter))
        return;
    gtk_list_store_remove (state->model, &iter);
    /* 删除后不自动选中（批次 M 用户定稿）：GTK 会对被删选中行做修复性
     * 重选邻近行，显式清空为"无选中"态 */
    gtk_tree_selection_unselect_all (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)));
    wc_settings_commit (state);
}

static void
wc_settings_move (CalWcSettingsState *state, gint delta)
{
    GtkTreeIter iter, other;
    GtkTreePath *path;

    if (!wc_settings_selected (state, &iter))
        return;
    path = gtk_tree_model_get_path (GTK_TREE_MODEL (state->model), &iter);
    if (delta < 0)
        gtk_tree_path_prev (path);
    else
        gtk_tree_path_next (path);
    if (!gtk_tree_model_get_iter (GTK_TREE_MODEL (state->model), &other, path))
    {
        gtk_tree_path_free (path);
        return;                     /* 已在端点（按钮本应置灰，双保险） */
    }
    gtk_tree_path_free (path);
    /* 阶段 10：↑↓ 仅组内移动（相邻行启用标志不同 = 组边界，按钮本应
     * 置灰，双保险拦截） */
    if (wc_settings_row_enabled (state, &iter)
        != wc_settings_row_enabled (state, &other))
        return;
    gtk_list_store_swap (state->model, &iter, &other);
    /* 交换后 iter 仍指向被移动行（位置已变）——恢复选中（批次 G）；
     * 选中行随行引用自动跟随、select_iter 不会再发 changed 信号，
     * 敏感态须显式刷新（批次 K：移到端点后 ↑/↓ 不置灰） */
    gtk_tree_selection_select_iter (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        &iter);
    wc_settings_buttons_update (state);
    wc_settings_commit (state);
}

static void
wc_settings_up (GtkButton *button, gpointer user_data)
{
    (void) button;
    wc_settings_move (user_data, -1);
}

static void
wc_settings_down (GtkButton *button, gpointer user_data)
{
    (void) button;
    wc_settings_move (user_data, +1);
}

/* 组内边界刷新按钮态（阶段 10）：↑ 禁 = 已在启用组（或停用组）首行
 * （前一行启用标志不同或不存在）；↓ 禁 = 已在组末行；无选中仅"添加"
 * 可用（删除也禁） */
static void
wc_settings_buttons_update (CalWcSettingsState *state)
{
    GtkTreeIter iter;
    gboolean have = wc_settings_selected (state, &iter);
    gboolean first_in_group = TRUE, last_in_group = TRUE;

    if (have)
    {
        GtkTreePath *path =
            gtk_tree_model_get_path (GTK_TREE_MODEL (state->model), &iter);
        GtkTreePath *probe;
        GtkTreeIter other;
        gboolean my_flag = wc_settings_row_enabled (state, &iter);

        probe = gtk_tree_path_copy (path);
        if (gtk_tree_path_prev (probe)
            && gtk_tree_model_get_iter (GTK_TREE_MODEL (state->model),
                                        &other, probe))
        {
            first_in_group = wc_settings_row_enabled (state, &other) != my_flag;
        }
        gtk_tree_path_free (probe);

        probe = gtk_tree_path_copy (path);
        gtk_tree_path_next (probe);
        if (gtk_tree_model_get_iter (GTK_TREE_MODEL (state->model),
                                     &other, probe))
        {
            last_in_group = wc_settings_row_enabled (state, &other) != my_flag;
        }
        gtk_tree_path_free (probe);
        gtk_tree_path_free (path);
    }
    gtk_widget_set_sensitive (state->btn_del, have);
    gtk_widget_set_sensitive (state->btn_up, have && !first_in_group);
    gtk_widget_set_sensitive (state->btn_down, have && !last_in_group);
}

static void
wc_settings_on_selection (GtkTreeSelection *sel, gpointer user_data)
{
    (void) sel;
    wc_settings_buttons_update (user_data);
}

/* ── 添加对话框 ─────────────────────────────────────────────────── */

typedef struct
{
    CalWcSettingsState *parent; /* 区块状态（提交用） */
    GPtrArray *zones;           /* 本区域候选（借用 parent->zones 过滤） */
    GtkWidget *name_entry;
    GtkWidget *region_combo;
    GtkWidget *city_combo;
    GtkWidget *utc_entry;
    GtkWidget *hint_label;
    gboolean name_touched;      /* 用户改过名称后不再自动填充 */
} WcAddDialog;

/* 城市显示名 → 完整 IANA id（空格还原 '_'；区域前缀拼回） */
static gchar *
wc_add_city_to_tz (const gchar *region, const gchar *city_display)
{
    gchar *city_id = g_strdup (city_display);

    g_strdelimit (city_id, " ", '_');
    return g_strdup_printf ("%s/%s", region, city_id);
}

/* 当前输入在区域候选中的精确匹配（"只能点选候选"的唯一通道）。
 * 返回借用指针（zones 归区块所有）；region 由调用方分配并释放 */
static CalWorldclockZone *
wc_add_match_city (WcAddDialog *dlg, const gchar *region,
                   const gchar *city_text)
{
    guint i;

    if (region == NULL || city_text == NULL || *city_text == '\0')
        return NULL;

    for (i = 0; i < dlg->parent->zones->len; i++)
    {
        CalWorldclockZone *z = g_ptr_array_index (dlg->parent->zones, i);

        if (g_strcmp0 (z->region, region) == 0
            && g_strcmp0 (z->city, city_text) == 0)
            return z;
    }
    return NULL;
}

/* 城市（或筛选文本）变化：精确命中 → UTC 行更新 + 名称自动填充；
 * 未命中 → 清空 UTC 行并给出候选提示 */
static void
wc_add_city_changed (GtkEditable *entry, gpointer user_data)
{
    WcAddDialog *dlg = user_data;
    CalWorldclockZone *zone;
    gchar *offset;
    gchar *region = gtk_combo_box_text_get_active_text (
        GTK_COMBO_BOX_TEXT (dlg->region_combo));

    zone = wc_add_match_city (dlg, region,
                              gtk_entry_get_text (GTK_ENTRY (entry)));
    g_free (region);
    if (zone == NULL)
    {
        gtk_entry_set_text (GTK_ENTRY (dlg->utc_entry), "");
        if (gtk_entry_get_text (GTK_ENTRY (entry))[0] != '\0')
            gtk_label_set_text (GTK_LABEL (dlg->hint_label),
                                _ ("Select a city from the dropdown candidates"));
        else
            gtk_label_set_text (GTK_LABEL (dlg->hint_label), "");
        return;
    }

    gtk_label_set_text (GTK_LABEL (dlg->hint_label), "");
    offset = cal_worldclock_utc_offset_string (zone->tz_id, NULL);
    gtk_entry_set_text (GTK_ENTRY (dlg->utc_entry),
                        offset != NULL ? offset : "—");
    g_free (offset);

    /* 名称未动过时自动填充城市显示名末段（如 Kathmandu / Buenos Aires） */
    if (!dlg->name_touched)
    {
        const gchar *last = strrchr (zone->city, '/');

        gtk_entry_set_text (GTK_ENTRY (dlg->name_entry),
                            last != NULL ? last + 1 : zone->city);
    }
}

static void
wc_add_region_changed (GtkComboBox *combo, gpointer user_data)
{
    WcAddDialog *dlg = user_data;
    gchar *region;
    guint i;
    GtkWidget *entry;

    (void) combo;
    region = gtk_combo_box_text_get_active_text (
        GTK_COMBO_BOX_TEXT (dlg->region_combo));

    /* 重建城市候选（区域内全量；后续输入仅作筛选）。
     * 城市候选挂在 entry 的两个 handler 上，换区域只需重填模型 */
    gtk_combo_box_text_remove_all (GTK_COMBO_BOX_TEXT (dlg->city_combo));
    for (i = 0; i < dlg->parent->zones->len; i++)
    {
        CalWorldclockZone *z = g_ptr_array_index (dlg->parent->zones, i);

        if (g_strcmp0 (z->region, region) == 0)
            gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (dlg->city_combo),
                                            z->city);
    }
    g_free (region);

    /* 区域已定 → 城市下拉启用（批次 F 修复：选区域后仍禁用的回归）；
     * 清除选择（回"无"）则重新禁用 */
    gtk_widget_set_sensitive (dlg->city_combo, region != NULL);

    gtk_entry_set_text (GTK_ENTRY (dlg->utc_entry), "");
    gtk_label_set_text (GTK_LABEL (dlg->hint_label), "");

    /* 触发一次校验（UTC 行/提示同步） */
    entry = gtk_bin_get_child (GTK_BIN (dlg->city_combo));
    wc_add_city_changed (GTK_EDITABLE (entry), dlg);
}

/* 手动输入仅用于筛选：输入变化 → 重排城市候选（含筛选子集） */
static void
wc_add_city_filter (GtkEditable *entry, gpointer user_data)
{
    WcAddDialog *dlg = user_data;
    const gchar *text = gtk_entry_get_text (GTK_ENTRY (entry));
    gchar *region;
    guint i;

    region = gtk_combo_box_text_get_active_text (
        GTK_COMBO_BOX_TEXT (dlg->region_combo));
    if (region == NULL)
        return;

    g_signal_handlers_block_by_func (dlg->city_combo,
                                     wc_add_city_filter, dlg);
    gtk_combo_box_text_remove_all (GTK_COMBO_BOX_TEXT (dlg->city_combo));
    for (i = 0; i < dlg->parent->zones->len; i++)
    {
        CalWorldclockZone *z = g_ptr_array_index (dlg->parent->zones, i);
        gchar *fold_text, *fold_city;

        if (g_strcmp0 (z->region, region) != 0)
            continue;
        if (*text != '\0')
        {
            fold_text = g_utf8_casefold (text, -1);
            fold_city = g_utf8_casefold (z->city, -1);
            if (strstr (fold_city, fold_text) == NULL)
            {
                g_free (fold_text);
                g_free (fold_city);
                continue;
            }
            g_free (fold_text);
            g_free (fold_city);
        }
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (dlg->city_combo),
                                        z->city);
    }
    g_signal_handlers_unblock_by_func (dlg->city_combo,
                                       wc_add_city_filter, dlg);
    g_free (region);
}

static void
wc_add_name_changed (GtkEditable *entry, gpointer user_data)
{
    WcAddDialog *dlg = user_data;

    (void) entry;
    dlg->name_touched = TRUE;
}

/* 添加对话框：确定 = 校验后追加到列表最底行并写 store */
static void
wc_settings_add (GtkButton *button, gpointer user_data)
{
    CalWcSettingsState *state = user_data;
    WcAddDialog dlg;
    GtkWidget *dialog, *grid, *label;
    GtkTreeIter iter;
    gchar *tz_id = NULL;
    const gchar *city_text;
    gchar *region = NULL;

    (void) button;
    dialog = gtk_dialog_new_with_buttons (_ ("Add World Time"),
                                          GTK_WINDOW (gtk_widget_get_toplevel (GTK_WIDGET (button))),
                                          GTK_DIALOG_MODAL |
                                          GTK_DIALOG_DESTROY_WITH_PARENT,
                                          _ ("_Cancel"), GTK_RESPONSE_CANCEL,
                                          _ ("_OK"), GTK_RESPONSE_OK,
                                          NULL);
    grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
    gtk_container_set_border_width (GTK_CONTAINER (grid), 12);
    gtk_box_pack_start (GTK_BOX (
        gtk_dialog_get_content_area (GTK_DIALOG (dialog))), grid,
        TRUE, TRUE, 0);

    dlg.parent = state;
    dlg.name_touched = FALSE;

    /* 行 1：名称 */
    label = gtk_label_new (_ ("Name:"));
    gtk_widget_set_halign (label, GTK_ALIGN_END);
    dlg.name_entry = gtk_entry_new ();
    gtk_widget_set_hexpand (dlg.name_entry, TRUE);
    gtk_grid_attach (GTK_GRID (grid), label, 0, 0, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), dlg.name_entry, 1, 0, 1, 1);
    g_signal_connect (dlg.name_entry, "changed",
                      G_CALLBACK (wc_add_name_changed), &dlg);

    /* 行 2：IANA = 区域下拉 + 城市可编辑下拉（区域未定前城市禁用） */
    label = gtk_label_new (_ ("IANA:"));
    gtk_widget_set_halign (label, GTK_ALIGN_END);
    dlg.region_combo = gtk_combo_box_text_new ();
    dlg.city_combo = gtk_combo_box_text_new_with_entry ();
    gtk_widget_set_hexpand (dlg.city_combo, TRUE);
    gtk_grid_attach (GTK_GRID (grid), label, 0, 1, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), dlg.region_combo, 1, 1, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), dlg.city_combo, 2, 1, 1, 1);
    {
        gchar **regions = cal_worldclock_zones_regions (state->zones);
        guint i;

        for (i = 0; regions[i] != NULL; i++)
            gtk_combo_box_text_append_text (
                GTK_COMBO_BOX_TEXT (dlg.region_combo), regions[i]);
        g_strfreev (regions);
    }
    gtk_widget_set_sensitive (dlg.city_combo, FALSE);
    g_signal_connect (dlg.region_combo, "changed",
                      G_CALLBACK (wc_add_region_changed), &dlg);
    {
        GtkWidget *city_entry = gtk_bin_get_child (GTK_BIN (dlg.city_combo));

        /* 输入仅筛选；精确匹配才确定（点选候选后文本=显示名 → 命中） */
        g_signal_connect (city_entry, "changed",
                          G_CALLBACK (wc_add_city_filter), &dlg);
        g_signal_connect (city_entry, "changed",
                          G_CALLBACK (wc_add_city_changed), &dlg);
    }

    /* 行 3：UTC 偏移量（只读；IANA 确定后自动显示） */
    label = gtk_label_new (_ ("UTC:"));
    gtk_widget_set_halign (label, GTK_ALIGN_END);
    dlg.utc_entry = gtk_entry_new ();
    gtk_editable_set_editable (GTK_EDITABLE (dlg.utc_entry), FALSE);
    gtk_widget_set_hexpand (dlg.utc_entry, TRUE);
    gtk_grid_attach (GTK_GRID (grid), label, 0, 2, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), dlg.utc_entry, 1, 2, 2, 1);

    /* 行内提示（未选候选/名称为空等） */
    dlg.hint_label = gtk_label_new ("");
    gtk_widget_set_halign (dlg.hint_label, GTK_ALIGN_START);
    gtk_grid_attach (GTK_GRID (grid), dlg.hint_label, 0, 3, 3, 1);

    gtk_widget_show_all (dialog);
    while (gtk_dialog_run (GTK_DIALOG (dialog)) == GTK_RESPONSE_OK)
    {
        const gchar *name = gtk_entry_get_text (GTK_ENTRY (dlg.name_entry));
        CalWorldclockZone *zone;

        g_free (region);
        region = gtk_combo_box_text_get_active_text (
            GTK_COMBO_BOX_TEXT (dlg.region_combo));
        city_text = gtk_entry_get_text (GTK_ENTRY (
            gtk_bin_get_child (GTK_BIN (dlg.city_combo))));
        zone = wc_add_match_city (&dlg, region, city_text);
        if (zone == NULL)
        {
            gtk_label_set_text (GTK_LABEL (dlg.hint_label),
                                _ ("Select a city from the dropdown candidates"));
            continue;
        }
        if (*name == '\0')
        {
            gtk_label_set_text (GTK_LABEL (dlg.hint_label),
                                _ ("Name cannot be empty"));
            continue;
        }
        tz_id = wc_add_city_to_tz (region, city_text);

        /* 插入启用组末尾（阶段 10：新城市 = 启用态；首个停用行之前，
         * 无停用行则列表末尾）；UTC 偏移量即时计算（批次 K：添加路径
         * 不走 refresh，写 "—" 要重开设置才显示）；新城市自动选中并
         * 滚动到可见（批次 M 用户定稿：新增的焦点应落在新行上） */
        {
            gchar *offset = cal_worldclock_utc_offset_string (tz_id, NULL);
            GtkTreeIter scan, target;
            gboolean valid, have_target = FALSE;
            GtkTreePath *path;

            valid = gtk_tree_model_get_iter_first (
                GTK_TREE_MODEL (state->model), &scan);
            while (valid)
            {
                if (!wc_settings_row_enabled (state, &scan))
                {
                    target = scan;
                    have_target = TRUE;
                    break;
                }
                valid = gtk_tree_model_iter_next (
                    GTK_TREE_MODEL (state->model), &scan);
            }
            if (have_target)
                gtk_list_store_insert_before (state->model, &iter, &target);
            else
                gtk_list_store_append (state->model, &iter);
            gtk_list_store_set (state->model, &iter, 0, TRUE, 1, name, 2,
                                tz_id, 3, offset != NULL ? offset : "—", -1);
            g_free (offset);
            gtk_tree_selection_select_iter (
                gtk_tree_view_get_selection (
                    GTK_TREE_VIEW (state->treeview)),
                &iter);
            path = gtk_tree_model_get_path (GTK_TREE_MODEL (state->model),
                                            &iter);
            gtk_tree_view_scroll_to_cell (GTK_TREE_VIEW (state->treeview),
                                          path, NULL, TRUE, 1.0, 0.0);
            gtk_tree_path_free (path);
        }
        wc_settings_commit (state);
        g_free (tz_id);
        break;
    }
    gtk_widget_destroy (dialog);
}

/* 空白区域点击：清除选中（批次 M 用户定稿——覆盖 GTK 点击空区自动
 * 选中首行的行为）；返回 TRUE 拦截默认处理 */
static gboolean
wc_settings_view_button_press (GtkWidget *view, GdkEventButton *event,
                               gpointer user_data)
{
    GtkTreePath *path = NULL;

    (void) user_data;
    if (event->type == GDK_BUTTON_PRESS && event->button == GDK_BUTTON_PRIMARY)
    {
        gtk_tree_view_get_path_at_pos (GTK_TREE_VIEW (view),
                                       (gint) event->x, (gint) event->y,
                                       &path, NULL, NULL, NULL);
        if (path == NULL)
        {
            gtk_tree_selection_unselect_all (
                gtk_tree_view_get_selection (GTK_TREE_VIEW (view)));
            return TRUE;
        }
        gtk_tree_path_free (path);
    }
    return FALSE;
}

/* 每行城市数下拉（批次 M 补齐 B-3 缺失实现；弹窗模块已监听
 * worldclock-per-row 实时重排） */
static void
wc_settings_per_row_changed (GtkComboBox *combo, gpointer user_data)
{
    CalSettingsStore *store = user_data;

    cal_settings_store_set_worldclock_per_row (
        store, gtk_combo_box_get_active (combo) + 1);
}

/* ── 区块组装 ───────────────────────────────────────────────────── */

GtkWidget *
cal_worldclock_create_settings_block (CalSettingsStore *store)
{
    CalWcSettingsState *state = g_slice_new0 (CalWcSettingsState);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *listrow = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *btns = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
    GtkTreeViewColumn *col;
    GtkCellRenderer *cell;
    struct { const gchar *label; GCallback cb; } defs[] = {
        { "+", G_CALLBACK (wc_settings_add) },
        { "−", G_CALLBACK (wc_settings_remove) },
        { "↑", G_CALLBACK (wc_settings_up) },
        { "↓", G_CALLBACK (wc_settings_down) },
    };
    guint k;

    state->store = g_object_ref (store);
    state->zones = cal_worldclock_load_zone_table ();
    state->model = gtk_list_store_new (4, G_TYPE_BOOLEAN, G_TYPE_STRING,
                                       G_TYPE_STRING, G_TYPE_STRING);
    state->treeview = gtk_tree_view_new_with_model (
        GTK_TREE_MODEL (state->model));

    /* 启用勾选列（阶段 10）：勾选切换 = 显示/隐藏该城市（配置保留） */
    cell = gtk_cell_renderer_toggle_new ();
    g_signal_connect (G_OBJECT (cell), "toggled",
                      G_CALLBACK (wc_settings_enabled_toggled), state);
    col = gtk_tree_view_column_new_with_attributes (_ ("Enabled"), cell,
                                                    "active", 0, NULL);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);

    cell = gtk_cell_renderer_text_new ();
    col = gtk_tree_view_column_new_with_attributes (_ ("Name"), cell,
                                                    "text", 1, NULL);
    gtk_tree_view_column_set_expand (col, TRUE);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);
    col = gtk_tree_view_column_new_with_attributes (_ ("IANA time zone"), cell,
                                                    "text", 2, NULL);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);
    col = gtk_tree_view_column_new_with_attributes (_ ("UTC offset"), cell,
                                                    "text", 3, NULL);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);
    gtk_tree_view_set_headers_visible (GTK_TREE_VIEW (state->treeview), TRUE);

    /* 列表直装（验收调整批次 F10）：无内层滚动容器——TreeView 自然高 =
     * 全部行，内容全展示；溢出由对话框外层整体滚动条承担（设置界面
     * TreeView 一律不自带滚动条） */
    gtk_box_pack_start (GTK_BOX (listrow), state->treeview, TRUE, TRUE, 0);

    for (k = 0; k < G_N_ELEMENTS (defs); k++)
    {
        GtkWidget *b = gtk_button_new_with_label (defs[k].label);

        g_signal_connect (G_OBJECT (b), "clicked", defs[k].cb, state);
        gtk_box_pack_start (GTK_BOX (btns), b, FALSE, FALSE, 0);
        if (k == 0) state->btn_add = b;
        else if (k == 1) state->btn_del = b;
        else if (k == 2) state->btn_up = b;
        else state->btn_down = b;
    }
    gtk_box_pack_start (GTK_BOX (listrow), btns, FALSE, FALSE, 0);

    /* TreeView 最小高 = 对应右侧按钮堆叠高（验收调整批次 F10：各按钮
     * 自然高之和 + 间距；按钮未 show 时 GtkBox 量高跳过子件——批次 H
     * 教训，故逐按钮量算。自然高仍 = 全部行，随条目数量/内容自适应） */
    {
        GList *cb;
        gint sum = 0;
        guint n = 0;

        for (cb = gtk_container_get_children (GTK_CONTAINER (btns));
             cb != NULL; cb = cb->next)
        {
            gint b1;

            gtk_widget_get_preferred_height (GTK_WIDGET (cb->data), NULL, &b1);
            sum += b1;
            n++;
        }
        g_list_free (cb);
        if (n > 0)
            gtk_widget_set_size_request (state->treeview, -1,
                                         sum + 4 * (gint) (n - 1));
    }

    /* 每行城市数 1|2（批次 M 补齐 B-3；阶段 6 U-1 移到列表上方）+
     * 时钟格式同行追加（验收调整批次 F5：默认/自定义 双态，默认
     * "%m-%d %H:%M"；弹窗 tick 间隔随含秒动态判定） */
    {
        GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *label = gtk_label_new (_ ("Cities per row:"));
        GtkWidget *combo = gtk_combo_box_text_new ();

        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (combo), "1");
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (combo), "2");
        gtk_combo_box_set_active (
            GTK_COMBO_BOX (combo),
            cal_settings_store_get_worldclock_per_row (store) - 1);
        g_signal_connect (G_OBJECT (combo), "changed",
                          G_CALLBACK (wc_settings_per_row_changed), store);
        gtk_widget_set_halign (label, GTK_ALIGN_END);
        gtk_box_pack_start (GTK_BOX (row), label, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (row), combo, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (row),
                            cal_format_mode_row_new (store,
                                                     _ ("Clock format:"),
                                                     "worldclock-time-format",
                                                     "worldclock-time-format-mode",
                                                     cal_settings_store_get_default_worldclock_time_format ()),
                            TRUE, TRUE, 0);
        gtk_box_pack_start (GTK_BOX (box), row, FALSE, FALSE, 0);
    }

    gtk_box_pack_start (GTK_BOX (box), listrow, FALSE, FALSE, 0);

    g_signal_connect (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        "changed", G_CALLBACK (wc_settings_on_selection), state);
    g_signal_connect (G_OBJECT (state->treeview), "button-press-event",
                      G_CALLBACK (wc_settings_view_button_press), NULL);
    /* 不监听 store：本区块是该值唯一写入者（批次 L，与节日类型/弹窗布局
     * 列表一致；外部编辑兜底 = 重开对话框/重载面板） */

    wc_settings_refresh (state);
    wc_settings_buttons_update (state);
    g_object_set_data_full (G_OBJECT (box), "cal-wc-settings", state,
                            wc_settings_state_free);
    return box;
}
