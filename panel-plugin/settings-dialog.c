/*
 * panel-plugin/settings-dialog.c - 设置对话框实现
 *
 * 布局（XfceTitledDialog，单页"外观"）：
 *   显示格式:   [预设下拉]        ← 预设选取回填输入框
 *               [格式串输入框]    ← 手输/修改即写 store（自定义）
 *   [x] 显示悬浮提示
 *   悬浮提示格式: [预设下拉]
 *               [格式串输入框]
 * 所有变更即时生效（store → xfconf；store notify → 面板按钮）。
 */

#include "settings-dialog.h"

#include <libxfce4ui/libxfce4ui.h>

#include "core/format.h"

#define CUSTOM_COMBO_ID "custom"

struct _CalSettingsDialog
{
    XfcePanelPlugin *plugin;
    CalSettingsStore *store;    /* g_object_ref 持有 */
    CalSettingsDialog **owner;  /* 所有者的指针槽位（&plugin->dialog），销毁时回置 NULL */
    GtkWidget *dialog;

    GtkWidget *format_combo;
    GtkWidget *format_entry;
    GtkWidget *tooltip_check;
    GtkWidget *tooltip_combo;
    GtkWidget *tooltip_entry;

    guint updating;             /* 程序性回填 UI 时抑制反向写入 */
};

static GtkWidget *
cal_settings_dialog_combo_of (CalSettingsDialog *dialog,
                              gboolean tooltip)
{
    return tooltip ? dialog->tooltip_combo : dialog->format_combo;
}

static GtkWidget *
cal_settings_dialog_entry_of (CalSettingsDialog *dialog,
                              gboolean tooltip)
{
    return tooltip ? dialog->tooltip_entry : dialog->format_entry;
}

static void
cal_settings_dialog_write_format (CalSettingsDialog *dialog,
                                  gboolean tooltip,
                                  const gchar *format)
{
    if (tooltip)
        g_object_set (G_OBJECT (dialog->store), "tooltip-format", format, NULL);
    else
        g_object_set (G_OBJECT (dialog->store), "format", format, NULL);
}

/* 按格式串同步下拉选择：匹配预设则选中，否则选中"自定义" */
static void
cal_settings_dialog_sync_combo (CalSettingsDialog *dialog,
                                gboolean tooltip,
                                const gchar *format)
{
    const CalFormatPreset *presets;
    const gchar *active_id = CUSTOM_COMBO_ID;
    gsize n = 0, i;

    presets = cal_format_get_presets (&n);
    for (i = 0; i < n; i++)
    {
        if (g_strcmp0 (presets[i].format, format) == 0)
        {
            active_id = presets[i].id;
            break;
        }
    }

    dialog->updating++;
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (cal_settings_dialog_combo_of (dialog, tooltip)),
                                 active_id);
    dialog->updating--;
}

/* store → UI（构建与每次 show 时调用） */
static void
cal_settings_dialog_sync (CalSettingsDialog *dialog)
{
    dialog->updating++;
    gtk_entry_set_text (GTK_ENTRY (dialog->format_entry),
                        cal_settings_store_get_format (dialog->store));
    gtk_entry_set_text (GTK_ENTRY (dialog->tooltip_entry),
                        cal_settings_store_get_tooltip_format (dialog->store));
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (dialog->tooltip_check),
                                  cal_settings_store_get_tooltip_enabled (dialog->store));
    dialog->updating--;

    cal_settings_dialog_sync_combo (dialog, FALSE,
                                    cal_settings_store_get_format (dialog->store));
    cal_settings_dialog_sync_combo (dialog, TRUE,
                                    cal_settings_store_get_tooltip_format (dialog->store));
}

