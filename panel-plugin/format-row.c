/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/format-row.c - "默认/自定义"双态格式行实现（见 format-row.h）
 */

#include "format-row.h"

#include <glib/gi18n.h>

/* mode id（与 settings-store 各 *-mode 键值一致） */
#define MODE_ID_DEFAULT "default"
#define MODE_ID_CUSTOM  "custom"

typedef struct
{
    CalSettingsStore *store;
    gchar *value_prop;          /* store 值键属性名 */
    gchar *mode_prop;           /* store mode 属性名 */
    gchar *default_format;      /* 内置默认格式串（默认态回显） */
    GtkWidget *combo;
    GtkWidget *entry;
    guint updating;             /* 程序性回填抑制反向写入 */
} CalFormatRowState;

static void
format_row_state_free (gpointer data)
{
    CalFormatRowState *state = data;

    g_clear_object (&state->store);
    g_free (state->value_prop);
    g_free (state->mode_prop);
    g_free (state->default_format);
    g_slice_free (CalFormatRowState, state);
}

/* store → 行回填（下拉选中项、输入框内容与置灰态） */
static void
format_row_sync (CalFormatRowState *state)
{
    gchar *mode = NULL;
    gchar *value = NULL;
    gboolean custom;

    g_object_get (G_OBJECT (state->store),
                  state->mode_prop, &mode,
                  state->value_prop, &value,
                  NULL);
    custom = g_strcmp0 (mode, MODE_ID_CUSTOM) == 0;

    state->updating++;
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (state->combo),
                                 custom ? MODE_ID_CUSTOM : MODE_ID_DEFAULT);
    gtk_entry_set_text (GTK_ENTRY (state->entry),
                        custom ? (value != NULL ? value : "")
                               : state->default_format);
    /* 验收调整（用户定夺）：默认态 = 置灰不可点（同字体行未勾选形态），
     * 非 editable=FALSE 的可点击态 */
    gtk_widget_set_sensitive (state->entry, custom);
    state->updating--;

    g_free (mode);
    g_free (value);
}

/* store notify → 回填。user_data = 行输入框（connect_object 绑定生命周期，
 * 输入框销毁自动断开），state 经数据键取出——勿直传 state 指针（否则
 * connect_object 无法绑生命周期，且 user_data/回调签名类型混淆） */
static void
format_row_on_store_notify (GObject *store, GParamSpec *pspec,
                            GtkWidget *entry)
{
    (void) store;
    (void) pspec;
    format_row_sync (g_object_get_data (G_OBJECT (entry), "cal-format-row"));
}

static void
format_row_combo_changed (GtkComboBox *combo, CalFormatRowState *state)
{
    const gchar *id = gtk_combo_box_get_active_id (combo);

    (void) combo;
    if (state->updating > 0 || id == NULL)
        return;
    /* 写 mode 键即触发 store notify → sync 回填（默认态回显默认串并置灰） */
    g_object_set (G_OBJECT (state->store), state->mode_prop, id, NULL);
}

static void
format_row_entry_changed (GtkEditable *editable, CalFormatRowState *state)
{
    (void) editable;
    if (state->updating > 0)
        return;
    /* 输入框仅自定义态敏感，此处必为自定义模式写值键（mode 不动） */
    g_object_set (G_OBJECT (state->store), state->value_prop,
                  gtk_entry_get_text (GTK_ENTRY (state->entry)), NULL);
}

/* 公共构建：创建 标签/下拉/输入框 并接线；grid/hbox 二选一装配 */
static void
format_row_build (CalSettingsStore *store,
                  const gchar *label_text,
                  const gchar *value_prop,
                  const gchar *mode_prop,
                  const gchar *default_format,
                  GtkGrid *grid, gint row,
                  GtkBox *hbox)
{
    CalFormatRowState *state = g_slice_new0 (CalFormatRowState);
    GtkWidget *label;
    GtkWidget *combo;
    GtkWidget *entry;

    state->store = g_object_ref (store);
    state->value_prop = g_strdup (value_prop);
    state->mode_prop = g_strdup (mode_prop);
    state->default_format = g_strdup (default_format);

    label = gtk_label_new (label_text);
    /* 统一列语义（2026-11-21 对齐改版）：col 1 文案一律左对齐——网格形态
     * 与勾选框文案对齐；hbox 形态自然宽分配下两种对齐无视觉差 */
    gtk_widget_set_halign (label, GTK_ALIGN_START);

    combo = gtk_combo_box_text_new ();
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), MODE_ID_DEFAULT,
                               _("Default"));
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), MODE_ID_CUSTOM,
                               _("Custom"));
    g_signal_connect (G_OBJECT (combo), "changed",
                      G_CALLBACK (format_row_combo_changed), state);

    entry = gtk_entry_new ();
    gtk_entry_set_width_chars (GTK_ENTRY (entry), 14);      /* U-1：同行缩小 */
    gtk_widget_set_hexpand (entry, TRUE);
    g_signal_connect (G_OBJECT (entry), "changed",
                      G_CALLBACK (format_row_entry_changed), state);
    state->combo = combo;
    state->entry = entry;

    /* 状态与 store notify 挂在输入框上（行销毁即释放/断开；
     * connect_object 要求 GObject user_data——批次 D/I 教训的合规用法） */
    g_object_set_data_full (G_OBJECT (entry), "cal-format-row", state,
                            format_row_state_free);
    {
        gchar *detail = g_strdup_printf ("notify::%s", mode_prop);

        g_signal_connect_object (G_OBJECT (store), detail,
                                 G_CALLBACK (format_row_on_store_notify),
                                 entry, 0);
        g_free (detail);
        detail = g_strdup_printf ("notify::%s", value_prop);
        g_signal_connect_object (G_OBJECT (store), detail,
                                 G_CALLBACK (format_row_on_store_notify),
                                 entry, 0);
        g_free (detail);
    }

    if (grid != NULL)
    {
        gtk_grid_attach (grid, label, 1, row, 1, 1);
        gtk_grid_attach (grid, combo, 2, row, 1, 1);
        gtk_grid_attach (grid, entry, 3, row, 1, 1);
    }
    else
    {
        gtk_box_pack_start (hbox, label, FALSE, FALSE, 0);
        gtk_box_pack_start (hbox, combo, FALSE, FALSE, 0);
        gtk_box_pack_start (hbox, entry, TRUE, TRUE, 0);
    }

    /* 初始回填（store notify 仅在属性变化时触发，构建态必须主动同步一次
     * ——缺失即下拉/输入框全空，用户验收实测） */
    format_row_sync (state);
}

GtkWidget *
cal_format_mode_row_new (CalSettingsStore *store,
                         const gchar      *label_text,
                         const gchar      *value_prop,
                         const gchar      *mode_prop,
                         const gchar      *default_format)
{
    GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);

    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    format_row_build (store, label_text, value_prop, mode_prop,
                      default_format, NULL, 0, GTK_BOX (hbox));
    return hbox;
}

void
cal_format_mode_row_attach (CalSettingsStore *store,
                            const gchar      *label_text,
                            const gchar      *value_prop,
                            const gchar      *mode_prop,
                            const gchar      *default_format,
                            GtkGrid          *grid,
                            gint              row,
                            GtkWidget       **entry_out)
{
    g_return_if_fail (CAL_IS_SETTINGS_STORE (store));
    g_return_if_fail (GTK_IS_GRID (grid));
    format_row_build (store, label_text, value_prop, mode_prop,
                      default_format, grid, row, NULL);
    if (entry_out != NULL)
        *entry_out = gtk_grid_get_child_at (grid, 3, row);   /* 行内输入框 */
}
