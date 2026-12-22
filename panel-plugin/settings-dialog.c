/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/settings-dialog.c - 设置对话框实现
 *
 * 布局（XfceTitledDialog，单页"外观"，阶段 10 改版）：
 *   顶部信息行：版本号+作者名链接（右，作者名随生效语言开项目页）|
 *               语言下拉（左，仅开发开关开启时显示）
 *   ① 面板标签：面板字体行 / 标签格式（默认|自定义+输入框）/
 *               显示提示勾选框 / 提示格式（默认|自定义+输入框）
 *   ② 弹窗布局：弹窗字体行 + 模块单列表（启用|模块|栏别）
 *   ③ 月历面板 / ④ 世界时钟 / ⑤ 日期详情 / ⑥ 节日 / ⑦ 天气
 *   ①—⑥ 全部挂入顶部之下同一网格（跨板块列对齐，见统一网格注释）
 * 格式行双态：默认 = 输入框显示内置默认格式串且不可编辑；自定义 =
 * 显示上一次自定义值（从未自定义则空）且可编辑；mode 与值分离持久化。
 * 所有变更即时生效（store → xfconf；store notify → 面板按钮）。
 */

#include "settings-dialog.h"

#include "config.h"

#include "features/feature-provider.h"
#include "features/weather/weather.h"
#include "panel-plugin/popup-modules.h"
#include "panel-plugin/format-row.h"

#include "core/i18n.h"

#include <libxfce4ui/libxfce4ui.h>

typedef struct
{
    CalSettingsStore *store;
    GtkWidget *treeview;        /* 单列表（启用|模块|栏别；阶段 10 双列表合并） */
    GtkListStore *model;        /* 列：0 启用 / 1 模块名 / 2 模块 id /
                                 * 3 栏别("L"/"R") */
    GtkWidget *btn_switch;      /* ↔：切到另一栏 */
    GtkWidget *btn_up;
    GtkWidget *btn_down;
} CalLayoutState;

/* CalLayoutState 借宿于区块 widget（g_object 数据），对话框销毁随区块释放 */

struct _CalSettingsDialog
{
    XfcePanelPlugin *plugin;
    CalSettingsStore *store;    /* g_object_ref 持有 */
    CalSettingsDialog **owner;  /* 所有者的指针槽位（&plugin->dialog），销毁时回置 NULL */
    GtkWidget *dialog;

    GtkWidget *tooltip_check;
    GtkWidget *week_start_combo;
    gint section_row_height;    /* 板块间空行高（= 实测行高，构建时量取） */
    GtkWidget *language_combo;  /* 顶部信息行语言下拉（阶段 10；显示开关
                                 * CAL_LANGUAGE_SWITCHER 关闭时不创建恒 NULL） */
    gint last_configured_height;        /* 上次落盘/设定的窗口高（去重用） */

    guint updating;             /* 程序性回填 UI 时抑制反向写入 */
};

static void cal_settings_dialog_sync_language (CalSettingsDialog *dialog);

/* store → UI（构建与每次 show 时调用；格式行为自同步组件 format-row，
 * store notify 驱动回填，外部 xfconf 编辑即时反映） */
static void
cal_settings_dialog_sync (CalSettingsDialog *dialog)
{
    dialog->updating++;
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (dialog->tooltip_check),
                                  cal_settings_store_get_tooltip_enabled (dialog->store));
    dialog->updating--;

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

/* ── 顶部信息行（阶段 10）：版本号+作者名链接（左）| 语言选择（右） */

/* 组合框 id："default" = 默认（系统语言）；否则语言表 code */
#define LANG_ID_DEFAULT "default"

#if CAL_LANGUAGE_SWITCHER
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
#endif

