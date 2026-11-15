/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/settings-dialog.c - 设置对话框实现
 *
 * 布局（XfceTitledDialog，单页"外观"，阶段 10 改版）：
 *   顶部信息行：插件名+版本（左）| 语言选择（右）——见提交 3
 *   ① 面板标签：面板字体行 / 标签格式（默认|自定义+输入框）/
 *               显示提示勾选框 / 提示格式（默认|自定义+输入框）
 *   ② 弹窗布局：弹窗字体行 + 模块单列表（启用|模块|栏别）
 *   ③ 月历面板 / ④ 世界时钟 / ⑤ 节日选择
 * 格式行双态：默认 = 输入框显示内置默认格式串且不可编辑；自定义 =
 * 显示上一次自定义值（从未自定义则空）且可编辑；mode 与值分离持久化。
 * 所有变更即时生效（store → xfconf；store notify → 面板按钮）。
 */

#include "settings-dialog.h"

#include "config.h"

#include "features/feature-provider.h"
#include "panel-plugin/popup-modules.h"

#include "core/i18n.h"

#include <libxfce4ui/libxfce4ui.h>

/* 格式行双态的 mode id（与 settings-store 的 *-format-mode 键值一致） */
#define MODE_ID_DEFAULT "default"
#define MODE_ID_CUSTOM  "custom"

/* 行控件标记：该行属于提示格式（写 tooltip 组键）还是标签格式 */
#define CAL_ROW_TOOLTIP "cal-tooltip-row"

typedef struct
{
    CalSettingsStore *store;
    GtkWidget *left_list;
    GtkWidget *right_list;
    GtkWidget *btn_left;        /* ←：右栏 → 左栏 */
    GtkWidget *btn_right;       /* →：左栏 → 右栏 */
    GtkWidget *btn_up;
    GtkWidget *btn_down;
    gboolean   syncing;
} CalLayoutState;

/* CalLayoutState 借宿于区块 widget（g_object 数据），对话框销毁随区块释放 */

struct _CalSettingsDialog
{
    XfcePanelPlugin *plugin;
    CalSettingsStore *store;    /* g_object_ref 持有 */
    CalSettingsDialog **owner;  /* 所有者的指针槽位（&plugin->dialog），销毁时回置 NULL */
    GtkWidget *dialog;

    GtkWidget *format_combo;
    GtkWidget *format_entry;
    GtkWidget *tooltip_check;
    GtkWidget *week_start_combo;
    GtkWidget *month_format_entry;
    gint section_row_height;    /* 板块间空行高（= 实测行高，构建时量取） */
    GtkWidget *tooltip_combo;
    GtkWidget *tooltip_entry;
    GtkWidget *language_combo;  /* 顶部信息行语言下拉（阶段 10） */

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
cal_settings_dialog_write_format_value (CalSettingsDialog *dialog,
                                        gboolean tooltip,
                                        const gchar *value)
{
    if (tooltip)
        cal_settings_store_set_tooltip_format (dialog->store, value);
    else
        cal_settings_store_set_label_format (dialog->store, value);
}

static void
cal_settings_dialog_write_format_mode (CalSettingsDialog *dialog,
                                       gboolean tooltip,
                                       const gchar *mode)
{
    if (tooltip)
        cal_settings_store_set_tooltip_format_mode (dialog->store, mode);
    else
        cal_settings_store_set_label_format_mode (dialog->store, mode);
}

static const gchar *
cal_settings_dialog_default_format_text (CalSettingsDialog *dialog,
                                         gboolean tooltip)
{
    (void) dialog;
    return tooltip ? cal_settings_store_get_default_tooltip_format ()
                   : cal_settings_store_get_default_format ();
}

static const gchar *
cal_settings_dialog_stored_format_value (CalSettingsDialog *dialog,
                                         gboolean tooltip)
{
    const gchar *value = tooltip
        ? cal_settings_store_get_tooltip_format (dialog->store)
        : cal_settings_store_get_label_format (dialog->store);

    return value != NULL ? value : "";
}

/* store → UI：按 mode 回填一行（下拉选中项、输入框内容与可编辑性） */
static void
cal_settings_dialog_sync_mode_row (CalSettingsDialog *dialog,
                                   gboolean tooltip)
{
    const gchar *mode = tooltip
        ? cal_settings_store_get_tooltip_format_mode (dialog->store)
        : cal_settings_store_get_label_format_mode (dialog->store);
    gboolean custom = g_strcmp0 (mode, MODE_ID_CUSTOM) == 0;
    GtkWidget *entry = cal_settings_dialog_entry_of (dialog, tooltip);

    dialog->updating++;
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (cal_settings_dialog_combo_of (dialog, tooltip)),
                                 custom ? MODE_ID_CUSTOM : MODE_ID_DEFAULT);
    gtk_entry_set_text (GTK_ENTRY (entry),
                        custom ? cal_settings_dialog_stored_format_value (dialog, tooltip)
                               : cal_settings_dialog_default_format_text (dialog, tooltip));
    gtk_editable_set_editable (GTK_EDITABLE (entry), custom);
    dialog->updating--;
}

static void cal_settings_dialog_sync_language (CalSettingsDialog *dialog);

/* store → UI（构建与每次 show 时调用） */
static void
cal_settings_dialog_sync (CalSettingsDialog *dialog)
{
    dialog->updating++;
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (dialog->tooltip_check),
                                  cal_settings_store_get_tooltip_enabled (dialog->store));
    dialog->updating--;

    cal_settings_dialog_sync_mode_row (dialog, FALSE);
    cal_settings_dialog_sync_mode_row (dialog, TRUE);
    cal_settings_dialog_sync_language (dialog);
}

/* 周起始下拉重新同步（store 侧变化；布局列表 v1 不做外部反向同步） */
static void
cal_settings_dialog_sync_week_start (CalSettingsDialog *dialog)
{
    if (dialog->week_start_combo == NULL)
        return;
    gtk_combo_box_set_active (GTK_COMBO_BOX (dialog->week_start_combo),
                              cal_settings_store_get_week_start (dialog->store));
}

/* ── 顶部信息行（阶段 10）：插件名+版本（左）| 语言选择（右） ────── */

/* 组合框 id："default" = 默认（系统语言）；否则语言表 code */
#define LANG_ID_DEFAULT "default"

