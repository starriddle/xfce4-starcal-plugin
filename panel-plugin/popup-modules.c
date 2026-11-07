/*
 * panel-plugin/popup-modules.c - 弹窗两栏模块框架实现（design.md §3.8/§3.19）
 */

#include "popup-modules.h"
#include "calendar-grid.h"
#include <glib/gi18n.h>

/* ── 核心模块：gregorian-detail（右栏首块，design.md §3.19） ─────── */

static GtkWidget *
gregorian_detail_create (CalSettingsStore *store)
{
    GtkWidget *label = gtk_label_new (NULL);

    (void) store;
    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (label), 0.0);
    gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
    return label;
}

static void
gregorian_detail_update (CalSettingsStore *store, GtkWidget *widget,
                         GDateTime *selected)
{
    GDateTime *now = g_date_time_new_now_local ();
    gchar *date_line = g_date_time_format (selected, "%Y-%m-%d %A");
    gchar *time_line = g_date_time_format (now, "%H:%M:%S");
    gchar *text = g_strconcat (date_line, "\n", time_line, NULL);

    (void) store;
    gtk_label_set_text (GTK_LABEL (widget), text);
    g_free (text);
    g_free (date_line);
    g_free (time_line);
    g_date_time_unref (now);
}

static const CalPopupModule gregorian_detail_module =
{
    "gregorian-detail",
    NULL,                       /* 无标题（右栏首块即面板详情） */
    "right", 0,
    gregorian_detail_create,
    gregorian_detail_update,
};

/* ── 注册表 ─────────────────────────────────────────────────────── */

const CalPopupModule * const *
cal_popup_modules_get_registered (gsize *n)
{
    /* 核心 2 个 + 各 feature 贡献（traditional 2 个；阶段 4 worldclock 在此
     * 追加其贡献的模块集）。NULL 结尾 */
    static const CalPopupModule *modules[8];
    static gsize module_count = 0;
    static gsize initialized = 0;

    if (g_once_init_enter (&initialized))
    {
        gsize count = 0;
        const CalFeature * const *features;
        gsize n_features, i;

        modules[count++] = cal_month_grid_module ();          /* 左 0 */
        modules[count++] = &gregorian_detail_module;          /* 右 0 */

        features = cal_features_get_all (&n_features);
        for (i = 0; i < n_features; i++)
        {
            const CalPopupModule *feature_modules;
            gsize n_modules, j;

            if (features[i]->get_popup_modules == NULL)
                continue;
            feature_modules = features[i]->get_popup_modules (&n_modules);
            for (j = 0; j < n_modules
                        && count < G_N_ELEMENTS (modules) - 1; j++)
                modules[count++] = &feature_modules[j];
        }
        modules[count] = NULL;
        module_count = count;
        g_once_init_leave (&initialized, 1);
    }

    if (n != NULL)
        *n = module_count;
    return modules;
}

/* ── 布局串解析 / 编码 ──────────────────────────────────────────── */

static void
free_layout_item (gpointer data)    /* GDestroyNotify */
{
    g_free (((CalPopupLayoutItem *) data)->module_id);
    g_slice_free (CalPopupLayoutItem, data);
}