/* store → UI：语言下拉回填（未知码按默认显示）；开关关闭时无下拉 */
static void
cal_settings_dialog_sync_language (CalSettingsDialog *dialog)
{
    const gchar *lang = cal_settings_store_get_language (dialog->store);
    const gchar *id = LANG_ID_DEFAULT;
    const CalI18nLanguage *langs;
    gsize n, i;

    if (dialog->language_combo == NULL)
        return;                        /* 开关关闭（发布构建）：无下拉 */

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

/* 项目主页（信息行作者名链接目标）：中文语境开 Gitee 主仓，英文语境
 * 开 GitHub 同名仓库（2026-11-21 用户定夺） */
#define CAL_PROJECT_URL_GITEE  "https://gitee.com/starriddle/xfce4-starcal-plugin"
#define CAL_PROJECT_URL_GITHUB "https://github.com/starriddle/xfce4-starcal-plugin"

/* 顶部信息行构建：左 = 语言标签 + 下拉（仅开发开关 CAL_LANGUAGE_SWITCHER
 * 开启时创建；默认态标签动态显示实际生效语言，如"默认（简体中文）"；
 * 系统语言不受支持时 gettext 自动回退英文，标签显示 Default (English)）；
 * 右 = "版本 | 作者名"（作者名为链接按当前生效语言开 Gitee/GitHub
 * 项目页，语言切换经对话框 idle 重建随之更新；分隔符竖线，中文作者名
 * "星・谜"、英文 starriddle）——2026-11-21 用户定夺：语言切换靠左，
 * 版本作者信息恒靠右；整段点击方案（plain label + button-press）实测
 * 无效（无窗口部件不进入按钮事件投递链）已撤销，回归 <a href> 标记
 * 链接、仅作者名带链接效果 */
static GtkWidget *
cal_settings_dialog_build_info_row (CalSettingsDialog *dialog)
{
    GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *info_label;
    const CalI18nLanguage *effective;
    const gchar *lang;
    gboolean is_en;
    gchar *text;
#if CAL_LANGUAGE_SWITCHER
    GtkWidget *lang_label;              /* 以下仅开发开关开启时使用 */
    GtkWidget *combo;
    const CalI18nLanguage *langs;
    gchar *default_label;
    gsize n, i;
#endif

    /* 当前生效语言码：store 覆盖优先，默认态 = 系统语言链命中（无命中
     * 按英文，与 gettext 回退约定一致）；作者链接随之选 GitHub/Gitee */
    effective = cal_i18n_effective_default ();
    lang = cal_settings_store_get_language (dialog->store);
    is_en = g_strcmp0 (lang != NULL && *lang != '\0' ? lang
                      : effective != NULL ? effective->code : "en",
                       "en") == 0;

    /* 单段文本："{版本} | {作者名}"（2026-11-21 用户定稿：分隔符竖线，
     * 无翻译字样；中文作者名"星・谜"、英文 starriddle）——仅作者名 =
     * 链接（GtkLabel 默认经 gtk_show_uri 开浏览器），随生效语言 */
    text = g_strdup_printf ("%s | <a href=\"%s\">%s</a>",
                            PLUGIN_VERSION,
                            is_en ? CAL_PROJECT_URL_GITHUB
                                  : CAL_PROJECT_URL_GITEE,
                            is_en ? "starriddle" : "星・谜");
    info_label = gtk_label_new (NULL);
    gtk_label_set_markup (GTK_LABEL (info_label), text);
    /* 访问后不变访问态颜色（信息行观感稳定） */
    gtk_label_set_track_visited_links (GTK_LABEL (info_label), FALSE);
    gtk_widget_set_halign (info_label, GTK_ALIGN_START);
    gtk_widget_set_valign (info_label, GTK_ALIGN_CENTER);
    gtk_box_pack_end (GTK_BOX (row), info_label, FALSE, FALSE, 0);
    g_free (text);

#if CAL_LANGUAGE_SWITCHER
    combo = gtk_combo_box_text_new ();
    dialog->language_combo = combo;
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
    gtk_box_pack_start (GTK_BOX (row), lang_label, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (row), combo, FALSE, FALSE, 0);
#else
    dialog->language_combo = NULL;      /* 发布构建：无语言下拉 */
#endif
    return row;
}

/* 格式行（默认/自定义 双态）已通用化为 format-row（面板标签/年月格式/
 * 时钟格式四处复用；默认态输入框置灰不可点，行自同步），本文件不再
 * 持有逐行状态。 */

static void
cal_settings_dialog_tooltip_toggled (GtkToggleButton *check,
                                     CalSettingsDialog *dialog)
{
    if (dialog->updating > 0)
        return;

    g_object_set (G_OBJECT (dialog->store), "tooltip-enabled",
                  gtk_toggle_button_get_active (check), NULL);
}

/* 月历周次列开关（验收调整批次 F4） */
static void
cal_settings_dialog_week_number_toggled (GtkToggleButton *check,
                                         CalSettingsDialog *dialog)
{
    if (dialog->updating > 0)
        return;

    cal_settings_store_set_week_number (dialog->store,
                                        gtk_toggle_button_get_active (check));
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

/* ── 设置界面窗口尺寸（验收调整批次 F10）──────────────────────────
 * 宽度恒随内容自适应（不记忆）；默认高 = min(内容自然高, 显示器 2/3)；
 * 用户拖拽后记忆高度（/settings-dialog-height），下次打开优先用记忆值。
 * 有需要时（窗口 < 内容）由外层整体滚动条承担，TreeView 恒全展示。 */

static void
cal_settings_dialog_apply_default_size (CalSettingsDialog *dialog)
{
    GtkRequisition natural;
    GdkRectangle geo = { 0, };
    GdkMonitor *monitor;
    gint h, sb_w, min_w;
    gint stored;

    gtk_widget_get_preferred_size (dialog->dialog, NULL, &natural);

    /* 显示器取锚定插件所在屏（面板运行中必已 realize；离屏测试兜底主屏） */
    monitor = (dialog->plugin != NULL
               && gtk_widget_get_realized (GTK_WIDGET (dialog->plugin)))
        ? gdk_display_get_monitor_at_window (gdk_display_get_default (),
                                             gtk_widget_get_window (GTK_WIDGET (dialog->plugin)))
        : gdk_display_get_primary_monitor (gdk_display_get_default ());
    if (monitor != NULL)
        gdk_monitor_get_geometry (monitor, &geo);

    h = natural.height;
    if (geo.height > 0)
        h = MIN (h, geo.height * 2 / 3);

    /* 用户记忆高度优先（可超出 2/3——显式调节即用户意志；WM 钳回屏幕） */
    stored = cal_settings_store_get_settings_dialog_height (dialog->store);
    if (stored > 0)
        h = stored;

    /* 高度被钳（内容更高）→ 纵向滚动条将出现并挤占内容宽 → 横向滚动条
     * 连锁出现（验收实测）。宽度预留纵向滚动条宽度，横向滚动条恒不出现 */
    sb_w = 0;
    if (h < natural.height)
    {
        GtkWidget *sb = gtk_scrollbar_new (GTK_ORIENTATION_VERTICAL, NULL);

        gtk_widget_get_preferred_width (sb, NULL, &sb_w);
        gtk_widget_destroy (sb);
    }

    /* 窗口最小宽兜底（动作区等可能宽于内容） */
    gtk_widget_get_preferred_width (dialog->dialog, &min_w, NULL);

    gtk_window_set_default_size (GTK_WINDOW (dialog->dialog),
                                 MAX (natural.width + sb_w, min_w), h);
    dialog->last_configured_height = h;
}

/* 用户拖拽 → 记忆高度落盘（configure 事件含移动，按高度变化去重；
 * set_default_size 自身的 configure 与记忆值一致，不重复落盘） */
static gboolean
cal_settings_dialog_on_configure (GtkWidget *widget,
                                  GdkEventConfigure *event,
                                  CalSettingsDialog *dialog)
{
    (void) widget;

    if (event->height != dialog->last_configured_height)
    {
        dialog->last_configured_height = event->height;
        cal_settings_store_set_settings_dialog_height (dialog->store,
                                                       event->height);
    }
    return FALSE;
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
    /* 统一列语义（2026-11-21 对齐改版）：col 1 文案一律左对齐，与勾选框
     * 文案（col 1）及跨板块文案对齐 */
    gtk_widget_set_halign (title_label, GTK_ALIGN_START);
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

/* 每次调用按当前 locale 重新生成（不缓存）：语言切换走对话框销毁重建，
 * 若一次性缓存则重建仍读首次构建时的旧语言（实际踩过） */
static const gchar *
cal_settings_dialog_weekday_name (gint index)   /* index 0..6 = 周日..周六 */
{
    static gchar name[64];
    GDate *date = g_date_new_dmy (18, G_DATE_JANUARY, 2026);   /* 周日 */

    g_date_add_days (date, index);
    g_date_strftime (name, sizeof (name), "%A", date);
    g_date_free (date);
    return name;
}

static void
cal_settings_dialog_week_start_changed (GtkComboBox *combo,
                                        CalSettingsDialog *dialog)
{
    gint active = gtk_combo_box_get_active (combo);

    if (active >= 0 && active <= 6)
        cal_settings_store_set_week_start (dialog->store, active);
}

/* 滚轮悬停下拉框：不切换选项，改为滚动设置页（2026-11-21 用户定夺）。
 * GtkComboBox 默认在 scroll-event 类闭包里切选项——实例处理器先于类
 * 闭包运行，返回 TRUE 拦截后手动驱动祖先 GtkScrolledWindow 纵向步进，
 * 使滚轮"只作用于设置页面滑动"。下拉列表打开时事件走弹出窗口，
 * 列表滚动不受影响 */
static gboolean
cal_settings_dialog_combo_scroll_to_page (GtkWidget *widget,
                                          GdkEventScroll *event,
                                          gpointer user_data)
{
    GtkWidget *sw = gtk_widget_get_ancestor (widget, GTK_TYPE_SCROLLED_WINDOW);
    GtkAdjustment *vadj;
    gdouble step, value, delta;

    (void) user_data;

    if (!GTK_IS_SCROLLED_WINDOW (sw))
        return TRUE;                    /* 无滚动容器：仅拦截切换 */

    vadj = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (sw));
    step = gtk_adjustment_get_step_increment (vadj);
    value = gtk_adjustment_get_value (vadj);
    if (event->direction == GDK_SCROLL_UP)
        delta = -1.0;
    else if (event->direction == GDK_SCROLL_DOWN)
        delta = 1.0;
    else
        delta = event->delta_y;         /* 触摸板平滑滚动 */

    gtk_adjustment_set_value (vadj,
                              CLAMP (value + delta * step,
                                     gtk_adjustment_get_lower (vadj),
                                     gtk_adjustment_get_upper (vadj) -
                                     gtk_adjustment_get_page_size (vadj)));
    return TRUE;
}

/* 深度遍历：为对话框内全部下拉框接上"滚轮滚动页面" */
static void
cal_settings_dialog_combo_scroll_walk (GtkWidget *widget, gpointer user_data)
{
    (void) user_data;

    if (GTK_IS_COMBO_BOX (widget))
        g_signal_connect (G_OBJECT (widget), "scroll-event",
                          G_CALLBACK (cal_settings_dialog_combo_scroll_to_page),
                          NULL);
    if (GTK_IS_CONTAINER (widget))
        gtk_container_forall (GTK_CONTAINER (widget),
                              cal_settings_dialog_combo_scroll_walk, NULL);
}

/* 周起始行：统一网格 col 2 文案（右对齐挨着下拉）+ col 3 下拉 */
static void
cal_settings_dialog_build_week_start (CalSettingsDialog *dialog,
                                      GtkGrid *grid, gint row)
{
    GtkWidget *label = gtk_label_new (_ ("Week starts on:"));
    GtkWidget *combo = gtk_combo_box_text_new ();
    gint i;

    /* 周起始下拉收窄为周日/周一两项（2026-11-21 用户定夺；历史值 2-6
     * 网格渲染仍支持，但下拉不再提供——组合框对越域存量值无选中态，
     * 用户重选即归一） */
    for (i = 0; i <= 1; i++)
        gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (combo),
                                        cal_settings_dialog_weekday_name (i));
    gtk_combo_box_set_active (GTK_COMBO_BOX (combo),
                              cal_settings_store_get_week_start (dialog->store));
    dialog->week_start_combo = combo;
    g_signal_connect (G_OBJECT (combo), "changed",
                      G_CALLBACK (cal_settings_dialog_week_start_changed), dialog);

    gtk_widget_set_halign (label, GTK_ALIGN_END);
    gtk_grid_attach (grid, label, 2, row, 1, 1);
    gtk_grid_attach (grid, combo, 3, row, 1, 1);
}

/* 日期格式校验（2026-11-21 用户需求，形态同年月选择器输入框：实时
 * error 红框 + tooltip）：自定义格式含时间类标签（%H/%M/%S/%p/%R/%X/
 * %c 等）时提示该标签不可用——红框保留至文本合法；渲染端经 store 生效
 * getter 同步回退默认格式（find_time_tag 两处共用）。只提示不改文本 */
/* 节日格式校验（2026-11-21 用户需求，形态同日期格式行）：配对失败/
 * 无法识别标签 → 红框 + tooltip 报错（文案出自 store 校验助手）；渲染
 * 端经 store 生效 getter 同步回退默认格式 */
static void
cal_settings_dialog_festival_format_validate (GtkEditable *editable,
                                              gpointer user_data)
{
    GtkWidget *entry = GTK_WIDGET (editable);
    GtkStyleContext *ctx = gtk_widget_get_style_context (entry);
    gchar *err = cal_settings_store_festival_format_error (
        gtk_entry_get_text (GTK_ENTRY (entry)));

    (void) user_data;

    if (err == NULL)
    {
        gtk_style_context_remove_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, NULL);
    }
    else
    {
        gtk_style_context_add_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, err);
        g_free (err);
    }
}