static void
cal_settings_dialog_language_changed (GtkComboBox *combo,
                                      CalSettingsDialog *dialog)
{
    const gchar *id = gtk_combo_box_get_active_id (combo);

    if (dialog->updating > 0 || id == NULL)
        return;
    /* 默认 = 空串（持久化后重载仍生效；支持码原样持久化） */
    cal_settings_store_set_language (dialog->store,
                                     g_strcmp0 (id, LANG_ID_DEFAULT) == 0
                                         ? "" : id);
}

/* store → UI：语言下拉回填（未知码按默认显示） */
static void
cal_settings_dialog_sync_language (CalSettingsDialog *dialog)
{
    const gchar *lang = cal_settings_store_get_language (dialog->store);
    const gchar *id = LANG_ID_DEFAULT;
    const CalI18nLanguage *langs;
    gsize n, i;

    if (lang != NULL && *lang != '\0')
    {
        langs = cal_i18n_languages (&n);
        for (i = 0; i < n; i++)
        {
            if (g_strcmp0 (langs[i].code, lang) == 0)
            {
                id = lang;
                break;
            }
        }
    }
    dialog->updating++;
    gtk_combo_box_set_active_id (GTK_COMBO_BOX (dialog->language_combo), id);
    dialog->updating--;
}

/* 顶部信息行构建：左 = 插件名+版本；右 = 语言标签 + 下拉（默认态标签
 * 动态显示实际生效语言，如"默认（简体中文）"；系统语言不受支持时
 * gettext 自动回退英文，标签显示 Default (English)） */
static GtkWidget *
cal_settings_dialog_build_info_row (CalSettingsDialog *dialog)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *name_label;
    GtkWidget *lang_label;
    GtkWidget *combo;
    const CalI18nLanguage *effective;
    const CalI18nLanguage *langs;
    gchar *name_text;
    gchar *default_label;
    gsize n, i;

    name_text = g_strdup_printf ("%s %s", _ ("Calendar"), PLUGIN_VERSION);
    name_label = gtk_label_new (name_text);
    gtk_widget_set_halign (name_label, GTK_ALIGN_START);
    gtk_widget_set_valign (name_label, GTK_ALIGN_CENTER);
    gtk_box_pack_start (GTK_BOX (row), name_label, FALSE, FALSE, 0);
    g_free (name_text);

    combo = gtk_combo_box_text_new ();
    dialog->language_combo = combo;
    effective = cal_i18n_effective_default ();
    default_label = g_strdup_printf (_ ("Default (%s)"),
                                     effective != NULL
                                         ? effective->native_name : "English");
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), LANG_ID_DEFAULT,
                               default_label);
    g_free (default_label);
    langs = cal_i18n_languages (&n);
    for (i = 0; i < n; i++)
        gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), langs[i].code,
                                   langs[i].native_name);
    g_signal_connect (G_OBJECT (combo), "changed",
                      G_CALLBACK (cal_settings_dialog_language_changed), dialog);

    lang_label = gtk_label_new (_ ("Language:"));
    gtk_box_pack_end (GTK_BOX (row), combo, FALSE, FALSE, 0);
    gtk_box_pack_end (GTK_BOX (row), lang_label, FALSE, FALSE, 0);
    return row;
}

/* 下拉切换：写 mode 键并整行回填（默认态回填默认串且不可编辑；
 * 自定义态回显上一次自定义值并恢复可编辑） */
static void
cal_settings_dialog_mode_combo_changed (GtkComboBox *combo,
                                        CalSettingsDialog *dialog)
{
    gboolean tooltip = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (combo),
                                                           CAL_ROW_TOOLTIP));
    const gchar *id = gtk_combo_box_get_active_id (combo);

    if (dialog->updating > 0 || id == NULL)
        return;

    cal_settings_dialog_write_format_mode (dialog, tooltip, id);
    cal_settings_dialog_sync_mode_row (dialog, tooltip);
}

/* 输入框编辑：仅自定义态可编辑（默认态 editable=FALSE），写值键不动 mode */
static void
cal_settings_dialog_mode_entry_changed (GtkEditable *editable,
                                        CalSettingsDialog *dialog)
{
    gboolean tooltip = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (editable),
                                                           CAL_ROW_TOOLTIP));

    if (dialog->updating > 0)
        return;

    cal_settings_dialog_write_format_value (dialog, tooltip,
                                            gtk_entry_get_text (GTK_ENTRY (editable)));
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
    {
        cal_settings_dialog_sync (dialog);
        cal_settings_dialog_sync_week_start (dialog);
        if (dialog->month_format_entry != NULL)
        {
            gtk_entry_set_text (GTK_ENTRY (dialog->month_format_entry),
                cal_settings_store_get_month_label_format (dialog->store));
        }
    }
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

/* 构建"默认/自定义"双态格式行（阶段 10，预设下拉撤销）：标签 + 下拉
 * （默认|自定义）+ 输入框同一行（U-1 同行规则保留）。默认态 = 输入框
 * 显示内置默认格式串且不可编辑；自定义态 = 显示上一次自定义值（从未
 * 自定义则空）且可编辑。mode 键与值键分离持久化——默认态不清除自定义
 * 值，切回自定义即回显（"上一次自定义格式"语义）。tooltip 标记存入
 * 控件数据。网格 4 列：标签 1、下拉 2、输入 3。 */
static void
cal_settings_dialog_build_mode_row (CalSettingsDialog *dialog,
                                    gboolean tooltip,
                                    GtkGrid *grid,
                                    gint row,
                                    const gchar *label_text)
{
    GtkWidget *label;
    GtkWidget *combo;
    GtkWidget *entry;

    label = gtk_label_new (label_text);
    gtk_widget_set_halign (label, GTK_ALIGN_END);
    gtk_grid_attach (grid, label, 1, row, 1, 1);

    combo = GTK_WIDGET (gtk_combo_box_text_new ());
    g_object_set_data (G_OBJECT (combo), CAL_ROW_TOOLTIP, GINT_TO_POINTER (tooltip));
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), MODE_ID_DEFAULT,
                               _("Default"));
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (combo), MODE_ID_CUSTOM,
                               _("Custom"));
    g_signal_connect (G_OBJECT (combo), "changed",
                      G_CALLBACK (cal_settings_dialog_mode_combo_changed), dialog);
    gtk_grid_attach (grid, combo, 2, row, 1, 1);

    entry = gtk_entry_new ();
    gtk_entry_set_width_chars (GTK_ENTRY (entry), 14);      /* U-1：同行缩小 */
    gtk_widget_set_hexpand (entry, TRUE);
    g_object_set_data (G_OBJECT (entry), CAL_ROW_TOOLTIP, GINT_TO_POINTER (tooltip));
    g_signal_connect (G_OBJECT (entry), "changed",
                      G_CALLBACK (cal_settings_dialog_mode_entry_changed), dialog);
    gtk_grid_attach (grid, entry, 3, row, 1, 1);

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

