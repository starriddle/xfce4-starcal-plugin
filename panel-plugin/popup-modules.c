/*
 * panel-plugin/popup-modules.c - 弹窗两栏模块框架实现（design.md §3.8/§3.19）
 */

#include "popup-modules.h"
#include "calendar-grid.h"
#include "features/traditional/traditional.h"
#include <glib/gi18n.h>

/* ── 核心模块：date-detail（右栏首块，2026-11-07 用户调整：
 *    公历详情与传统历法详情合并为"日期详情"，两行显示，无时间——
 *    时间显示归阶段 4 世界时钟模块） ──────────────────────────── */

typedef struct
{
    GtkWidget *gregorian;       /* 行 1：公历日期 + 星期 */
    GtkWidget *traditional;     /* 行 2：传统历法（无则隐藏整行） */
} DateDetailWidgets;

static void
date_detail_widgets_free (gpointer data)
{
    g_slice_free (DateDetailWidgets, data);
}

static GtkWidget *
date_detail_create (CalSettingsStore *store)
{
    DateDetailWidgets *w = g_slice_new0 (DateDetailWidgets);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);

    (void) store;
    w->gregorian = gtk_label_new (NULL);
    gtk_widget_set_halign (w->gregorian, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (w->gregorian), 0.0);
    w->traditional = gtk_label_new (NULL);
    gtk_widget_set_halign (w->traditional, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (w->traditional), 0.0);
    gtk_label_set_line_wrap (GTK_LABEL (w->traditional), TRUE);
    gtk_box_pack_start (GTK_BOX (box), w->gregorian, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (box), w->traditional, FALSE, FALSE, 0);
    g_object_set_data_full (G_OBJECT (box), "cal-date-detail", w,
                            date_detail_widgets_free);
    return box;
}

static void
date_detail_update (CalSettingsStore *store, GtkWidget *widget,
                    GDateTime *selected)
{
    DateDetailWidgets *w = g_object_get_data (G_OBJECT (widget),
                                              "cal-date-detail");
    gchar *date_line = g_date_time_format (selected, "%Y-%m-%d %A");
    gchar *trad_line = cal_traditional_build_detail_text (store, selected);

    gtk_label_set_text (GTK_LABEL (w->gregorian), date_line);
    /* 传统历法行：仅在选择了历法且日期有效时显示（"—" = 未启用历法，
     * 按用户要求留空不显示）；无内容保持空，两行布局高度稳定 */
    if (trad_line == NULL || *trad_line == '\0' ||
        g_strcmp0 (trad_line, "—") == 0)
        gtk_label_set_text (GTK_LABEL (w->traditional), "");
    else
        gtk_label_set_text (GTK_LABEL (w->traditional), trad_line);
    g_free (date_line);
    g_free (trad_line);
}

static const CalPopupModule date_detail_module =
{
    "date-detail",
    N_ ("Date details"),
    "right", 1,             /* 默认布局 R:1（R:0 = world-clock，2026-11-08 用户定稿） */
    date_detail_create,
    date_detail_update,
};

/* ── 注册表 ─────────────────────────────────────────────────────── */