/* 历法格式校验（2026-12-21 用户需求，形态同节日格式行）：农历类标签
 * 白名单外的标签 → 红框 + tooltip 报错（文案出自 store 校验助手）；
 * 渲染端经 store 生效 getter 同步回退默认格式 */
static void
cal_settings_dialog_calendar_format_validate (GtkEditable *editable,
                                              gpointer user_data)
{
    GtkWidget *entry = GTK_WIDGET (editable);
    GtkStyleContext *ctx = gtk_widget_get_style_context (entry);
    gchar *err = cal_settings_store_calendar_format_error (
        gtk_entry_get_text (GTK_ENTRY (entry)));

    (void) user_data;

    if (err == NULL)
    {
        gtk_style_context_remove_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, NULL);
    }
    else
    {
        gtk_style_context_add_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, err);
        g_free (err);
    }
}

/* 年月格式校验（2026-11-21 用户需求，形态同日期格式行）：自定义格式
 * 含非年月标签时提示首个非法标签——红框+tooltip，渲染端经 store 生效
 * getter 同步回退默认格式 */
static void
cal_settings_dialog_month_label_validate (GtkEditable *editable,
                                          gpointer user_data)
{
    GtkWidget *entry = GTK_WIDGET (editable);
    GtkStyleContext *ctx = gtk_widget_get_style_context (entry);
    const gchar *tag = cal_settings_store_find_month_label_invalid_tag (
        gtk_entry_get_text (GTK_ENTRY (entry)));

    (void) user_data;

    if (tag == NULL)
    {
        gtk_style_context_remove_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, NULL);
    }
    else
    {
        gchar *tip = g_strdup_printf (_ ("%s only supports year and month tags"),
                                      tag);

        gtk_style_context_add_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, tip);
        g_free (tip);
    }
}

static void
cal_settings_dialog_date_format_validate (GtkEditable *editable,
                                          gpointer user_data)
{
    GtkWidget *entry = GTK_WIDGET (editable);
    GtkStyleContext *ctx = gtk_widget_get_style_context (entry);
    const gchar *text = gtk_entry_get_text (GTK_ENTRY (entry));
    const gchar *tag = cal_settings_store_find_time_tag (text);

    (void) user_data;

    if (tag == NULL)
    {
        gtk_style_context_remove_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, NULL);
    }
    else
    {
        gchar *tip = g_strdup_printf (_ ("%s time tag is not available"), tag);

        gtk_style_context_add_class (ctx, GTK_STYLE_CLASS_ERROR);
        gtk_widget_set_tooltip_text (entry, tip);
        g_free (tip);
    }
}

/* 天气板块 handler（2026-12-22：weather.com.cn 实装） */
static void
cal_settings_dialog_weather_source_changed (GtkComboBox *combo,
                                            CalSettingsDialog *dialog)
{
    const gchar *id = gtk_combo_box_get_active_id (combo);

    if (id != NULL)
        g_object_set (G_OBJECT (dialog->store), "weather-source", id, NULL);
}

/* ── 天气城市候选搜索（toy1，防抖 600ms + 会话缓存）─────────────── */
/* 状态挂 city_combo 的 g_object data，随部件销毁释放；异步回调持
 * combo 引用，destroy 时置 destroyed 并取消在途请求。 */

#define WEATHER_CITY_SEARCH_DEBOUNCE_MS 600

typedef struct
{
    GtkWidget *combo;
    GtkEntry *entry;
    CalSettingsStore *store;    /* 借自 dialog，dialog 生命周期内有效 */
    guint debounce_id;
    guint generation;
    GCancellable *cancellable;
    gboolean populating;        /* 程序性回填候选列表，抑制反向写入 */
    gboolean destroyed;
    GHashTable *cache;          /* query -> GPtrArray(CalWeatherLocation*) */
} WeatherCitySearch;

typedef struct
{
    GObject *combo;             /* 引用，保 state 存活至回调结束 */
    guint generation;
    gchar *query;
} WeatherCitySearchCtx;

static void
weather_city_search_ctx_free (WeatherCitySearchCtx *ctx)
{
    if (ctx == NULL)
        return;
    g_clear_object (&ctx->combo);
    g_free (ctx->query);
    g_free (ctx);
}

static void
weather_city_search_fill (WeatherCitySearch *state, GPtrArray *results)
{
    GtkComboBoxText *combo = GTK_COMBO_BOX_TEXT (state->combo);
    guint i;

    state->populating = TRUE;
    gtk_combo_box_text_remove_all (combo);
    for (i = 0; i < results->len; i++)
    {
        CalWeatherLocation *loc = g_ptr_array_index (results, i);
        gchar *display = cal_weather_location_display (loc);

        gtk_combo_box_text_append (combo, loc->id, display);
        g_free (display);
    }
    state->populating = FALSE;
}

static void weather_city_search_popup_if_focused (WeatherCitySearch *state);

static void
weather_city_search_done (GObject *source, GAsyncResult *result,
                          gpointer user_data)
{
    WeatherCitySearchCtx *ctx = user_data;
    GtkWidget *combo = GTK_WIDGET (ctx->combo);
    WeatherCitySearch *state = g_object_get_data (G_OBJECT (combo),
                                                  "cal-weather-city-search");
    GError *error = NULL;
    GPtrArray *results;

    (void) source;
    results = cal_weather_search_finish (result, &error);
    if (state == NULL || state->destroyed
        || ctx->generation != state->generation)
    {
        if (results != NULL)
            g_ptr_array_unref (results);
        g_clear_error (&error);
        weather_city_search_ctx_free (ctx);
        return;
    }
    g_clear_error (&error);
    g_clear_object (&state->cancellable);
    if (results == NULL)
    {
        weather_city_search_ctx_free (ctx);
        return;
    }
    if (results->len == 0)
    {
        /* 空结果可能是 toy1 限流返回 "()"，不缓存以便稍后重试 */
        weather_city_search_fill (state, results);
        g_ptr_array_unref (results);
        weather_city_search_ctx_free (ctx);
        return;
    }
    g_hash_table_replace (state->cache, g_strdup (ctx->query), results);
    results = g_hash_table_lookup (state->cache, ctx->query);
    weather_city_search_fill (state, results);
    weather_city_search_popup_if_focused (state);
    weather_city_search_ctx_free (ctx);
}

static void
weather_city_search_popup_if_focused (WeatherCitySearch *state)
{
    if (gtk_widget_has_focus (GTK_WIDGET (state->entry))
        && gtk_widget_get_realized (state->combo))
        gtk_combo_box_popup (GTK_COMBO_BOX (state->combo));
}