/* 字体行（阶段 6 U-1 引入；阶段 10 通用化）：勾选框 + 静态标题 +
 * 常驻 GtkFontButton。未勾选 = 按钮显示面板部件样式默认字体且禁点；
 * 勾选 = 可选（阶段 10：两态文案撤销，标题恒为传入值，如"面板字体："）。
 * 经属性名读写 store（面板/弹窗两套字体键复用同一构建器）。 */
typedef struct
{
    CalSettingsStore *store;
    GtkWidget *check;
    GtkWidget *font_button;     /* 常驻按钮：勾选显自定义字体，未勾选显
                                 * 默认字体（禁点） */
    gchar *font_prop;           /* store 字体值属性名（如 "panel-font"） */
    gchar *font_enabled_prop;   /* store 启用开关属性名 */
    gchar *default_font;        /* 面板样式默认字体串 */
    gboolean   syncing;
} CalFontRowState;

static void
cal_font_row_state_free (gpointer data)
{
    CalFontRowState *state = data;

    g_clear_object (&state->store);
    g_free (state->font_prop);
    g_free (state->font_enabled_prop);
    g_free (state->default_font);
    g_slice_free (CalFontRowState, state);
}

/* 两态刷新（批 P：按钮常驻——未勾选显示默认字体并禁点，行高不变） */
static void
cal_font_row_update (CalFontRowState *state)
{
    gboolean enabled = FALSE;
    gchar *font = NULL;

    if (state->store != NULL)
    {
        g_object_get (G_OBJECT (state->store),
                      state->font_enabled_prop, &enabled,
                      state->font_prop, &font,
                      NULL);
    }

    /* 批 R：程序化 set_font 会触发 font-set 信号 → syncing 防护，
     * 否则默认字体串会覆盖用户已存的自定义字体配置 */
    state->syncing = TRUE;
    gtk_font_chooser_set_font (GTK_FONT_CHOOSER (state->font_button),
                               (enabled && font != NULL && *font != '\0')
                                   ? font : state->default_font);
    state->syncing = FALSE;
    gtk_widget_set_sensitive (state->font_button, enabled);
    g_free (font);
}

static void
on_font_check_toggled (GtkToggleButton *check, CalFontRowState *state)
{
    (void) check;
    if (state->syncing || state->store == NULL)
        return;
    g_object_set (G_OBJECT (state->store),
                  state->font_enabled_prop,
                  gtk_toggle_button_get_active (check), NULL);
    cal_font_row_update (state);
}

static void
on_font_button_font_set (GtkFontButton *button, CalFontRowState *state)
{
    if (state->syncing || state->store == NULL)
        return;
    g_object_set (G_OBJECT (state->store), state->font_prop,
                  gtk_font_chooser_get_font (GTK_FONT_CHOOSER (button)),
                  NULL);
}

static void
cal_settings_dialog_build_font_row (CalSettingsDialog *dialog,
                                    GtkGrid *grid,
                                    gint row,
                                    const gchar *title,
                                    const gchar *font_prop,
                                    const gchar *font_enabled_prop)
{
    CalFontRowState *state = g_slice_new0 (CalFontRowState);
    GtkWidget *button;
    GtkWidget *title_label;
    PangoFontDescription *default_desc = NULL;
    GtkStyleContext *ctx;
    gboolean enabled = FALSE;

    state->store = g_object_ref (dialog->store);
    state->font_prop = g_strdup (font_prop);
    state->font_enabled_prop = g_strdup (font_enabled_prop);

    state->check = gtk_check_button_new ();
    if (dialog->store != NULL)
        g_object_get (G_OBJECT (dialog->store), font_enabled_prop,
                      &enabled, NULL);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (state->check), enabled);
    gtk_grid_attach (grid, state->check, 0, row, 1, 1);

    title_label = gtk_label_new (title);
    gtk_widget_set_halign (title_label, GTK_ALIGN_END);
    gtk_grid_attach (grid, title_label, 1, row, 1, 1);

    /* 默认字体：取面板部件样式（面板偏好里的字体即按钮实际默认） */
    ctx = gtk_widget_get_style_context (GTK_WIDGET (dialog->plugin));
    gtk_style_context_save (ctx);
    gtk_style_context_set_state (ctx, GTK_STATE_FLAG_NORMAL);
    gtk_style_context_get (ctx, GTK_STATE_FLAG_NORMAL,
                           GTK_STYLE_PROPERTY_FONT, &default_desc, NULL);
    gtk_style_context_restore (ctx);
    state->default_font = pango_font_description_to_string (default_desc);
    pango_font_description_free (default_desc);

    button = gtk_font_button_new ();
    gtk_font_button_set_show_size (GTK_FONT_BUTTON (button), TRUE);
    state->font_button = button;

    g_signal_connect (G_OBJECT (state->check), "toggled",
                      G_CALLBACK (on_font_check_toggled), state);
    g_signal_connect (G_OBJECT (button), "font-set",
                      G_CALLBACK (on_font_button_font_set), state);
    cal_font_row_update (state);

    gtk_grid_attach (grid, button, 2, row, 2, 1);
    g_object_set_data_full (G_OBJECT (button), "cal-font-row", state,
                            cal_font_row_state_free);
}

/* 分块标题（阶段 6 U-1：加粗块名；验收批 Q：块名与分割线同行，
 * 线延伸至右缘——独立分割线取消；批 R：线色 @borders；批 R2：恢复
 * 原始粗细，用户复核 5px 过粗） */
static GtkWidget *
cal_settings_dialog_section_header (const gchar *title)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *label = gtk_label_new (NULL);
    GtkWidget *line = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);
    gchar *markup = g_markup_printf_escaped ("<b>%s</b>", _(title));

    gtk_label_set_markup (GTK_LABEL (label), markup);
    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_widget_set_valign (label, GTK_ALIGN_CENTER);
    gtk_widget_set_valign (line, GTK_ALIGN_CENTER);
    g_free (markup);
    gtk_box_pack_start (GTK_BOX (row), label, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (row), line, TRUE, TRUE, 0);
    return row;
}