const CalPopupModule * const *
cal_popup_modules_get_registered (gsize *n)
{
    /* 核心 2 个 + 各 feature 贡献（traditional 1 个 = festival-info；
     * 阶段 4 worldclock 在此追加其贡献的模块集）。NULL 结尾 */
    static const CalPopupModule *modules[8];
    static gsize module_count = 0;
    static gsize initialized = 0;

    if (g_once_init_enter (&initialized))
    {
        gsize count = 0;
        const CalFeature * const *features;
        gsize n_features, i;

        modules[count++] = cal_month_grid_module ();          /* 左 0 */
        modules[count++] = &date_detail_module;               /* 右 1 */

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

/* ── 布局串解析 / 编码（阶段 4 v2：C:<order>:<module_id>:<0|1>）──── */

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
        /* 最多 4 段：旧三段式（无开关位）与新四段式并存解析 */
        gchar **parts = g_strsplit (tokens[i], ":", 4);
        gsize n_parts = g_strv_length (parts);
        CalPopupLayoutItem *item;
        gint order;
        gchar *end = NULL;
        gboolean enabled = TRUE;

        if (n_parts < 3
            || parts[0][0] == '\0' || parts[0][1] != '\0'
            || (parts[0][0] != 'L' && parts[0][0] != 'R')
            || parts[2][0] == '\0'
            || strchr (parts[2], ':') != NULL)
        {
            g_warning ("popup-layout 片段非法，已忽略: \"%s\"", tokens[i]);
            g_strfreev (parts);
            continue;
        }
        if (n_parts == 4)
        {
            /* 开关位：仅 "0"/"1"（含旧 id 带冒号等退化情形在此被拒） */
            if ((parts[3][0] != '0' && parts[3][0] != '1')
                || parts[3][1] != '\0')
            {
                g_warning ("popup-layout 片段非法，已忽略: \"%s\"", tokens[i]);
                g_strfreev (parts);
                continue;
            }
            enabled = parts[3][0] == '1';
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
        item->enabled = enabled;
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
        g_string_append_printf (out, "%c:%d:%s:%d",
                                item->column, item->order, item->module_id,
                                item->enabled ? 1 : 0);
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

/* 两栏等宽（唯一布局语义，2026-11-07 起分隔条禁拖、不再恢复持久位置）：
 * GtkPaned 未设置位置时按两栏 natural 宽"比例"分配
 * （gtk_paned_compute_position 未设置分支）。set_size_request 的下限
 * 在 GtkPaned 的 for-height 查询路径不生效，故用内容级垫片——两栏各
 * 放一个 1px 高、宽 = max(两栏 natural) 的透明 pixbuf GtkImage，使两栏
 * natural 恒相等、比例恰为 1:1，分隔条恒在正中且随窗口按比例缩放 */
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

/* 分隔条禁拖（2026-11-07 用户决定：弹窗尺寸布局由设计固定，等分即最终
 * 布局；paned-position 持久化随之移除）。拦截手柄上的按键即阻断拖拽，
 * 子件交互不受影响 */
static gboolean
paned_block_handle_press (GtkWidget *widget, GdkEventButton *event,
                          gpointer user_data)
{
    GtkPaned *paned = GTK_PANED (widget);

    (void) user_data;
    return event->window == gtk_paned_get_handle_window (paned);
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

    /* 解析布局：已知模块按布局放置；未出现的按默认位置追加（前向兼容）；
     * 布局中 enabled=FALSE 的模块不构建（§3.19 v2 复选框语义） */
    for (i = 0; i < n_registered; i++)
    {
        const CalPopupModule *m = registered[i];
        Placement *p;
        gboolean in_layout = FALSE;
        gboolean enabled = TRUE;

        for (j = 0; j < layout->len; j++)
        {
            CalPopupLayoutItem *li = g_ptr_array_index (layout, j);

            if (g_strcmp0 (li->module_id, m->module_id) == 0)
            {
                in_layout = TRUE;
                enabled = li->enabled;
                break;
            }
        }
        if (in_layout && !enabled)
            continue;               /* 未勾选：本弹窗不构建、不刷新 */

        p = g_slice_new0 (Placement);
        if (in_layout)
        {
            CalPopupLayoutItem *li = g_ptr_array_index (layout, j);

            p->column = li->column;
            p->order = li->order;
        }
        else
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

    /* 分隔条禁拖 + 两栏恒等分（存量 paned-position 值不再恢复，
     * 2026-11-07 用户决定） */
    g_signal_connect (paned, "button-press-event",
                      G_CALLBACK (paned_block_handle_press), NULL);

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

            /* 同侧模块间分割线（首个模块不加；与内容保持 8px 距离，
             * 2026-11-07 用户要求） */
            if (i > 0)
            {
                GtkWidget *sep = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);

                gtk_widget_set_margin_top (sep, 8);
                gtk_widget_set_margin_bottom (sep, 8);
                gtk_box_pack_start (target, sep, FALSE, FALSE, 0);
            }

            /* 模块标题不在弹窗渲染（2026-11-07 用户要求）；title 仅作
             * 设置"日历布局"列表的显示名 */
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

    /* 两栏等宽：子件 show 后（首次 map）量宽补垫片 */
    g_signal_connect (paned, "map",
                      G_CALLBACK (paned_equalize_on_map), NULL);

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