/* 发起一次异步检索（接管 query 所有权） */
static void
weather_city_search_launch (WeatherCitySearch *state, gchar *query)
{
    WeatherCitySearchCtx *ctx;

    if (state->debounce_id != 0)
    {
        g_source_remove (state->debounce_id);
        state->debounce_id = 0;
    }
    if (state->cancellable != NULL)
    {
        g_cancellable_cancel (state->cancellable);
        g_clear_object (&state->cancellable);
    }
    state->generation++;
    state->cancellable = g_cancellable_new ();
    ctx = g_new0 (WeatherCitySearchCtx, 1);
    ctx->combo = g_object_ref (G_OBJECT (state->combo));
    ctx->generation = state->generation;
    ctx->query = query;
    cal_weather_search_async (ctx->query, state->cancellable,
                              weather_city_search_done, ctx);
}

static gboolean
weather_city_search_timeout (gpointer user_data)
{
    WeatherCitySearch *state = user_data;
    const gchar *text;
    gchar *query;
    GPtrArray *cached;

    state->debounce_id = 0;
    if (state->destroyed)
        return G_SOURCE_REMOVE;
    text = gtk_entry_get_text (state->entry);
    query = g_strdup (text != NULL ? text : "");
    g_strstrip (query);
    if (*query == '\0')
    {
        g_free (query);
        return G_SOURCE_REMOVE;
    }
    cached = g_hash_table_lookup (state->cache, query);
    if (cached != NULL)
    {
        weather_city_search_fill (state, cached);
        weather_city_search_popup_if_focused (state);
        g_free (query);
        return G_SOURCE_REMOVE;
    }
    weather_city_search_launch (state, query);
    return G_SOURCE_REMOVE;
}

/* 回车：立即检索当前文本并弹出候选下拉（缓存在先时同步弹出） */
static void
weather_city_search_activate (GtkEntry *entry, gpointer user_data)
{
    WeatherCitySearch *state = user_data;
    const gchar *text;
    gchar *query;
    GPtrArray *cached;

    (void) entry;
    if (state->destroyed)
        return;
    text = gtk_entry_get_text (state->entry);
    query = g_strdup (text != NULL ? text : "");
    g_strstrip (query);
    if (*query == '\0')
    {
        g_free (query);
        return;
    }
    cached = g_hash_table_lookup (state->cache, query);
    if (cached != NULL)
    {
        if (state->debounce_id != 0)
        {
            g_source_remove (state->debounce_id);
            state->debounce_id = 0;
        }
        weather_city_search_fill (state, cached);
        weather_city_search_popup_if_focused (state);
        g_free (query);
        return;
    }
    weather_city_search_launch (state, query);
}

static void
weather_city_cancel_pending (WeatherCitySearch *state)
{
    if (state->debounce_id != 0)
    {
        g_source_remove (state->debounce_id);
        state->debounce_id = 0;
    }
    if (state->cancellable != NULL)
    {
        g_cancellable_cancel (state->cancellable);
        g_clear_object (&state->cancellable);
    }
    state->generation++;
}

static void
weather_city_entry_changed (GtkEditable *editable, gpointer user_data)
{
    WeatherCitySearch *state = user_data;
    const gchar *text;
    const gchar *active_id;
    gboolean selection = FALSE;

    (void) editable;
    if (state->destroyed || state->populating)
        return;
    text = gtk_entry_get_text (state->entry);
    active_id = gtk_combo_box_get_active_id (GTK_COMBO_BOX (state->combo));
    if (active_id != NULL)
    {
        gchar *active_text = gtk_combo_box_text_get_active_text (
            GTK_COMBO_BOX_TEXT (state->combo));

        if (g_strcmp0 (active_text, text) == 0)
            selection = TRUE;
        g_free (active_text);
    }
    if (selection)
        return;                 /* 点选候选：由 combo changed 写入名称+ID */
    if (active_id != NULL)
    {
        /* 手动编辑后清掉旧选中项（重选同一候选仍能触发 changed） */
        state->populating = TRUE;
        gtk_combo_box_set_active (GTK_COMBO_BOX (state->combo), -1);
        state->populating = FALSE;
    }
    g_object_set (G_OBJECT (state->store), "weather-city",
                  text != NULL ? text : "", "weather-city-id", "", NULL);
    weather_city_cancel_pending (state);
    if (text != NULL)
    {
        gchar *trimmed = g_strdup (text);

        g_strstrip (trimmed);
        if (*trimmed != '\0')
            state->debounce_id = g_timeout_add (
                WEATHER_CITY_SEARCH_DEBOUNCE_MS,
                weather_city_search_timeout, state);
        g_free (trimmed);
    }
}

static void
weather_city_combo_changed (GtkComboBox *combo, gpointer user_data)
{
    WeatherCitySearch *state = user_data;
    const gchar *id;
    gchar *text;

    if (state->destroyed || state->populating)
        return;
    id = gtk_combo_box_get_active_id (combo);
    if (id == NULL)
        return;
    weather_city_cancel_pending (state);
    text = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (combo));
    g_object_set (G_OBJECT (state->store), "weather-city",
                  text != NULL ? text : "", "weather-city-id", id, NULL);
    g_free (text);
}

static void
weather_city_search_destroyed (GtkWidget *widget, gpointer user_data)
{
    WeatherCitySearch *state = user_data;

    (void) widget;
    state->destroyed = TRUE;
    weather_city_cancel_pending (state);
}

static void
weather_city_search_free (gpointer data)
{
    WeatherCitySearch *state = data;

    weather_city_cancel_pending (state);
    g_hash_table_unref (state->cache);
    g_slice_free (WeatherCitySearch, state);
}

static void
weather_city_search_init (GtkWidget *combo, GtkWidget *entry,
                          CalSettingsStore *store)
{
    WeatherCitySearch *state = g_slice_new0 (WeatherCitySearch);
    const gchar *initial = cal_settings_store_get_weather_city (store);

    state->combo = combo;
    state->entry = GTK_ENTRY (entry);
    state->store = store;
    state->cache = g_hash_table_new_full (
        g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_ptr_array_unref);
    g_object_set_data_full (G_OBJECT (combo), "cal-weather-city-search",
                            state, weather_city_search_free);
    g_signal_connect (G_OBJECT (combo), "destroy",
                      G_CALLBACK (weather_city_search_destroyed), state);
    /* 初始文本先回填再接线，避免触发搜索/清空 ID */
    gtk_entry_set_text (GTK_ENTRY (entry), initial != NULL ? initial : "");
    g_signal_connect (G_OBJECT (entry), "changed",
                      G_CALLBACK (weather_city_entry_changed), state);
    g_signal_connect (G_OBJECT (entry), "activate",
                      G_CALLBACK (weather_city_search_activate), state);
    g_signal_connect (G_OBJECT (combo), "changed",
                      G_CALLBACK (weather_city_combo_changed), state);
}

/* 年月标签格式改版为 format-row 双态（验收调整批次 F3/F4：默认 "%Y %B"，
 * 见 cal_settings_dialog_new "月历面板"块装配；独立构建器撤销） */

/* ── 弹窗布局区块（阶段 10：双列表合并单树 + 4 段组序，design.md §3.19）── */
/* 段序 = 左栏启用 → 右栏启用 → 左栏停用 → 右栏停用（启用为主分组、栏别
 * 次级；用户定夺：启用模块优先关注）；停用模块保留栏别（重新启用回到
 * 原栏）；天气模块（2026-12-22 weather.com.cn 实装）默认不勾选不出现在
 * 弹窗，勾选后按设置拉取并显示天气。 */

static void cal_settings_dialog_layout_commit (CalLayoutState *state);
static void cal_settings_dialog_layout_buttons_update (CalLayoutState *state);

/* 布局条目（模块 id + 栏别 + 显示开关 + 栏内排序键；未列出模块
 * enabled = 模块 default_enabled、order = 注册默认序） */
typedef struct
{
    gchar *id;
    gchar column;           /* 'L' / 'R' */
    gboolean enabled;
    gint order;             /* 布局串中的栏内序（未列出 = default_order） */
    gint reg_index;         /* 注册序（稳定排序的次级键） */
} CalLayoutEntry;