/* ── 阶段 3 区块：周起始 + 日历布局（design.md §3.8/§3.12/§3.19） ── */

static const gchar *
cal_settings_dialog_weekday_name (gint index)   /* index 0..6 = 周日..周六 */
{
    static gchar names[7][64];
    static gboolean filled = FALSE;
    gint i;

    if (!filled)
    {
        for (i = 0; i <= 6; i++)
        {
            GDate *date = g_date_new_dmy (18, G_DATE_JANUARY, 2026);   /* 周日 */

            g_date_add_days (date, i);
            g_date_strftime (names[i], sizeof (names[i]), "%A", date);
            g_date_free (date);
        }
        filled = TRUE;
    }
    return names[index];
}

static void
cal_settings_dialog_week_start_changed (GtkComboBox *combo,
                                        CalSettingsDialog *dialog)
{
    gint active = gtk_combo_box_get_active (combo);

    if (active >= 0 && active <= 6)
        cal_settings_store_set_week_start (dialog->store, active);
}

static GtkWidget *
cal_settings_dialog_build_week_start (CalSettingsDialog *dialog)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *label = gtk_label_new (_ ("Week starts on:"));
    GtkWidget *combo = gtk_combo_box_text_new ();
    gint i;

    for (i = 0; i <= 6; i++)
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (combo),
                                        cal_settings_dialog_weekday_name (i));
    gtk_combo_box_set_active (GTK_COMBO_BOX (combo),
                              cal_settings_store_get_week_start (dialog->store));
    dialog->week_start_combo = combo;
    g_signal_connect (G_OBJECT (combo), "changed",
                      G_CALLBACK (cal_settings_dialog_week_start_changed), dialog);

    gtk_box_pack_start (GTK_BOX (row), label, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (row), combo, FALSE, FALSE, 0);
    return row;
}

/* 年月标签 strftime 格式（空 = locale 默认 "%B %Y"） */
static void
cal_settings_dialog_month_format_changed (GtkEntry *entry,
                                          CalSettingsDialog *dialog)
{
    cal_settings_store_set_month_label_format (dialog->store,
                                               gtk_entry_get_text (entry));
}

static GtkWidget *
cal_settings_dialog_build_month_format (CalSettingsDialog *dialog)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *label = gtk_label_new (_ ("Month label format:"));
    GtkWidget *entry = gtk_entry_new ();

    gtk_entry_set_text (GTK_ENTRY (entry),
                        cal_settings_store_get_month_label_format (dialog->store));
    gtk_entry_set_placeholder_text (GTK_ENTRY (entry), "%B %Y");
    dialog->month_format_entry = entry;
    g_signal_connect (G_OBJECT (entry), "changed",
                      G_CALLBACK (cal_settings_dialog_month_format_changed),
                      dialog);

    gtk_box_pack_start (GTK_BOX (row), label, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (row), entry, TRUE, TRUE, 0);
    return row;
}

/* ── 日历布局区块（阶段 4 v2：行复选框 + 未实现占位，design.md §3.19）── */

static void cal_settings_dialog_layout_commit (CalLayoutState *state);

/* 布局条目（模块 id + 显示开关 + 排序键；未列出模块默认 enabled=TRUE、
 * order = 注册默认序） */
typedef struct
{
    gchar *id;
    gboolean enabled;
    gint order;             /* 布局串中的序（未列出 = default_order） */
    gint reg_index;         /* 注册序（同 order 稳定排序的次级键） */
} CalLayoutEntry;

static void
cal_layout_entry_free (gpointer data)
{
    CalLayoutEntry *e = data;

    g_free (e->id);
    g_slice_free (CalLayoutEntry, e);
}

/* g_ptr_array_sort 的实参是"元素指针"的指针（数组存 CalLayoutEntry*）；
 * 与 build_panel 同规则：order 升序、注册序破平 */
static gint
cal_layout_entry_compare (gconstpointer a, gconstpointer b)
{
    const CalLayoutEntry *ea = *(CalLayoutEntry * const *) a;
    const CalLayoutEntry *eb = *(CalLayoutEntry * const *) b;

    if (ea->order != eb->order)
        return ea->order - eb->order;
    return ea->reg_index - eb->reg_index;
}

static void
cal_layout_state_free (gpointer data)
{
    g_slice_free (CalLayoutState, data);
}

/* 当前布局放置：解析 store 布局串 + 注册表默认位置，按 (order, 注册序)
 * 排序（批次 G 修复：此前按注册表顺序展示，打开设置总是固定顺序、
 * 不反映已存储的排序） */
static void
cal_settings_dialog_layout_entries (CalSettingsStore *store,
                                    GPtrArray *left,     /* CalLayoutEntry* */
                                    GPtrArray *right)
{
    const CalPopupModule * const *modules;
    gsize n, i;
    GPtrArray *layout;
    guint j;

    modules = cal_popup_modules_get_registered (&n);
    layout = cal_popup_layout_parse (cal_settings_store_get_popup_modules (store));

    for (i = 0; i < n; i++)
    {
        const CalPopupModule *m = modules[i];
        gchar column = (g_strcmp0 (m->default_column, "right") == 0) ? 'R' : 'L';
        gboolean enabled = TRUE;
        gint order = m->default_order;
        CalLayoutEntry *e;

        for (j = 0; j < layout->len; j++)
        {
            CalPopupLayoutItem *li = g_ptr_array_index (layout, j);

            if (g_strcmp0 (li->module_id, m->module_id) == 0)
            {
                column = li->column;
                enabled = li->enabled;
                order = li->order;
                break;
            }
        }
        e = g_slice_new0 (CalLayoutEntry);
        e->id = g_strdup (m->module_id);
        e->enabled = enabled;
        e->order = order;
        e->reg_index = (gint) i;
        g_ptr_array_add (column == 'L' ? left : right, e);
    }
    g_ptr_array_unref (layout);

    g_ptr_array_sort (left, cal_layout_entry_compare);
    g_ptr_array_sort (right, cal_layout_entry_compare);
}