GPtrArray *
cal_popup_layout_parse (const gchar *encoded)
{
    GPtrArray *items = g_ptr_array_new_with_free_func (free_layout_item);
    gchar **tokens;
    gsize i;

    if (encoded == NULL || *encoded == '\0')
        return items;

    tokens = g_strsplit (encoded, ",", -1);
    for (i = 0; tokens[i] != NULL; i++)
    {
        gchar **parts = g_strsplit (tokens[i], ":", 3);
        CalPopupLayoutItem *item;
        gint order;
        gchar *end = NULL;

        if (g_strv_length (parts) != 3
            || parts[0][0] == '\0' || parts[0][1] != '\0'
            || (parts[0][0] != 'L' && parts[0][0] != 'R')
            || parts[2][0] == '\0'
            || strchr (parts[2], ':') != NULL)
        {
            g_warning ("popup-layout 片段非法，已忽略: \"%s\"", tokens[i]);
            g_strfreev (parts);
            continue;
        }
        order = (gint) g_ascii_strtoll (parts[1], &end, 10);
        if (end == parts[1] || *end != '\0' || order < 0 || order > 999)
        {
            g_warning ("popup-layout order 非法，已忽略: \"%s\"", tokens[i]);
            g_strfreev (parts);
            continue;
        }

        item = g_slice_new0 (CalPopupLayoutItem);
        item->module_id = g_strdup (parts[2]);
        item->column = parts[0][0];
        item->order = order;
        g_ptr_array_add (items, item);
        g_strfreev (parts);
    }
    g_strfreev (tokens);
    return items;
}

gchar *
cal_popup_layout_encode (GPtrArray *items)
{
    GString *out = g_string_new (NULL);
    guint i;

    g_return_val_if_fail (items != NULL, NULL);

    for (i = 0; i < items->len; i++)
    {
        CalPopupLayoutItem *item = g_ptr_array_index (items, i);

        if (i > 0)
            g_string_append_c (out, ',');
        g_string_append_printf (out, "%c:%d:%s",
                                item->column, item->order, item->module_id);
    }
    return g_string_free (out, FALSE);
}

/* ── 面板构建与更新广播 ─────────────────────────────────────────── */

/* 布局放置结果 */
typedef struct
{
    const CalPopupModule *module;
    gchar   column;
    gint    order;
    gint    registry_index;     /* 稳定排序的次级键 */
} Placement;

static gint
placement_compare (gconstpointer a, gconstpointer b)
{
    /* g_ptr_array_sort 的实参是"元素指针"的指针（数组存的是 Placement*） */
    const Placement *pa = *(Placement * const *) a;
    const Placement *pb = *(Placement * const *) b;

    if (pa->order != pb->order)
        return pa->order - pb->order;
    return pa->registry_index - pb->registry_index;
}

static void
free_placement (gpointer data, gpointer user_data)
{
    (void) user_data;
    g_slice_free (Placement, data);
}

/* ── 分隔条位置（等分 / 持久化恢复） ────────────────────────────── */

/* 框架内部设置位置（恢复持久值）经此打标，弹窗侧持久化处理器
 * 看到 "cal-internal-position" 即跳过落盘 */
static void
paned_set_position_internal (GtkPaned *paned, gint position)
{
    g_object_set_data (G_OBJECT (paned), "cal-internal-position",
                       GINT_TO_POINTER (TRUE));
    gtk_paned_set_position (paned, position);
    g_object_set_data (G_OBJECT (paned), "cal-internal-position",
                       GINT_TO_POINTER (FALSE));
}

/* 两栏等宽：GtkPaned 未设置位置时按两栏 natural 宽"比例"分配
 * （gtk_paned_compute_position 未设置分支）。set_size_request 的下限
 * 在 GtkPaned 的 for-height 查询路径不生效，故用内容级垫片——两栏各
 * 放一个 1px 高、宽 = max(两栏 natural) 的透明 pixbuf GtkImage，使两栏
 * natural 恒相等、比例恰为 1:1，分隔条恒在正中且随窗口按比例缩放。
 * 用户拖动后 position 持久化，此后按用户位置比例缩放 */
static void
paned_equalize_natural (GtkWidget *lbox, GtkWidget *rbox)
{
    GdkPixbuf *pixbuf;
    gint nl = 0, nr = 0, w;

    gtk_widget_get_preferred_width (lbox, NULL, &nl);
    gtk_widget_get_preferred_width (rbox, NULL, &nr);
    w = MAX (nl, nr);
    if (w <= 0)
        return;

    pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, TRUE, 8, w, 1);
    if (pixbuf == NULL)
        return;
    /* 垫片须自行 show（面板整体 show_all 之后才挂进来） */
    {
        GtkWidget *img = gtk_image_new_from_pixbuf (pixbuf);

        gtk_box_pack_end (GTK_BOX (lbox), img, FALSE, FALSE, 0);
        gtk_widget_show (img);
        img = gtk_image_new_from_pixbuf (pixbuf);
        gtk_box_pack_end (GTK_BOX (rbox), img, FALSE, FALSE, 0);
        gtk_widget_show (img);
    }
    g_object_unref (pixbuf);
}