static void
cal_layout_entry_free (gpointer data)
{
    CalLayoutEntry *e = data;

    g_free (e->id);
    g_slice_free (CalLayoutEntry, e);
}

/* 段序键（0..3，见区块头注释） */
static gint
cal_settings_dialog_layout_segment (gboolean enabled, gchar column)
{
    if (enabled)
        return column == 'L' ? 0 : 1;
    return column == 'L' ? 2 : 3;
}

/* 展示序 = (段, 栏内序, 注册序)——段为主键（启用优先 4 段），栏内序
 * 即存储位置序（批次 G 存储序语义保留） */
static gint
cal_layout_entry_compare (gconstpointer a, gconstpointer b)
{
    const CalLayoutEntry *ea = *(CalLayoutEntry * const *) a;
    const CalLayoutEntry *eb = *(CalLayoutEntry * const *) b;
    gint sa = cal_settings_dialog_layout_segment (ea->enabled, ea->column);
    gint sb = cal_settings_dialog_layout_segment (eb->enabled, eb->column);

    if (sa != sb)
        return sa - sb;
    if (ea->order != eb->order)
        return ea->order - eb->order;
    return ea->reg_index - eb->reg_index;
}

static void
cal_layout_state_free (gpointer data)
{
    g_slice_free (CalLayoutState, data);
}

/* 当前布局放置：解析 store 布局串 + 注册表默认位置，按展示序（4 段）
 * 排序后输出单数组 */
static void
cal_settings_dialog_layout_entries (CalSettingsStore *store,
                                    GPtrArray *entries)  /* CalLayoutEntry* */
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
        gboolean enabled = m->default_enabled;  /* 未列入布局串 = 模块初始
                                                 * 启用态（天气 FALSE） */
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
        e->column = column;
        e->enabled = enabled;
        e->order = order;
        e->reg_index = (gint) i;
        g_ptr_array_add (entries, e);
    }
    g_ptr_array_unref (layout);

    g_ptr_array_sort (entries, cal_layout_entry_compare);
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

/* 行辅助读取 */
static gchar
layout_row_column (CalLayoutState *state, GtkTreeIter *iter)
{
    gchar *c = NULL;
    gchar out = 'L';

    gtk_tree_model_get (GTK_TREE_MODEL (state->model), iter, 3, &c, -1);
    if (c != NULL && c[0] == 'R')
        out = 'R';
    g_free (c);
    return out;
}

static gboolean
layout_row_enabled (CalLayoutState *state, GtkTreeIter *iter)
{
    gboolean enabled = TRUE;

    gtk_tree_model_get (GTK_TREE_MODEL (state->model), iter, 0, &enabled, -1);
    return enabled;
}

/* 栏别列显示（"L"/"R" → 左栏/右栏） */
static void
cal_settings_dialog_layout_column_data (GtkTreeViewColumn *col,
                                        GtkCellRenderer *cell,
                                        GtkTreeModel *model,
                                        GtkTreeIter *iter,
                                        gpointer data)
{
    gchar *c = NULL;

    (void) col;
    (void) data;
    gtk_tree_model_get (model, iter, 3, &c, -1);
    g_object_set (cell, "text",
                  (c != NULL && c[0] == 'R') ? _ ("Right") : _ ("Left"),
                  NULL);
    g_free (c);
}

/* 移到目标段末尾：段内最后一行之后的第一行之前（无后段 = 移到列表
 * 末尾）。段序连续性由刷新（规范段序）与跨组动作（落段末）共同维护 */
static void
cal_settings_dialog_layout_move_to_segment_end (CalLayoutState *state,
                                                GtkTreeIter *iter,
                                                gint target_seg)
{
    GtkTreeIter scan, first_later = { 0 };
    gboolean valid, have_later = FALSE;

    valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (state->model),
                                           &scan);
    while (valid)
    {
        if (!have_later
            && cal_settings_dialog_layout_segment (
                   layout_row_enabled (state, &scan),
                   layout_row_column (state, &scan)) > target_seg)
        {
            first_later = scan;
            have_later = TRUE;
        }
        valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (state->model),
                                          &scan);
    }
    if (have_later)
        gtk_list_store_move_before (state->model, iter, &first_later);
    else
        gtk_list_store_move_before (state->model, iter, NULL);
}

/* 勾选切换：翻显示开关 → 行移到所属新段末尾（栏别不变）→ 提交 */
static void
on_layout_enabled_toggled (GtkCellRendererToggle *cell, gchar *path_str,
                           CalLayoutState *state)
{
    GtkTreeIter iter, moved;
    GtkTreePath *path;
    gboolean enabled;

    (void) cell;
    path = gtk_tree_path_new_from_string (path_str);
    if (!gtk_tree_model_get_iter (GTK_TREE_MODEL (state->model), &iter, path))
    {
        gtk_tree_path_free (path);
        return;
    }
    gtk_tree_path_free (path);

    enabled = layout_row_enabled (state, &iter);
    gtk_list_store_set (state->model, &iter, 0, !enabled, -1);
    moved = iter;
    cal_settings_dialog_layout_move_to_segment_end (
        state, &moved,
        cal_settings_dialog_layout_segment (!enabled,
                                            layout_row_column (state, &moved)));
    cal_settings_dialog_layout_buttons_update (state);
    cal_settings_dialog_layout_commit (state);
}

/* ↔ 切栏：栏别翻转 → 行移到目标栏对应段末尾 → 提交（停用行同样有效
 * ——只改记住的栏别，重新启用即回新栏） */
static void
on_layout_switch (GtkButton *b, CalLayoutState *state)
{
    GtkTreeIter iter, moved;
    GtkTreeModel *model;
    gchar column;
    gboolean enabled;

    (void) b;
    if (!gtk_tree_selection_get_selected (
            gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
            &model, &iter))
        return;
    column = layout_row_column (state, &iter);
    enabled = layout_row_enabled (state, &iter);
    gtk_list_store_set (state->model, &iter, 3,
                        column == 'L' ? "R" : "L", -1);
    moved = iter;
    cal_settings_dialog_layout_move_to_segment_end (
        state, &moved,
        cal_settings_dialog_layout_segment (enabled, column == 'L' ? 'R' : 'L'));
    cal_settings_dialog_layout_buttons_update (state);
    cal_settings_dialog_layout_commit (state);
}

/* ↑/↓ 段内移动（跨段边界拒绝——按钮已按边界置灰，双保险） */
static void
cal_settings_dialog_layout_move (CalLayoutState *state, gint delta)
{
    GtkTreeIter iter, other;
    GtkTreeModel *model;
    GtkTreePath *path;
    gint seg, seg_other;

    if (!gtk_tree_selection_get_selected (
            gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
            &model, &iter))
        return;
    path = gtk_tree_model_get_path (model, &iter);
    if (delta < 0)
        gtk_tree_path_prev (path);
    else
        gtk_tree_path_next (path);
    if (!gtk_tree_model_get_iter (model, &other, path))
    {
        gtk_tree_path_free (path);
        return;                     /* 已在端点（按钮本应置灰，双保险） */
    }
    gtk_tree_path_free (path);
    seg = cal_settings_dialog_layout_segment (layout_row_enabled (state, &iter),
                                              layout_row_column (state, &iter));
    seg_other = cal_settings_dialog_layout_segment (
        layout_row_enabled (state, &other), layout_row_column (state, &other));
    if (seg != seg_other)
        return;
    gtk_list_store_swap (state->model, &iter, &other);
    /* 交换后 iter 仍指向被移动行——恢复选中并刷新按钮态（批次 G/K 同源） */
    gtk_tree_selection_select_iter (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        &iter);
    cal_settings_dialog_layout_buttons_update (state);
    cal_settings_dialog_layout_commit (state);
}

static void
on_layout_up (GtkButton *b, CalLayoutState *state)
{
    (void) b;
    cal_settings_dialog_layout_move (state, -1);
}

static void
on_layout_down (GtkButton *b, CalLayoutState *state)
{
    (void) b;
    cal_settings_dialog_layout_move (state, +1);
}