static void
cal_settings_dialog_combo_changed (GtkComboBox *combo,
                                   CalSettingsDialog *dialog)
{
    gboolean tooltip = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (combo), "cal-tooltip-row"));
    const gchar *id;
    const CalFormatPreset *preset;

    if (dialog->updating > 0)
        return;

    id = gtk_combo_box_get_active_id (combo);
    preset = cal_format_lookup_preset (id);
    if (preset == NULL)
        return;                     /* 选择"自定义"：保留输入框现值供编辑 */

    dialog->updating++;             /* entry 回填时抑制其 changed 处理 */
    gtk_entry_set_text (GTK_ENTRY (cal_settings_dialog_entry_of (dialog, tooltip)),
                        preset->format);
    dialog->updating--;

    cal_settings_dialog_write_format (dialog, tooltip, preset->format);
}

static void
cal_settings_dialog_entry_changed (GtkEditable *editable,
                                   CalSettingsDialog *dialog)
{
    gboolean tooltip = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (editable), "cal-tooltip-row"));
    const gchar *text;

    if (dialog->updating > 0)
        return;

    text = gtk_entry_get_text (GTK_ENTRY (editable));
    cal_settings_dialog_write_format (dialog, tooltip, text);
    cal_settings_dialog_sync_combo (dialog, tooltip, text);
}

static void
cal_settings_dialog_tooltip_toggled (GtkToggleButton *check,
                                     CalSettingsDialog *dialog)
{
    if (dialog->updating > 0)
        return;

    g_object_set (G_OBJECT (dialog->store), "tooltip-enabled",
                  gtk_toggle_button_get_active (check), NULL);
}

/* store → UI：xfconf 侧变化（含其他编辑器）反向同步到打开中的对话框 */
static void
cal_settings_dialog_on_notify (GObject *object,
                               GParamSpec *pspec,
                               CalSettingsDialog *dialog)
{
    (void) object;
    (void) pspec;

    if (dialog->dialog != NULL)
        cal_settings_dialog_sync (dialog);
}

static void
cal_settings_dialog_on_response (GtkDialog *dlg,
                                 gint response_id,
                                 CalSettingsDialog *dialog)
{
    (void) dialog;

    /* 方案 A：关闭即销毁（销毁回调统一完成所有者回置与释放） */
    if (response_id == GTK_RESPONSE_CLOSE)
        gtk_widget_destroy (GTK_WIDGET (dlg));
}

static void
cal_settings_dialog_on_destroy (GtkWidget *widget,
                                CalSettingsDialog *dialog)
{
    (void) widget;

    /* GTK 任意销毁路径（点关闭/标题栏 ×/所有者主动 destroy）汇于此：
     * 先回置所有者指针，再释放自身——顺序不可颠倒 */
    if (dialog->owner != NULL)
        *dialog->owner = NULL;

    g_signal_handlers_disconnect_by_data (G_OBJECT (dialog->store), dialog);
    g_object_unref (dialog->store);
    g_slice_free (CalSettingsDialog, dialog);
}

/* 构建"格式"行（预设下拉 + 输入框），tooltip 标记存入控件数据 */
static void
cal_settings_dialog_build_row (CalSettingsDialog *dialog,
                               gboolean tooltip,
                               GtkGrid *grid,
                               gint row,
                               const gchar *label_text)
{
    GtkWidget *label;
    GtkWidget *combo;
    GtkWidget *entry;
    const CalFormatPreset *presets;
    gsize n, i;

    label = gtk_label_new (label_text);
    gtk_widget_set_halign (label, GTK_ALIGN_END);
    gtk_grid_attach (grid, label, 0, row, 1, 1);

    combo = GTK_WIDGET (gtk_combo_box_text_new ());
    g_object_set_data (G_OBJECT (combo), "cal-tooltip-row", GINT_TO_POINTER (tooltip));

    presets = cal_format_get_presets (&n);
    for (i = 0; i < n; i++)
        gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), presets[i].id,
                                   _(presets[i].display_name));
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), CUSTOM_COMBO_ID, _("Custom"));

    g_signal_connect (G_OBJECT (combo), "changed",
                      G_CALLBACK (cal_settings_dialog_combo_changed), dialog);
    gtk_grid_attach (grid, combo, 1, row, 1, 1);

    entry = gtk_entry_new ();
    gtk_entry_set_width_chars (GTK_ENTRY (entry), 24);
    gtk_widget_set_hexpand (entry, TRUE);
    g_object_set_data (G_OBJECT (entry), "cal-tooltip-row", GINT_TO_POINTER (tooltip));
    g_signal_connect (G_OBJECT (entry), "changed",
                      G_CALLBACK (cal_settings_dialog_entry_changed), dialog);
    gtk_grid_attach (grid, entry, 1, row + 1, 1, 1);

    if (tooltip)
    {
        dialog->tooltip_combo = combo;
        dialog->tooltip_entry = entry;
    }
    else
    {
        dialog->format_combo = combo;
        dialog->format_entry = entry;
    }
}