static const gchar *
cal_settings_dialog_module_display (const gchar *module_id)
{
    const CalPopupModule * const *modules;
    gsize n, i;

    modules = cal_popup_modules_get_registered (&n);
    for (i = 0; i < n; i++)
    {
        if (g_strcmp0 (modules[i]->module_id, module_id) == 0)
            return (modules[i]->title != NULL) ? _ (modules[i]->title)
                                               : module_id;
    }
    return module_id;
}

/* 复选框切换：提交即可（行内状态即布局状态；move 等路径共用 commit） */
static void
on_layout_check_toggled (GtkToggleButton *check, CalLayoutState *state)
{
    (void) check;
    cal_settings_dialog_layout_commit (state);
}

/* 布局行：复选框（显示开关）+ 模块显示名。placeholder = 未实现占位
 * （复选框置灰不可选、行不可选中、不写入布局串） */
static GtkWidget *
cal_settings_dialog_layout_row_new (CalLayoutState *state,
                                    const gchar *module_id,
                                    gboolean enabled,
                                    gboolean placeholder)
{
    GtkWidget *row = gtk_list_box_row_new ();
    GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *check = gtk_check_button_new ();
    GtkWidget *label = gtk_label_new (
        placeholder ? _ ("Weather")
                    : cal_settings_dialog_module_display (module_id));

    g_object_set_data_full (G_OBJECT (row), "cal-module-id",
                            g_strdup (module_id), g_free);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (check), enabled);
    if (placeholder)
    {
        gtk_widget_set_sensitive (check, FALSE);
        gtk_widget_set_sensitive (label, FALSE);
        gtk_list_box_row_set_selectable (GTK_LIST_BOX_ROW (row), FALSE);
        g_object_set_data (G_OBJECT (row), "cal-placeholder",
                           GINT_TO_POINTER (TRUE));
    }
    else
    {
        g_object_set_data (G_OBJECT (row), "cal-check", check);
        g_signal_connect (G_OBJECT (check), "toggled",
                          G_CALLBACK (on_layout_check_toggled), state);
    }
    gtk_widget_set_valign (check, GTK_ALIGN_CENTER);
    gtk_widget_set_valign (label, GTK_ALIGN_CENTER);
    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_box_pack_start (GTK_BOX (hbox), check, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (hbox), label, TRUE, TRUE, 0);
    gtk_container_add (GTK_CONTAINER (row), hbox);
    return row;
}

static void
cal_settings_dialog_layout_refresh (CalLayoutState *state)
{
    GPtrArray *left = g_ptr_array_new_with_free_func (cal_layout_entry_free);
    GPtrArray *right = g_ptr_array_new_with_free_func (cal_layout_entry_free);
    GList *children, *iter;
    guint i;

    state->syncing = TRUE;
    cal_settings_dialog_layout_entries (state->store, left, right);

    children = gtk_container_get_children (GTK_CONTAINER (state->left_list));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (state->left_list),
                              GTK_WIDGET (iter->data));
    g_list_free (children);
    children = gtk_container_get_children (GTK_CONTAINER (state->right_list));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (state->right_list),
                              GTK_WIDGET (iter->data));
    g_list_free (children);

    for (i = 0; i < left->len; i++)
    {
        CalLayoutEntry *e = g_ptr_array_index (left, i);

        gtk_list_box_insert (GTK_LIST_BOX (state->left_list),
                             cal_settings_dialog_layout_row_new (state,
                                                                 e->id,
                                                                 e->enabled,
                                                                 FALSE), -1);
    }
    for (i = 0; i < right->len; i++)
    {
        CalLayoutEntry *e = g_ptr_array_index (right, i);

        gtk_list_box_insert (GTK_LIST_BOX (state->right_list),
                             cal_settings_dialog_layout_row_new (state,
                                                                 e->id,
                                                                 e->enabled,
                                                                 FALSE), -1);
    }
    /* 未实现模块占位：置灰追加右栏末尾（不写布局串，将来注册后自动转正常） */
    gtk_list_box_insert (GTK_LIST_BOX (state->right_list),
                         cal_settings_dialog_layout_row_new (state, "weather",
                                                             FALSE, TRUE), -1);

    g_ptr_array_unref (left);
    g_ptr_array_unref (right);
    gtk_widget_show_all (state->left_list);
    gtk_widget_show_all (state->right_list);
    state->syncing = FALSE;
}

/* 提交（v2 编码）：按两栏列表行序编码为布局串（栏内序 = 行序）；
 * 占位行跳过；enabled 取行复选框 */
static void
cal_settings_dialog_layout_commit (CalLayoutState *state)
{
    GString *out = g_string_new (NULL);
    GList *children, *iter;
    gint pos = 0;

    children = gtk_container_get_children (GTK_CONTAINER (state->left_list));
    for (iter = children; iter != NULL; iter = iter->next, pos++)
    {
        GtkWidget *row = GTK_WIDGET (iter->data);
        const gchar *id;
        GtkWidget *check;

        if (g_object_get_data (G_OBJECT (row), "cal-placeholder") != NULL)
            continue;
        id = g_object_get_data (G_OBJECT (row), "cal-module-id");
        check = g_object_get_data (G_OBJECT (row), "cal-check");
        if (out->len > 0)
            g_string_append_c (out, ',');
        g_string_append_printf (out, "L:%d:%s:%d", pos, id,
                                gtk_toggle_button_get_active (
                                    GTK_TOGGLE_BUTTON (check)) ? 1 : 0);
    }
    g_list_free (children);
    pos = 0;
    children = gtk_container_get_children (GTK_CONTAINER (state->right_list));
    for (iter = children; iter != NULL; iter = iter->next, pos++)
    {
        GtkWidget *row = GTK_WIDGET (iter->data);
        const gchar *id;
        GtkWidget *check;

        if (g_object_get_data (G_OBJECT (row), "cal-placeholder") != NULL)
            continue;
        id = g_object_get_data (G_OBJECT (row), "cal-module-id");
        check = g_object_get_data (G_OBJECT (row), "cal-check");
        if (out->len > 0)
            g_string_append_c (out, ',');
        g_string_append_printf (out, "R:%d:%s:%d", pos, id,
                                gtk_toggle_button_get_active (
                                    GTK_TOGGLE_BUTTON (check)) ? 1 : 0);
    }
    g_list_free (children);
    cal_settings_store_set_popup_modules (state->store, out->str);
    g_string_free (out, TRUE);
}