/* 依选中位置刷新按钮可点状态：无选中 ↔/↑/↓ 全灰；↑/↓ 按段内边界 */
static void
cal_settings_dialog_layout_buttons_update (CalLayoutState *state)
{
    GtkTreeIter iter;
    GtkTreeModel *model;
    gboolean have, first_in_seg = TRUE, last_in_seg = TRUE;
    gint seg = 0;

    have = gtk_tree_selection_get_selected (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        &model, &iter);
    if (have)
    {
        GtkTreePath *path = gtk_tree_model_get_path (model, &iter);
        GtkTreePath *probe;
        GtkTreeIter other;

        seg = cal_settings_dialog_layout_segment (
            layout_row_enabled (state, &iter),
            layout_row_column (state, &iter));

        probe = gtk_tree_path_copy (path);
        if (gtk_tree_path_prev (probe)
            && gtk_tree_model_get_iter (model, &other, probe))
        {
            first_in_seg = cal_settings_dialog_layout_segment (
                layout_row_enabled (state, &other),
                layout_row_column (state, &other)) != seg;
        }
        gtk_tree_path_free (probe);

        probe = gtk_tree_path_copy (path);
        gtk_tree_path_next (probe);
        if (gtk_tree_model_get_iter (model, &other, probe))
        {
            last_in_seg = cal_settings_dialog_layout_segment (
                layout_row_enabled (state, &other),
                layout_row_column (state, &other)) != seg;
        }
        gtk_tree_path_free (probe);
        gtk_tree_path_free (path);
    }
    gtk_widget_set_sensitive (state->btn_switch, have);
    gtk_widget_set_sensitive (state->btn_up, have && !first_in_seg);
    gtk_widget_set_sensitive (state->btn_down, have && !last_in_seg);
}

/* 选中变化 → 刷按钮态 */
static void
cal_settings_dialog_layout_selection_changed (GtkTreeSelection *sel,
                                              CalLayoutState *state)
{
    (void) sel;
    cal_settings_dialog_layout_buttons_update (state);
}

static void
cal_settings_dialog_layout_refresh (CalLayoutState *state)
{
    GPtrArray *entries = g_ptr_array_new_with_free_func (cal_layout_entry_free);
    GtkTreeIter iter;
    guint i;

    gtk_list_store_clear (state->model);
    cal_settings_dialog_layout_entries (state->store, entries);

    for (i = 0; i < entries->len; i++)
    {
        CalLayoutEntry *e = g_ptr_array_index (entries, i);
        gchar column_str[2] = { e->column, '\0' };

        gtk_list_store_append (state->model, &iter);
        gtk_list_store_set (state->model, &iter,
                            0, e->enabled,
                            1, cal_settings_dialog_module_display (e->id),
                            2, e->id,
                            3, column_str, -1);
    }

    g_ptr_array_unref (entries);
    cal_settings_dialog_layout_buttons_update (state);
}

/* 提交（统一编码）：按行序编码为布局串（段序 = 行序；栏内序 = 位置）；
 * 占位行跳过；enabled 取行勾选 */
static void
cal_settings_dialog_layout_commit (CalLayoutState *state)
{
    GString *out = g_string_new (NULL);
    GtkTreeIter iter;
    gboolean valid;

    valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (state->model),
                                           &iter);
    while (valid)
    {
        gchar *id, *column;
        gboolean enabled;

        gtk_tree_model_get (GTK_TREE_MODEL (state->model), &iter,
                            0, &enabled, 2, &id, 3, &column, -1);
        if (out->len > 0)
            g_string_append_c (out, '\n');
        g_string_append_printf (out, "%s|%s|%d", column, id,
                                enabled ? 1 : 0);
        g_free (id);
        g_free (column);
        valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (state->model),
                                          &iter);
    }
    cal_settings_store_set_popup_modules (state->store, out->str);
    g_string_free (out, TRUE);
}

static GtkWidget *
cal_settings_dialog_build_layout (CalSettingsDialog *dialog)
{
    CalLayoutState *state = g_slice_new0 (CalLayoutState);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *listrow = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *btns = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
    GtkTreeViewColumn *col;
    GtkCellRenderer *cell;
    struct { const gchar *label; GCallback cb; } defs[] = {
        { "↔", G_CALLBACK (on_layout_switch) },
        { "↑", G_CALLBACK (on_layout_up) },
        { "↓", G_CALLBACK (on_layout_down) },
    };
    guint k;

    state->store = dialog->store;
    state->model = gtk_list_store_new (4, G_TYPE_BOOLEAN, G_TYPE_STRING,
                                       G_TYPE_STRING, G_TYPE_STRING);
    state->treeview = gtk_tree_view_new_with_model (
        GTK_TREE_MODEL (state->model));

    /* 启用勾选列：显示开关 */
    cell = gtk_cell_renderer_toggle_new ();
    g_signal_connect (G_OBJECT (cell), "toggled",
                      G_CALLBACK (on_layout_enabled_toggled), state);
    col = gtk_tree_view_column_new_with_attributes (_ ("Enabled"), cell,
                                                    "active", 0, NULL);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);

    /* 模块列 */
    cell = gtk_cell_renderer_text_new ();
    col = gtk_tree_view_column_new_with_attributes (_ ("Module"), cell,
                                                    "text", 1, NULL);
    gtk_tree_view_column_set_expand (col, TRUE);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);

    /* 栏别列：显示经 data func（L/R → 左栏/右栏） */
    cell = gtk_cell_renderer_text_new ();
    col = gtk_tree_view_column_new_with_attributes (_ ("Column"), cell, NULL);
    gtk_tree_view_column_set_cell_data_func (
        col, cell, cal_settings_dialog_layout_column_data, NULL, NULL);
    gtk_tree_view_append_column (GTK_TREE_VIEW (state->treeview), col);

    /* 列表直装（验收调整批次 F10）：无内层滚动容器——TreeView 自然高 =
     * 全部行，内容全展示；溢出由对话框外层整体滚动条承担 */
    gtk_box_pack_start (GTK_BOX (listrow), state->treeview, TRUE, TRUE, 0);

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

    for (k = 0; k < G_N_ELEMENTS (defs); k++)
    {
        GtkWidget *b = gtk_button_new_with_label (defs[k].label);

        g_signal_connect (G_OBJECT (b), "clicked", defs[k].cb, state);
        gtk_box_pack_start (GTK_BOX (btns), b, FALSE, FALSE, 0);
        if (k == 0) state->btn_switch = b;
        else if (k == 1) state->btn_up = b;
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
    gtk_box_pack_start (GTK_BOX (box), listrow, FALSE, FALSE, 0);

    g_signal_connect (
        gtk_tree_view_get_selection (GTK_TREE_VIEW (state->treeview)),
        "changed", G_CALLBACK (cal_settings_dialog_layout_selection_changed),
        state);
    /* 不监听 store：本区块是该值唯一写入者（批次 L，同世界时钟/节日
     * 列表；外部编辑兜底 = 重开对话框/重载面板） */

    cal_settings_dialog_layout_refresh (state);
    g_object_set_data_full (G_OBJECT (box), "cal-layout-state", state,
                            cal_layout_state_free);
    return box;
}