CalSettingsDialog *
cal_settings_dialog_new (XfcePanelPlugin *plugin,
                         CalSettingsStore *store,
                         CalSettingsDialog **owner)
{
    CalSettingsDialog *dialog;
    GtkWidget *grid;
    GtkWidget *content;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    g_return_val_if_fail (owner != NULL, NULL);

    dialog = g_slice_new0 (CalSettingsDialog);
    dialog->plugin = plugin;
    dialog->owner = owner;
    dialog->store = g_object_ref (store);

    dialog->dialog = xfce_titled_dialog_new ();
    gtk_window_set_title (GTK_WINDOW (dialog->dialog), _("Calendar"));
    xfce_titled_dialog_set_subtitle (XFCE_TITLED_DIALOG (dialog->dialog), _("Calendar settings"));
    gtk_window_set_resizable (GTK_WINDOW (dialog->dialog), FALSE);
    gtk_window_set_icon_name (GTK_WINDOW (dialog->dialog), "view-calendar");
    gtk_dialog_add_button (GTK_DIALOG (dialog->dialog), _("_Close"), GTK_RESPONSE_CLOSE);
    gtk_window_set_skip_taskbar_hint (GTK_WINDOW (dialog->dialog), TRUE);

    grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
    gtk_container_set_border_width (GTK_CONTAINER (grid), 12);

    cal_settings_dialog_build_row (dialog, FALSE, GTK_GRID (grid), 0, _("Display format:"));

    dialog->tooltip_check = gtk_check_button_new_with_mnemonic (_("Show _tooltip"));
    gtk_grid_attach (GTK_GRID (grid), dialog->tooltip_check, 0, 2, 2, 1);
    g_signal_connect (G_OBJECT (dialog->tooltip_check), "toggled",
                      G_CALLBACK (cal_settings_dialog_tooltip_toggled), dialog);

    cal_settings_dialog_build_row (dialog, TRUE, GTK_GRID (grid), 3, _("Tooltip format:"));

    content = gtk_dialog_get_content_area (GTK_DIALOG (dialog->dialog));
    gtk_box_pack_start (GTK_BOX (content), grid, TRUE, TRUE, 0);
    gtk_widget_show_all (grid);

    g_signal_connect (G_OBJECT (dialog->dialog), "response",
                      G_CALLBACK (cal_settings_dialog_on_response), dialog);
    g_signal_connect (G_OBJECT (dialog->dialog), "destroy",
                      G_CALLBACK (cal_settings_dialog_on_destroy), dialog);
    g_signal_connect (G_OBJECT (dialog->store), "notify",
                      G_CALLBACK (cal_settings_dialog_on_notify), dialog);

    cal_settings_dialog_sync (dialog);

    return dialog;
}

void
cal_settings_dialog_show (CalSettingsDialog *dialog)
{
    g_return_if_fail (dialog != NULL);

    cal_settings_dialog_sync (dialog);
    gtk_widget_show (dialog->dialog);
    gtk_window_present (GTK_WINDOW (dialog->dialog));
}

void
cal_settings_dialog_free (CalSettingsDialog *dialog)
{
    if (dialog == NULL)
        return;

    /* 统一经 gtk_widget_destroy → on_destroy 完成所有者回置与释放；
     * on_destroy 返回后 dialog 结构体已不存在，本函数不得再访问它 */
    gtk_widget_destroy (dialog->dialog);
}