static GtkListBox *
cal_settings_dialog_list_of (CalLayoutState *state, GtkWidget *widget)
{
    return (widget == state->left_list) ? GTK_LIST_BOX (state->left_list)
                                        : GTK_LIST_BOX (state->right_list);
}

/* ── 列表行选中修复辅助 ────────────────────────────────────────── */
/* GtkListBox 对刚 insert、尚未 map 的行立即 select_row 只会遗留
 * "selected" 状态标志而不记录为列表选中（视觉假选中、按钮无响应）。
 * remove 前先 unselect 清标志；选中延迟到行 mapped 之后执行 */

typedef struct
{
    GtkListBox *list;
    GtkListBoxRow *row;
    gint tries;
} CalListSelectIdle;

static gboolean
cal_list_select_when_mapped (gpointer data)
{
    CalListSelectIdle *s = data;

    if (gtk_widget_get_parent (GTK_WIDGET (s->row)) !=
            (GtkWidget *) s->list || s->tries++ > 200)
    {
        g_object_unref (s->row);
        g_slice_free (CalListSelectIdle, s);
        return FALSE;
    }
    if (!gtk_widget_get_mapped (GTK_WIDGET (s->row)))
        return TRUE;
    gtk_list_box_select_row (s->list, s->row);
    g_object_unref (s->row);
    g_slice_free (CalListSelectIdle, s);
    return FALSE;
}

static void
cal_list_row_reinsert (GtkListBox *from, GtkListBoxRow *row,
                       GtkListBox *to, gint pos)
{
    CalListSelectIdle *s;

    gtk_list_box_unselect_row (from, row);
    g_object_ref (row);
    gtk_container_remove (GTK_CONTAINER (from), GTK_WIDGET (row));
    gtk_list_box_insert (to, GTK_WIDGET (row), pos);
    s = g_slice_new (CalListSelectIdle);
    s->list = to;
    s->row = g_object_ref (row);
    s->tries = 0;
    g_timeout_add (30, cal_list_select_when_mapped, s);
    g_object_unref (row);
}

/* 依选中位置刷新四按钮可点状态：无选中全灰；左列表选中 → ← 灰、
 * → 可点；右列表选中 → → 灰、← 可点；↑/↓ 按是否在列表端点 */
static void
cal_settings_dialog_layout_buttons_update (CalLayoutState *state)
{
    GtkListBoxRow *row = gtk_list_box_get_selected_row (
        GTK_LIST_BOX (state->left_list));
    gboolean in_left = row != NULL;
    gint pos;

    if (row == NULL)
        row = gtk_list_box_get_selected_row (
            GTK_LIST_BOX (state->right_list));

    if (row == NULL)
    {
        gtk_widget_set_sensitive (state->btn_left, FALSE);
        gtk_widget_set_sensitive (state->btn_right, FALSE);
        gtk_widget_set_sensitive (state->btn_up, FALSE);
        gtk_widget_set_sensitive (state->btn_down, FALSE);
        return;
    }

    pos = gtk_list_box_row_get_index (row);
    /* 端点计算排除不可选中的占位行（v2：右栏末尾固定有 weather 占位） */
    {
        GList *children, *iter;
        gint real = 0, real_index = 0, i = 0;

        children = gtk_container_get_children (GTK_CONTAINER (
            in_left ? state->left_list : state->right_list));
        for (iter = children; iter != NULL; iter = iter->next, i++)
        {
            if (g_object_get_data (G_OBJECT (iter->data),
                                   "cal-placeholder") != NULL)
                continue;
            if (i < pos)
                real_index++;
            real++;
        }
        g_list_free (children);

        gtk_widget_set_sensitive (state->btn_left, !in_left);
        gtk_widget_set_sensitive (state->btn_right, in_left);
        gtk_widget_set_sensitive (state->btn_up, real_index > 0);
        gtk_widget_set_sensitive (state->btn_down, real_index < real - 1);
        return;
    }
}

/* 任一列表选中变化：清空另一列表的选中（跨列表最多一个选中）+ 刷按钮 */
static void
cal_settings_dialog_layout_selection_changed (GtkListBox *list,
                                              CalLayoutState *state)
{
    GtkListBox *other;

    if (state->syncing)
        return;
    if (gtk_list_box_get_selected_row (list) == NULL)
    {
        cal_settings_dialog_layout_buttons_update (state);
        return;
    }

    other = (list == GTK_LIST_BOX (state->left_list))
        ? GTK_LIST_BOX (state->right_list)
        : GTK_LIST_BOX (state->left_list);
    state->syncing = TRUE;
    gtk_list_box_unselect_all (other);
    state->syncing = FALSE;

    cal_settings_dialog_layout_buttons_update (state);
}

static void
cal_settings_dialog_layout_move (CalLayoutState *state, GtkWidget *list_w,
                                 gint delta, gboolean to_other)
{
    GtkListBox *list = cal_settings_dialog_list_of (state, list_w);
    GtkListBoxRow *row = gtk_list_box_get_selected_row (list);
    GtkListBox *target;
    gint pos;

    if (row == NULL)
        return;
    pos = gtk_list_box_row_get_index (row);

    if (to_other)
    {
        target = (list_w == state->left_list)
            ? GTK_LIST_BOX (state->right_list) : GTK_LIST_BOX (state->left_list);
        cal_list_row_reinsert (list, row, target, -1);
    }
    else
    {
        if (pos + delta < 0)
            return;
        cal_list_row_reinsert (list, row, list, pos + delta);
    }
    cal_settings_dialog_layout_commit (state);
}

static void
on_layout_left (GtkButton *b, CalLayoutState *state)
{
    (void) b;
    cal_settings_dialog_layout_move (state, state->right_list, 0, TRUE);
}

static void
on_layout_right (GtkButton *b, CalLayoutState *state)
{
    (void) b;
    cal_settings_dialog_layout_move (state, state->left_list, 0, TRUE);
}

static void
on_layout_up (GtkButton *b, CalLayoutState *state)
{
    (void) b;
    cal_settings_dialog_layout_move (state, state->left_list, -1, FALSE);
    cal_settings_dialog_layout_move (state, state->right_list, -1, FALSE);
}

static void
on_layout_down (GtkButton *b, CalLayoutState *state)
{
    (void) b;
    cal_settings_dialog_layout_move (state, state->left_list, +1, FALSE);
    cal_settings_dialog_layout_move (state, state->right_list, +1, FALSE);
}