/* build 期子件尚未 show（GtkBox 尺寸只计可见子件，natural 全为 0），
 * 推迟到首次 map 后的 idle 里量宽补垫片（一次性） */
static gboolean
paned_equalize_on_idle (gpointer data)
{
    GtkWidget *paned = data;

    if (!g_object_get_data (G_OBJECT (paned), "cal-equalized"))
    {
        g_object_set_data (G_OBJECT (paned), "cal-equalized",
                           GINT_TO_POINTER (TRUE));
        paned_equalize_natural (g_object_get_data (G_OBJECT (paned),
                                                   "cal-left-box"),
                                g_object_get_data (G_OBJECT (paned),
                                                   "cal-right-box"));
    }
    return FALSE;
}

static void
paned_equalize_on_map (GtkWidget *paned, gpointer user_data)
{
    (void) user_data;
    g_idle_add (paned_equalize_on_idle, paned);
}

GtkWidget *
cal_popup_modules_build_panel (CalSettingsStore *store,
                               const gchar      *layout_encoded,
                               GtkWidget       **left_box,
                               GtkWidget       **right_box)
{
    const CalPopupModule * const *registered;
    gsize n_registered, i;
    GPtrArray *layout = cal_popup_layout_parse (layout_encoded);
    GPtrArray *placements = g_ptr_array_new ();
    GtkWidget *paned, *lbox, *rbox;
    guint j;

    registered = cal_popup_modules_get_registered (&n_registered);

    /* 解析布局：已知模块按布局放置；未出现的按默认位置追加（前向兼容） */
    for (i = 0; i < n_registered; i++)
    {
        const CalPopupModule *m = registered[i];
        Placement *p = g_slice_new0 (Placement);
        gboolean in_layout = FALSE;

        for (j = 0; j < layout->len; j++)
        {
            CalPopupLayoutItem *li = g_ptr_array_index (layout, j);

            if (g_strcmp0 (li->module_id, m->module_id) == 0)
            {
                p->column = li->column;
                p->order = li->order;
                in_layout = TRUE;
                break;
            }
        }
        if (!in_layout)
        {
            p->column = (g_strcmp0 (m->default_column, "right") == 0)
                ? 'R' : 'L';
            p->order = m->default_order;
        }
        p->module = m;
        p->registry_index = (gint) i;
        g_ptr_array_add (placements, p);
    }
    g_ptr_array_unref (layout);

    paned = gtk_paned_new (GTK_ORIENTATION_HORIZONTAL);   /* 左右两栏 */
    gtk_widget_set_vexpand (paned, TRUE);
    lbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    rbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    gtk_paned_pack1 (GTK_PANED (paned), lbox, TRUE, FALSE);
    gtk_paned_pack2 (GTK_PANED (paned), rbox, TRUE, FALSE);
    g_object_set_data (G_OBJECT (paned), "cal-left-box", lbox);
    g_object_set_data (G_OBJECT (paned), "cal-right-box", rbox);

    /* 内边距：内容区与窗口边框/中缝保持呼吸感（约一个全角字符宽；
     * 边缘 8px，中缝两侧各 8px 共 16px） */
    gtk_widget_set_margin_start (lbox, 8);
    gtk_widget_set_margin_end (lbox, 8);
    gtk_widget_set_margin_top (lbox, 8);
    gtk_widget_set_margin_bottom (lbox, 8);
    gtk_widget_set_margin_start (rbox, 8);
    gtk_widget_set_margin_end (rbox, 8);
    gtk_widget_set_margin_top (rbox, 8);
    gtk_widget_set_margin_bottom (rbox, 8);

    /* 分隔条位置：持久值优先（拖动过的用户位置）；否则两栏等宽 */
    {
        gint pos = (store != NULL)
            ? cal_settings_store_get_paned_position (store) : -1;

        if (pos >= 0)
            paned_set_position_internal (GTK_PANED (paned), pos);
    }

    /* 左右两栏分别按 (order, 注册序) 装箱 */
    for (j = 0; j < 2; j++)
    {
        gchar want = (j == 0) ? 'L' : 'R';
        GtkBox *target = (j == 0) ? GTK_BOX (lbox) : GTK_BOX (rbox);
        GPtrArray *column = g_ptr_array_new ();

        for (i = 0; i < placements->len; i++)
        {
            Placement *p = g_ptr_array_index (placements, i);

            if (p->column == want)
                g_ptr_array_add (column, p);
        }
        g_ptr_array_sort (column, placement_compare);

        for (i = 0; i < column->len; i++)
        {
            Placement *p = g_ptr_array_index (column, i);
            GtkWidget *content = p->module->create (store);
            GtkWidget *row = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);

            if (p->module->title != NULL)
            {
                GtkWidget *title = gtk_label_new (NULL);
                GtkStyleContext *ctx = gtk_widget_get_style_context (title);
                gchar *markup = g_markup_printf_escaped (
                    "<b>%s</b>", _ (p->module->title));

                gtk_style_context_add_class (ctx, "cal-module-title");
                gtk_label_set_markup (GTK_LABEL (title), markup);
                g_free (markup);
                gtk_widget_set_halign (title, GTK_ALIGN_START);
                gtk_box_pack_start (GTK_BOX (row), title, FALSE, FALSE, 0);
            }

            gtk_box_pack_start (GTK_BOX (row), content, TRUE, TRUE, 0);
            g_object_set_data (G_OBJECT (row), "cal-module",
                               (gpointer) p->module);
            g_object_set_data (G_OBJECT (row), "cal-module-content",
                               content);
            gtk_box_pack_start (target, row, TRUE, TRUE, 0);
        }
        g_ptr_array_unref (column);
    }
    g_ptr_array_foreach (placements, free_placement, NULL);
    g_ptr_array_unref (placements);

    /* 未持久化位置时两栏等宽：子件 show 后（首次 map）量宽补垫片 */
    {
        gint pos = (store != NULL)
            ? cal_settings_store_get_paned_position (store) : -1;

        if (pos < 0)
            g_signal_connect (paned, "map",
                              G_CALLBACK (paned_equalize_on_map), NULL);
    }

    if (left_box != NULL)
        *left_box = lbox;
    if (right_box != NULL)
        *right_box = rbox;
    return paned;
}

void
cal_popup_modules_update_all (GtkWidget        *panel,
                              CalSettingsStore *store,
                              GDateTime        *selected)
{
    const gchar *boxes[] = { "cal-left-box", "cal-right-box" };
    guint b;

    g_return_if_fail (panel != NULL);
    g_return_if_fail (selected != NULL);

    for (b = 0; b < G_N_ELEMENTS (boxes); b++)
    {
        GtkBox *box = GTK_BOX (g_object_get_data (G_OBJECT (panel), boxes[b]));
        GList *children, *iter;

        if (box == NULL)
            continue;
        children = gtk_container_get_children (GTK_CONTAINER (box));
        for (iter = children; iter != NULL; iter = iter->next)
        {
            GtkWidget *row = GTK_WIDGET (iter->data);
            const CalPopupModule *m = g_object_get_data (G_OBJECT (row),
                                                         "cal-module");
            GtkWidget *content = g_object_get_data (G_OBJECT (row),
                                                    "cal-module-content");

            if (m != NULL && content != NULL)
                m->update (store, content, selected);
        }
        g_list_free (children);
    }
}