/* 块间分割线（阶段 6 U-1 六分块） */
/* 按 feature id 取设置内容块（阶段 6 U-1：分块固定装配，对话框按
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
    GtkWidget *panel_spacer;    /* ① 面板标签头部前空行（高度后量回填） */

    g_return_val_if_fail (XFCE_IS_PANEL_PLUGIN (plugin), NULL);
    g_return_val_if_fail (CAL_IS_SETTINGS_STORE (store), NULL);
    g_return_val_if_fail (owner != NULL, NULL);

    dialog = g_slice_new0 (CalSettingsDialog);
    dialog->plugin = plugin;
    dialog->owner = owner;
    dialog->store = g_object_ref (store);

    dialog->dialog = xfce_titled_dialog_new ();
    gtk_widget_set_name (dialog->dialog, "calendar-settings");
    gtk_window_set_title (GTK_WINDOW (dialog->dialog), _("StarCal"));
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

    /* ── 六分块（阶段 10 重排：弹窗布局提前至第二位；2026-11-21 增
     *    日期详情板块）────────────────────────────────────────── */

    /* ① 面板标签（与其他板块一致：头部前加空行与首行信息隔开——空行
     * 高度 = section_row_height，在下方网格装配后量取回填） */
    panel_spacer = gtk_label_new (NULL);
    gtk_box_pack_start (GTK_BOX (body), panel_spacer, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (body),
                        cal_settings_dialog_section_header (_ ("Panel label")),
                        FALSE, FALSE, 0);
    /* 统一网格（2026-11-21 对齐改版）：①—⑥ 全部板块挂入同一 Grid——
     * 跨板块列宽均分只在单一 Grid 内生效（世界时钟对齐三轮教训），列
     * 语义 = col 0 勾选指示器 / col 1 文案（一律 halign START）/ col 2-3
     * 控件；每行勾选框指示器、文案与跨板块控件 x 恒对齐。grid hexpand =
     * 伸展至正文宽（与弹窗布局树块对齐），多余宽由 col 3 的 hexpand
     * 输入框与 span 2-3 的 hexpand 下拉吸收 */
    grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (grid), 8);
    gtk_widget_set_hexpand (grid, TRUE);
    cal_settings_dialog_build_font_row (dialog, GTK_GRID (grid), 0,
                                        _ ("Panel font:"),
                                        "panel-font", "panel-font-enabled");
    /* 格式行（验收调整批次 F3 通用化）：默认态输入框置灰不可点（同字体
     * 行未勾选形态），行自同步（format-row.h） */
    cal_format_mode_row_attach (dialog->store, _ ("Label format:"),
                                "label-format", "label-format-mode",
                                cal_settings_store_get_default_format (),
                                GTK_GRID (grid), 1, NULL);
    /* 显示提示（阶段 10 自提示格式行拆出单列一行）：裸勾选框 col 0 + 文案
     * col 1（对齐改版——勾选指示器与各行文案统一列位，形态同字体行） */
    {
        GtkWidget *check = gtk_check_button_new ();
        GtkWidget *label = gtk_label_new (_ ("Show tooltip"));

        gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (check),
                                      cal_settings_store_get_tooltip_enabled (dialog->store));
        gtk_widget_set_halign (label, GTK_ALIGN_START);
        gtk_grid_attach (GTK_GRID (grid), check, 0, 2, 1, 1);
        gtk_grid_attach (GTK_GRID (grid), label, 1, 2, 1, 1);
        g_signal_connect (G_OBJECT (check), "toggled",
                          G_CALLBACK (cal_settings_dialog_tooltip_toggled),
                          dialog);
        dialog->tooltip_check = check;
    }
    cal_format_mode_row_attach (dialog->store, _ ("Tooltip format:"),
                                "tooltip-format", "tooltip-format-mode",
                                cal_settings_store_get_default_tooltip_format (),
                                GTK_GRID (grid), 3, NULL);

    /* 空行高度 = 实际行高（批 R3 用户公式：行高 + 2×行间距——前后各
     * 6px 间距 + 本空行恰为公式值）；量取格式行输入框的自然高度，回填
     * ①面板标签头部前空行——必须在后续各板块空行装配前完成（各板块
     * 头部前空行高度都取此值） */
    {
        GtkWidget *entry = gtk_grid_get_child_at (GTK_GRID (grid), 3, 1);

        gtk_widget_get_preferred_height (entry, NULL,
                                         &dialog->section_row_height);
        gtk_widget_set_size_request (panel_spacer, -1,
                                     dialog->section_row_height);
    }

    /* ② 弹窗布局（标题与内容块挂入统一网格，span 4 保持整行宽） */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Popup layout"));
        GtkWidget *spacer = gtk_label_new (NULL);

        /* 空行（批 R3 公式：行高 + 前后各 6px 行间距） */
        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_grid_attach (GTK_GRID (grid), spacer, 0, 4, 4, 1);
        gtk_grid_attach (GTK_GRID (grid), hdr, 0, 5, 4, 1);
        gtk_grid_attach (GTK_GRID (grid),
                         cal_settings_dialog_build_layout (dialog),
                         0, 6, 4, 1);
    }

    /* ③ 月历面板（标题挂入统一网格） */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Month calendar"));
        GtkWidget *spacer = gtk_label_new (NULL);
        GtkWidget *wn_check = gtk_check_button_new ();
        GtkWidget *wn_label = gtk_label_new (_ ("Week number"));
        const CalFeature * const *features;
        gsize n, i;

        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_grid_attach (GTK_GRID (grid), spacer, 0, 7, 4, 1);
        gtk_grid_attach (GTK_GRID (grid), hdr, 0, 8, 4, 1);

        /* 行 1：周次（裸勾选框 col 0 + 文案 col 1——与显示提示/传统历法行
         * 同构，三行指示器同宽恒对齐；文案点击不切换用户不强求）+ 周起始
         * （文案 col 2 右对齐挨着下拉 col 3；验收调整批次 F4 单行保留） */
        gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (wn_check),
                                      cal_settings_store_get_week_number (dialog->store));
        g_signal_connect (G_OBJECT (wn_check), "toggled",
                          G_CALLBACK (cal_settings_dialog_week_number_toggled),
                          dialog);
        gtk_widget_set_halign (wn_label, GTK_ALIGN_START);
        gtk_grid_attach (GTK_GRID (grid), wn_check, 0, 9, 1, 1);
        gtk_grid_attach (GTK_GRID (grid), wn_label, 1, 9, 1, 1);
        cal_settings_dialog_build_week_start (dialog, GTK_GRID (grid), 9);

        /* 行 2：年月格式独立成行（双态，默认 "%Y %B"；验收调整批次 F3/F4）
         * + 非年月标签实时校验（红框+tooltip，渲染回退默认） */
        {
            GtkWidget *entry;

            cal_format_mode_row_attach (dialog->store, _ ("Month label format:"),
                                        "month-label-format",
                                        "month-label-format-mode",
                                        cal_settings_store_get_default_month_label_format (),
                                        GTK_GRID (grid), 10, &entry);
            g_signal_connect (G_OBJECT (entry), "changed",
                              G_CALLBACK (cal_settings_dialog_month_label_validate),
                              NULL);
            /* 构建态主动校验一次（store notify 仅变化时触发，既有教训） */
            cal_settings_dialog_month_label_validate (GTK_EDITABLE (entry),
                                                      NULL);
        }

        /* provider 单行控件（traditional：启用勾选框+历法下拉）——统一列
         * 语义挂入网格 */
        features = cal_features_get_all (&n);
        for (i = 0; i < n; i++)
        {
            if (features[i]->create_settings_row == NULL)
                continue;
            features[i]->create_settings_row (store, GTK_GRID (grid), 11);
        }
    }
    /* ④ 世界时钟 */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("World clock"));
        GtkWidget *spacer = gtk_label_new (NULL);
        GtkWidget *block = cal_settings_dialog_feature_block ("worldclock",
                                                              store);

        /* 空行（批 R3 公式：行高 + 前后各 6px 行间距） */
        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_grid_attach (GTK_GRID (grid), spacer, 0, 12, 4, 1);
        gtk_grid_attach (GTK_GRID (grid), hdr, 0, 13, 4, 1);
        if (block != NULL)
            gtk_grid_attach (GTK_GRID (grid), block, 0, 14, 4, 1);
    }

    /* ⑤ 日期详情（2026-11-21 新增）：弹窗 date-detail 模块三格式行——
     * 日期格式生效（默认 = 公历行现行 "%x %A"；自定义含时间类标签 =
     * 不可用：红框+tooltip 实时提示该标签，渲染回退默认——扫描助手
     * find_time_tag 内置于 store 生效 getter，两处共用）；历法格式
     * 2026-12-21 实装（农历类标签白名单 %C/%Y/%y/%M/%m/%d/%D，仅中国
     * 农历/寿星农历适用）；节日格式已实装 */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Date details"));
        GtkWidget *spacer = gtk_label_new (NULL);

        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_grid_attach (GTK_GRID (grid), spacer, 0, 15, 4, 1);
        gtk_grid_attach (GTK_GRID (grid), hdr, 0, 16, 4, 1);
    }
    {
        GtkWidget *entry;

        cal_format_mode_row_attach (dialog->store, _ ("Date format:"),
                                    "date-format", "date-format-mode",
                                    cal_settings_store_get_default_date_format (),
                                    GTK_GRID (grid), 17, &entry);
        g_signal_connect (G_OBJECT (entry), "changed",
                          G_CALLBACK (cal_settings_dialog_date_format_validate),
                          NULL);
        /* 构建态主动校验一次（store notify 仅变化时触发，既有教训） */
        cal_settings_dialog_date_format_validate (GTK_EDITABLE (entry), NULL);
    }
    /* 历法格式：2026-12-21 实装——默认态显示默认格式串；无法识别标签
     * → 红框+tooltip 报错（渲染回退默认串），仅农历类历法消费 */
    {
        GtkWidget *entry;

        cal_format_mode_row_attach (dialog->store, _ ("Calendar format:"),
                                    "calendar-format", "calendar-format-mode",
                                    cal_settings_store_get_default_calendar_format (),
                                    GTK_GRID (grid), 18, &entry);
        g_signal_connect (G_OBJECT (entry), "changed",
                          G_CALLBACK (cal_settings_dialog_calendar_format_validate),
                          NULL);
        /* 构建态主动校验一次（store notify 仅变化时触发，既有教训） */
        cal_settings_dialog_calendar_format_validate (GTK_EDITABLE (entry),
                                                      NULL);
    }
    /* 节日格式：已实装——默认态显示默认格式串（参照日期格式行）；
     * 配对失败/无法识别标签 → 红框+tooltip 报错（渲染回退默认串） */
    {
        GtkWidget *entry;

        cal_format_mode_row_attach (dialog->store, _ ("Festival format:"),
                                    "festival-format", "festival-format-mode",
                                    cal_settings_store_get_default_festival_format (),
                                    GTK_GRID (grid), 19, &entry);
        g_signal_connect (G_OBJECT (entry), "changed",
                          G_CALLBACK (cal_settings_dialog_festival_format_validate),
                          NULL);
        /* 构建态主动校验一次（store notify 仅变化时触发，既有教训） */
        cal_settings_dialog_festival_format_validate (GTK_EDITABLE (entry),
                                                      NULL);
    }

    /* ⑥ 节日（2026-11-21 板块名"节日选择"→"节日"） */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Festival"));
        GtkWidget *spacer = gtk_label_new (NULL);
        GtkWidget *block = cal_settings_dialog_feature_block ("traditional",
                                                              store);

        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_grid_attach (GTK_GRID (grid), spacer, 0, 20, 4, 1);
        gtk_grid_attach (GTK_GRID (grid), hdr, 0, 21, 4, 1);
        if (block != NULL)
            gtk_grid_attach (GTK_GRID (grid), block, 0, 22, 4, 1);
    }

    /* ⑦ 天气（2026-12-22 weather.com.cn 实装）——天气源 = 下拉（中国
     * 天气网默认，移除 CMA；Open-Meteo/wttr.in 保留作后续实现占位）；
     * 城市 = 可输入下拉框，输入防抖调 toy1 搜索候选，点选保存名称与
     * 9/12 位位置 ID。 */
    {
        GtkWidget *hdr = cal_settings_dialog_section_header (_ ("Weather"));
        GtkWidget *spacer = gtk_label_new (NULL);
        GtkWidget *source_label = gtk_label_new (_ ("Weather source:"));
        GtkWidget *source_combo = gtk_combo_box_text_new ();
        GtkWidget *city_label = gtk_label_new (_ ("City:"));
        GtkWidget *city_combo = gtk_combo_box_text_new_with_entry ();
        GtkWidget *city_entry;

        gtk_widget_set_size_request (spacer, -1,
                                     dialog->section_row_height);
        gtk_grid_attach (GTK_GRID (grid), spacer, 0, 23, 4, 1);
        gtk_grid_attach (GTK_GRID (grid), hdr, 0, 24, 4, 1);

        /* 天气源：col 1 文案 + col 2-3 下拉（id 持久化；中国天气网作
         * 默认，Open-Meteo/wttr.in 保留为后续天气源实现占位） */
        gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (source_combo),
                                   CAL_WEATHER_SOURCE_DEFAULT,
                                   _ ("China Weather Network"));
        gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (source_combo),
                                   CAL_WEATHER_SOURCE_OPEN_METEO,
                                   "Open-Meteo");
        gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (source_combo),
                                   CAL_WEATHER_SOURCE_WTTR, "wttr.in");
        if (!gtk_combo_box_set_active_id (
                GTK_COMBO_BOX (source_combo),
                cal_settings_store_get_weather_source (dialog->store)))
            gtk_combo_box_set_active (GTK_COMBO_BOX (source_combo), 0);
        g_signal_connect (G_OBJECT (source_combo), "changed",
                          G_CALLBACK (cal_settings_dialog_weather_source_changed),
                          dialog);
        gtk_widget_set_halign (source_label, GTK_ALIGN_START);
        gtk_grid_attach (GTK_GRID (grid), source_label, 1, 25, 1, 1);
        gtk_widget_set_hexpand (source_combo, TRUE);
        gtk_grid_attach (GTK_GRID (grid), source_combo, 2, 25, 2, 1);

        /* 城市：可输入下拉框（has_entry）；候选由 toy1 检索填充 */
        city_entry = gtk_bin_get_child (GTK_BIN (city_combo));
        weather_city_search_init (city_combo, city_entry, dialog->store);
        gtk_widget_set_halign (city_label, GTK_ALIGN_START);
        gtk_grid_attach (GTK_GRID (grid), city_label, 1, 26, 1, 1);
        gtk_widget_set_hexpand (city_combo, TRUE);
        gtk_grid_attach (GTK_GRID (grid), city_combo, 2, 26, 2, 1);
    }
    gtk_box_pack_start (GTK_BOX (body), grid, FALSE, FALSE, 0);

    {
        GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL);

        gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                        GTK_POLICY_AUTOMATIC,
                                        GTK_POLICY_AUTOMATIC);
        /* F10 修正：滚动窗默认只上报子件**最小**请求（自然=最小）——
         * 对话框自然宽/高被压到最小值，窗口必窄+横向滚动条必现。
         * 开启自然尺寸传播后，对话框自然请求 = body 自然尺寸（宽度
         * 随内容、默认高计算才成立）；最小请求仍小 = 可收缩出滚动条 */
        gtk_scrolled_window_set_propagate_natural_width (
            GTK_SCROLLED_WINDOW (scroll), TRUE);
        gtk_scrolled_window_set_propagate_natural_height (
            GTK_SCROLLED_WINDOW (scroll), TRUE);
        gtk_container_add (GTK_CONTAINER (scroll), body);
        gtk_widget_set_vexpand (scroll, TRUE);
        gtk_box_pack_start (GTK_BOX (content), scroll, TRUE, TRUE, 0);
    }

    /* 全部装配完成后遍历：下拉框滚轮 = 滚动设置页（含 feature 块内
     * 下拉框与占位开关关闭时未创建的语言下拉——后者自然缺席） */
    gtk_container_forall (GTK_CONTAINER (content),
                          cal_settings_dialog_combo_scroll_walk, NULL);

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
    /* 窗口尺寸（F10）：用户拖拽 → 记忆高度落盘 */
    g_signal_connect (G_OBJECT (dialog->dialog), "configure-event",
                      G_CALLBACK (cal_settings_dialog_on_configure), dialog);

    cal_settings_dialog_sync (dialog);
    gtk_widget_show_all (content);

    return dialog;
}

void
cal_settings_dialog_show (CalSettingsDialog *dialog)
{
    g_return_if_fail (dialog != NULL);

    cal_settings_dialog_sync (dialog);
    /* 首次呈现前定尺寸（F10）：宽度随内容、高度 = min(内容, 显示器 2/3)
     * 或记忆值；已可见（语言重建复用）不重设 */
    if (!gtk_widget_get_visible (dialog->dialog))
        cal_settings_dialog_apply_default_size (dialog);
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