static GtkWidget *
cal_settings_dialog_build_layout (CalSettingsDialog *dialog)
{
    CalLayoutState *state = g_slice_new0 (CalLayoutState);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *lists = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *btns = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *scroll_l, *scroll_r, *frame_l, *frame_r;
    struct { const gchar *label; GCallback cb; } defs[] = {
        { "←", G_CALLBACK (on_layout_left) },
        { "→", G_CALLBACK (on_layout_right) },
        { "↑", G_CALLBACK (on_layout_up) },
        { "↓", G_CALLBACK (on_layout_down) },
    };
    guint k;

    state->store = dialog->store;
    state->left_list = gtk_list_box_new ();
    state->right_list = gtk_list_box_new ();

    /* 弹窗字体行（阶段 10，板块第一行）：弹窗内普通文本字号基准
     * （年月标签/今日按钮 +2、网格副行 −2；未勾选 = 系统默认）。
     * 复用面板字体行构建器，写 popup-font / popup-font-enabled */
    {
        GtkWidget *font_grid = gtk_grid_new ();

        gtk_grid_set_row_spacing (GTK_GRID (font_grid), 6);
        gtk_grid_set_column_spacing (GTK_GRID (font_grid), 8);
        cal_settings_dialog_build_font_row (dialog, GTK_GRID (font_grid), 0,
                                            _ ("Popup font:"),
                                            "popup-font", "popup-font-enabled");
        gtk_box_pack_start (GTK_BOX (box), font_grid, FALSE, FALSE, 0);
    }

    scroll_l = gtk_scrolled_window_new (NULL, NULL);
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll_l),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request (scroll_l, 150, 110);
    gtk_container_add (GTK_CONTAINER (scroll_l), state->left_list);
    scroll_r = gtk_scrolled_window_new (NULL, NULL);
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll_r),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request (scroll_r, 150, 110);
    gtk_container_add (GTK_CONTAINER (scroll_r), state->right_list);

    for (k = 0; k < G_N_ELEMENTS (defs); k++)
    {
        GtkWidget *b = gtk_button_new_with_label (defs[k].label);

        g_signal_connect (G_OBJECT (b), "clicked", defs[k].cb, state);
        gtk_box_pack_start (GTK_BOX (btns), b, FALSE, FALSE, 0);
        if (k == 0) state->btn_left = b;
        else if (k == 1) state->btn_right = b;
        else if (k == 2) state->btn_up = b;
        else state->btn_down = b;
    }
    g_signal_connect (G_OBJECT (state->left_list), "selected-rows-changed",
                      G_CALLBACK (cal_settings_dialog_layout_selection_changed),
                      state);
    g_signal_connect (G_OBJECT (state->right_list), "selected-rows-changed",
                      G_CALLBACK (cal_settings_dialog_layout_selection_changed),
                      state);
    cal_settings_dialog_layout_buttons_update (state);

    frame_l = gtk_frame_new (_ ("Left column"));
    gtk_container_add (GTK_CONTAINER (frame_l), scroll_l);
    frame_r = gtk_frame_new (_ ("Right column"));
    gtk_container_add (GTK_CONTAINER (frame_r), scroll_r);
    gtk_box_pack_start (GTK_BOX (lists), frame_l, TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (lists), btns, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (lists), frame_r, TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (box), lists, TRUE, TRUE, 0);

    cal_settings_dialog_layout_refresh (state);
    g_object_set_data_full (G_OBJECT (box), "cal-layout-state", state,
                            cal_layout_state_free);
    return box;
}

/* 块间分割线（阶段 6 U-1 五分块） */
/* 按 feature id 取设置内容块（阶段 6 U-1：五分块固定装配，对话框按
 * 功能 id 取块——装配结构本身是应用特定的） */
static GtkWidget *
cal_settings_dialog_feature_block (const gchar *feature_id,
                                   CalSettingsStore *store)
{
    const CalFeature * const *features;
    gsize n, i;

    features = cal_features_get_all (&n);
    for (i = 0; i < n; i++)
    {
        if (g_strcmp0 (features[i]->id, feature_id) == 0
            && features[i]->create_settings_block != NULL)
            return features[i]->create_settings_block (store);
    }
    return NULL;
}

CalSettingsDialog *
cal_settings_dialog_new (XfcePanelPlugin *plugin,
                         CalSettingsStore *store,
                         CalSettingsDialog **owner)
{
    CalSettingsDialog *dialog;
    GtkWidget *content;
    GtkWidget *body;
    GtkWidget *grid;

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    g_return_val_if_fail (owner != NULL, NULL);

    dialog = g_slice_new0 (CalSettingsDialog);
    dialog->plugin = plugin;
    dialog->owner = owner;
    dialog->store = g_object_ref (store);

    dialog->dialog = xfce_titled_dialog_new ();
    gtk_widget_set_name (dialog->dialog, "calendar-settings");
    gtk_window_set_title (GTK_WINDOW (dialog->dialog), _("Calendar"));
    /* 阶段 6 U-1：内容区顶部"日历设置"标题与分割线删除（不再设副标题） */
    /* 阶段 6 验收批 O：窗口可调高度，内容按需滚动 */
    gtk_window_set_resizable (GTK_WINDOW (dialog->dialog), TRUE);
    gtk_window_set_default_size (GTK_WINDOW (dialog->dialog), -1, 600);
    gtk_window_set_icon_name (GTK_WINDOW (dialog->dialog), "view-calendar");
    gtk_dialog_add_button (GTK_DIALOG (dialog->dialog), _("_Close"), GTK_RESPONSE_CLOSE);
    gtk_window_set_skip_taskbar_hint (GTK_WINDOW (dialog->dialog), TRUE);

    content = gtk_dialog_get_content_area (GTK_DIALOG (dialog->dialog));

    /* 阶段 6 验收批 O：全部分块装入 body → 滚动窗口（高度可调、按需
     * 滚动条）；行间距统一 6 */
    body = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width (GTK_CONTAINER (body), 12);

    /* 顶部信息行（阶段 10）：插件名+版本（左）| 语言选择（右） */
    gtk_box_pack_start (GTK_BOX (body),
                        cal_settings_dialog_build_info_row (dialog),
                        FALSE, FALSE, 0);

    /* ── 五分块（阶段 10 重排：弹窗布局提前至第二位）──────────── */

    /* ① 面板标签 */
    gtk_box_pack_start (GTK_BOX (body),
                        cal_settings_dialog_section_header (_ ("Panel label")),
                        FALSE, FALSE, 0);
    grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 8);
    cal_settings_dialog_build_font_row (dialog, GTK_GRID (grid), 0,
                                        _ ("Panel font:"),
                                        "panel-font", "panel-font-enabled");
    cal_settings_dialog_build_mode_row (dialog, FALSE, GTK_GRID (grid), 1,
                                        _ ("Label format:"));
    /* 显示提示（阶段 10：勾选框补文案，自提示格式行拆出单列一行） */
    {
        GtkWidget *check = gtk_check_button_new_with_label (_ ("Show tooltip"));

        gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (check),
                                      cal_settings_store_get_tooltip_enabled (dialog->store));
        gtk_widget_set_halign (check, GTK_ALIGN_START);
        gtk_grid_attach (GTK_GRID (grid), check, 1, 2, 1, 1);
        g_signal_connect (G_OBJECT (check), "toggled",
                          G_CALLBACK (cal_settings_dialog_tooltip_toggled),
                          dialog);
        dialog->tooltip_check = check;
    }
    cal_settings_dialog_build_mode_row (dialog, TRUE, GTK_GRID (grid), 3,
                                        _ ("Tooltip format:"));
    gtk_box_pack_start (GTK_BOX (body), grid, FALSE, FALSE, 0);

    /* 空行高度 = 实际行高（批 R3 用户公式：行高 + 2×行间距——前后各
     * 6px 间距 + 本空行恰为公式值）；量取格式行输入框的自然高度 */
    gtk_widget_get_preferred_height (dialog->format_entry, NULL,
                                     &dialog->section_row_height);

    /* ② 弹窗布局 */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Popup layout"));
        GtkWidget *spacer = gtk_label_new (NULL);

        /* 空行（批 R3 公式：行高 + 前后各 6px 行间距） */
        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_box_pack_start (GTK_BOX (body), spacer, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (body), hdr, FALSE, FALSE, 0);
    }
    {
        GtkWidget *layout_block = cal_settings_dialog_build_layout (dialog);

        gtk_box_pack_start (GTK_BOX (body), layout_block, TRUE, TRUE, 0);
    }

    /* ③ 月历面板 */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Month calendar"));
        GtkWidget *spacer = gtk_label_new (NULL);

        /* 空行（批 R3 公式：行高 + 前后各 6px 行间距） */
        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_box_pack_start (GTK_BOX (body), spacer, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (body), hdr, FALSE, FALSE, 0);
    }
    {
        GtkWidget *row1 = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *ws_row = cal_settings_dialog_build_week_start (dialog);
        GtkWidget *mf_row = cal_settings_dialog_build_month_format (dialog);
        const CalFeature * const *features;
        gsize n, i;

        gtk_box_pack_start (GTK_BOX (row1), ws_row, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (row1), mf_row, TRUE, TRUE, 0);
        gtk_box_pack_start (GTK_BOX (body), row1, FALSE, FALSE, 0);

        /* provider 单行控件（traditional：启用勾选框+历法下拉） */
        features = cal_features_get_all (&n);
        for (i = 0; i < n; i++)
        {
            GtkWidget *row;

            if (features[i]->create_settings_row == NULL)
                continue;
            row = features[i]->create_settings_row (store);
            gtk_box_pack_start (GTK_BOX (body), row, FALSE, FALSE, 0);
            gtk_widget_show_all (row);
        }
    }

    /* ④ 世界时钟 */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("World clock"));
        GtkWidget *spacer = gtk_label_new (NULL);

        /* 空行（批 R3 公式：行高 + 前后各 6px 行间距） */
        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_box_pack_start (GTK_BOX (body), spacer, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (body), hdr, FALSE, FALSE, 0);
    }
    {
        GtkWidget *block = cal_settings_dialog_feature_block ("worldclock",
                                                              store);

        if (block != NULL)
            gtk_box_pack_start (GTK_BOX (body), block, TRUE, TRUE, 0);
    }

    /* ⑤ 节日选择 */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Festival selection"));
        GtkWidget *spacer = gtk_label_new (NULL);

        /* 空行（批 R3 公式：行高 + 前后各 6px 行间距） */
        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_box_pack_start (GTK_BOX (body), spacer, FALSE, FALSE, 0);
        gtk_box_pack_start (GTK_BOX (body), hdr, FALSE, FALSE, 0);
    }
    {
        GtkWidget *block = cal_settings_dialog_feature_block ("traditional",
                                                              store);

        if (block != NULL)
            gtk_box_pack_start (GTK_BOX (body), block, TRUE, TRUE, 0);
    }

    {
        GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL);

        gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                        GTK_POLICY_NEVER,
                                        GTK_POLICY_AUTOMATIC);
        gtk_container_add (GTK_CONTAINER (scroll), body);
        gtk_widget_set_vexpand (scroll, TRUE);
        gtk_box_pack_start (GTK_BOX (content), scroll, TRUE, TRUE, 0);
    }

    {
        /* 分割线颜色 = 弹窗边框色 @borders（不硬编码，适配亮暗主题；
         * 阶段 6 验收批 R：默认分隔色偏淡看不清）。进程为插件独占
         * wrapper，screen 级 provider 安全 */
        static gboolean css_done = FALSE;

        if (!css_done)
        {
            GtkCssProvider *provider = gtk_css_provider_new ();
            const gchar *css =
                "#calendar-settings separator { "
                "background-color: @borders; }";

            gtk_css_provider_load_from_data (provider, css, -1, NULL);
            gtk_style_context_add_provider_for_screen (
                gdk_screen_get_default (),
                GTK_STYLE_PROVIDER (provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref (provider);
            css_done = TRUE;
        }
    }

    g_signal_connect (G_OBJECT (dialog->dialog), "response",
                      G_CALLBACK (cal_settings_dialog_on_response), dialog);
    g_signal_connect (G_OBJECT (dialog->dialog), "destroy",
                      G_CALLBACK (cal_settings_dialog_on_destroy), dialog);
    g_signal_connect (G_OBJECT (dialog->store), "notify",
                      G_CALLBACK (cal_settings_dialog_on_notify), dialog);

    cal_settings_dialog_sync (dialog);
    gtk_widget_show_all (content);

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
