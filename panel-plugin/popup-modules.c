/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * panel-plugin/popup-modules.c - 弹窗两栏模块框架实现（design.md §3.8/§3.19）
 */

#include "popup-modules.h"
#include "calendar-grid.h"
#include "features/traditional/traditional.h"
#include "features/traditional/festival-data.h"
#include <glib/gi18n.h>

/* ── 节日命中行（批次 E 自 traditional.c fill_special_days 迁移） ──
 * 类别标注 + 带时刻格式，无命中留白（U-3）；节日选择列表
 * （festival-categories）同样生效 */

/* 启用顺序解析（阶段 9 批次 C 语义升级）：store 为 NULL = 离屏测试/
 * 无过滤路径，返回 NULL（get_hits 视为全部放行）；真实 store **永不**
 * 返回 NULL——空串 = 显式空启用集（全部停用，禁用全选语义保留），
 * 未列出的类别 = 停用（新发现的用户目录来源类别默认停用即由此表达） */
static gchar **
enabled_order_from_store (CalSettingsStore *store)
{
    if (store == NULL)
        return NULL;
    /* 统一编码解析（标志==1 行过滤）由 store 提供；语义不变：真实
     * store 永不返回 NULL——空串 = 显式空启用集（全部停用，禁用全选
     * 语义保留），未列出的类别 = 停用 */
    return cal_settings_store_get_festival_enabled_order (store);
}

static GtkWidget *
festival_line_new (const gchar *text)
{
    GtkWidget *label = gtk_label_new (text);

    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (label), 0.0);
    gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
    return label;
}

static void
fill_festival_lines (CalSettingsStore *store, GtkWidget *lines,
                     GDateTime *selected)
{
    CalFestivalData *data = cal_festival_data_get_default ();
    gchar **enabled_order = enabled_order_from_store (store);
    GPtrArray *hits;
    GPtrArray *cats;
    GList *children, *iter;
    guint i;

    /* 清空旧行 */
    children = gtk_container_get_children (GTK_CONTAINER (lines));
    for (iter = children; iter != NULL; iter = iter->next)
        gtk_container_remove (GTK_CONTAINER (lines), GTK_WIDGET (iter->data));
    g_list_free (children);

    hits = cal_festival_data_get_hits (data, selected,
                                       (const gchar * const *) enabled_order);
    /* 类别显示名一次性取回（深拷贝数组），在全部行拼完后再释放——
     * 之前在循环内 unref 后仍引用 display_name，构成 use-after-free */
    cats = hits->len > 0
        ? cal_festival_data_get_categories (data) : NULL;

    for (i = 0; i < hits->len; i++)
    {
        CalFestivalItem *item = g_ptr_array_index (hits, i);
        gchar *text;
        const gchar *category;
        guint j;

        if (item->is_custom)
        {
            category = _ ("Custom");
        }
        else
        {
            /* 类别标注：数据文件的类型显示名（locale 已解析） */
            category = item->type_id;
            for (j = 0; cats != NULL && j < cats->len; j++)
            {
                CalFestivalCategory *cat = g_ptr_array_index (cats, j);

                if (g_strcmp0 (cat->type_id, item->type_id) == 0)
                {
                    category = cat->display_name;
                    break;
                }
            }
        }

        /* 节日行 = 设置"节日格式"有效值（2026-11-21 实装，默认
         * "%F・%N%l [%l%T%r]%r%l（旧历书 %l%O%r）%r" = 原固定形态 +
         * 旧历书日期条件附注（标签 %F/%N/%S/%T/%O + %l/%r 条件组），
         * design.md §3.21） */
        text = cal_festival_data_format_line (
            category, item,
            cal_settings_store_get_effective_festival_format (store));
        gtk_box_pack_start (GTK_BOX (lines), festival_line_new (text),
                            FALSE, FALSE, 0);
        g_free (text);
    }
    if (cats != NULL)
        g_ptr_array_unref (cats);
    g_ptr_array_unref (hits);
    g_strfreev (enabled_order);

    gtk_widget_show_all (lines);
}

/* ── 核心模块：date-detail（右栏首块，2026-11-07 用户调整：
 *    公历详情与传统历法详情合并为"日期详情"；批次 E（2026-11-14）
 *    节日信息板块并入——公历一行、农历一行、当天节日各一行，
 *    festival-info 模块撤销；2026-12-21 用户调整：公历行、农历行、
 *    节日行相互之间不再空一行，直接相邻排列） ────────────────────── */

typedef struct
{
    GtkWidget *gregorian;       /* 行 1：公历 */
    GtkWidget *traditional;     /* 行 2：农历 */
    GtkWidget *festivals;       /* 行 3+：节日命中（GtkBox，动态行） */
    GDateTime *selected;        /* 最近渲染的选中日（日期格式变更即时重渲） */
} DateDetailWidgets;

static void
date_detail_widgets_free (gpointer data)
{
    DateDetailWidgets *w = data;

    g_clear_pointer (&w->selected, g_date_time_unref);
    g_slice_free (DateDetailWidgets, w);
}

/* 公历行渲染：日期详情板块"日期格式"（2026-11-21，默认 = 批次 I 终稿
 * "%x %A"：区域日期 + 星期、无前缀——纯公历信息全语言相关。zh：
 * 2026年11月14日 星期六；en：11/14/2026 Saturday。时间类标签不适用：
 * 生效格式含时间类标签时 store getter 已回退默认）。历法/节日格式键
 * 为占位（格式标签待设计，渲染暂不消费） */
static void
date_detail_render_date_line (DateDetailWidgets *w, CalSettingsStore *store)
{
    gchar *date_line;

    if (w->selected == NULL)
        return;
    date_line = g_date_time_format (
        w->selected, cal_settings_store_get_effective_date_format (store));
    gtk_label_set_text (GTK_LABEL (w->gregorian), date_line);
    g_free (date_line);
}

/* 日期格式变更（设置界面逐键）→ 公历行即时重渲（弹窗开着立即可见；
 * 弹窗关闭时部件仍存活，重开即新格式） */
static void
date_detail_on_format_changed (GObject *store, GParamSpec *pspec,
                               gpointer user_data)
{
    DateDetailWidgets *w = g_object_get_data (G_OBJECT (user_data),
                                              "cal-date-detail");

    (void) pspec;
    date_detail_render_date_line (w, CAL_SETTINGS_STORE (store));
}

/* 节日格式变更（设置界面逐键）→ 节日行重渲（fill_festival_lines 复用
 * 缓存选中日；弹窗开着逐键可见，关闭时部件存活重开即新格式） */
static void
date_detail_on_festival_format_changed (GObject *store, GParamSpec *pspec,
                                        gpointer user_data)
{
    DateDetailWidgets *w = g_object_get_data (G_OBJECT (user_data),
                                              "cal-date-detail");

    (void) pspec;
    if (w->selected != NULL)
        fill_festival_lines (CAL_SETTINGS_STORE (store), w->festivals,
                             w->selected);
}

/* 历法格式变更（2026-12-21 用户需求）：农历行即时重渲（弹窗开着逐键
 * 可见；关闭时部件存活重开即新格式），仅农历类历法消费该格式 */
static void
date_detail_on_calendar_format_changed (GObject *store, GParamSpec *pspec,
                                        gpointer user_data)
{
    DateDetailWidgets *w = g_object_get_data (G_OBJECT (user_data),
                                              "cal-date-detail");
    gchar *trad_line;

    (void) pspec;
    if (w->selected == NULL)
        return;
    trad_line = cal_traditional_build_detail_text (CAL_SETTINGS_STORE (store),
                                                   w->selected);
    if (trad_line != NULL && *trad_line != '\0')
    {
        gtk_label_set_text (GTK_LABEL (w->traditional), trad_line);
        gtk_widget_show (w->traditional);
    }
    else
        gtk_widget_hide (w->traditional);
    g_free (trad_line);
}

static GtkWidget *
date_detail_create (CalSettingsStore *store)
{
    DateDetailWidgets *w = g_slice_new0 (DateDetailWidgets);
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);

    w->gregorian = gtk_label_new (NULL);
    gtk_widget_set_halign (w->gregorian, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (w->gregorian), 0.0);
    w->traditional = gtk_label_new (NULL);
    gtk_widget_set_halign (w->traditional, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (w->traditional), 0.0);
    gtk_label_set_line_wrap (GTK_LABEL (w->traditional), TRUE);
    w->festivals = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start (GTK_BOX (box), w->gregorian, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (box), w->traditional, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (box), w->festivals, FALSE, FALSE, 0);
    g_object_set_data_full (G_OBJECT (box), "cal-date-detail", w,
                            date_detail_widgets_free);
    if (store != NULL)
    {
        g_signal_connect_object (G_OBJECT (store), "notify::date-format",
                                 G_CALLBACK (date_detail_on_format_changed),
                                 box, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::date-format-mode",
                                 G_CALLBACK (date_detail_on_format_changed),
                                 box, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::festival-format",
                                 G_CALLBACK (date_detail_on_festival_format_changed),
                                 box, 0);
        g_signal_connect_object (G_OBJECT (store),
                                 "notify::festival-format-mode",
                                 G_CALLBACK (date_detail_on_festival_format_changed),
                                 box, 0);
        g_signal_connect_object (G_OBJECT (store), "notify::calendar-format",
                                 G_CALLBACK (date_detail_on_calendar_format_changed),
                                 box, 0);
        g_signal_connect_object (G_OBJECT (store),
                                 "notify::calendar-format-mode",
                                 G_CALLBACK (date_detail_on_calendar_format_changed),
                                 box, 0);
    }
    return box;
}

static void
date_detail_update (CalSettingsStore *store, GtkWidget *widget,
                    GDateTime *selected)
{
    DateDetailWidgets *w = g_object_get_data (G_OBJECT (widget),
                                              "cal-date-detail");
    gchar *trad_line = cal_traditional_build_detail_text (store, selected);

    /* 缓存选中日：日期格式设置变更的即时重渲依赖它（弹窗开着时逐键
     * 可见，关闭时部件存活重开即新格式） */
    g_clear_pointer (&w->selected, g_date_time_unref);
    w->selected = g_date_time_ref (selected);
    date_detail_render_date_line (w, store);
    /* 传统历法行（批次 I，2026-11-14 用户定稿）：仅在启用历法且当日
     * 在数据范围内时显示——未启用/超范围整行隐藏（build_detail_text
     * 返回 NULL），不显示"—"/"超出支持范围"/空行；2026-12-21 起公历行
     * 与农历行之间不空行、直接相邻 */
    if (trad_line != NULL && *trad_line != '\0')
    {
        gtk_label_set_text (GTK_LABEL (w->traditional), trad_line);
        gtk_widget_show (w->traditional);
    }
    else
    {
        gtk_widget_hide (w->traditional);
    }
    g_free (trad_line);

    /* 批次 E：节日命中行（festival-info 模块并入，逻辑自
     * traditional.c fill_special_days 迁移；无命中留白——U-3） */
    fill_festival_lines (store, w->festivals, selected);
}

static const CalPopupModule date_detail_module =
{
    "date-detail",
    N_ ("Date details"),
    "right", 1,             /* 默认布局 R:1（R:0 = world-clock，2026-11-08 用户定稿） */
    date_detail_create,
    date_detail_update,
    NULL,                   /* 无显隐联动需求（修复批次 W 起的可选钩子） */
    TRUE,                   /* 常规模块：默认布局出现 */
};

/* ── 天气模块（2026-11-21 实装：布局列表勾选后显示于弹窗）──────────
 *    内容暂为占位文本（实况拉取与渲染待天气功能实现）；weather-source/
 *    weather-city 设置已持久化待消费。默认不出现（default_enabled
 *    FALSE——内置默认布局不含天气，勾选后才构建） */

static GtkWidget *
weather_create (CalSettingsStore *store)
{
    GtkWidget *label = gtk_label_new (_ ("Weather"));

    (void) store;
    gtk_widget_set_halign (label, GTK_ALIGN_START);
    gtk_label_set_xalign (GTK_LABEL (label), 0.0);
    return label;
}

static void
weather_update (CalSettingsStore *store, GtkWidget *widget,
                GDateTime *selected)
{
    /* 占位：实况拉取与渲染待天气功能实现（store 中的天气源/城市设置
     * 届时在此消费） */
    (void) store;
    (void) widget;
    (void) selected;
}

static const CalPopupModule weather_module =
{
    "weather",
    N_ ("Weather"),             /* 与设置天气板块标题同串 */
    "right", 2,                 /* 默认布局 R:2（world-clock R:0、date-detail R:1 之后） */
    weather_create,
    weather_update,
    NULL,                       /* 无显隐联动需求（占位无周期刷新） */
    FALSE,                      /* 默认不出现：布局列表勾选后才显示 */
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
        modules[count++] = &weather_module;                   /* 右 2（默认不出现） */
        modules[count] = NULL;
        module_count = count;
        g_once_init_leave (&initialized, 1);
    }

    if (n != NULL)
        *n = module_count;
    return modules;
}

/* ── 布局串解析 / 编码（阶段 10 统一编码：栏别|模块id|标志）──────── */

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
    gchar **elems;
    gsize i;
    gint count[2] = { 0, 0 };   /* 栏内序：按 L/R 独立递增（元素位置即序，
                                 * 显式序号字段随统一编码撤销） */

    if (encoded == NULL || *encoded == '\0')
        return items;

    /* 严格三段式（阶段 10 用户定夺，旧 C:序:id:flag 逗号式不兼容）：
     * 元素 "栏别L/R|模块id|0/1"，\n 分隔；从右取标志段、模块段，剩余
     * 归栏别段；非法片段警告并忽略 */
    elems = g_strsplit (encoded, "\n", -1);
    for (i = 0; elems[i] != NULL; i++)
    {
        const gchar *elem = elems[i];
        const gchar *flag_sep, *id_sep;
        CalPopupLayoutItem *item;
        gchar *head, *column, *id;

        flag_sep = strrchr (elem, '|');
        if (flag_sep == NULL
            || (g_strcmp0 (flag_sep + 1, "0") != 0
                && g_strcmp0 (flag_sep + 1, "1") != 0))
        {
            g_warning ("popup-modules 片段缺标志段或标志非法，已忽略: \"%s\"",
                       elem);
            continue;
        }
        head = g_strndup (elem, flag_sep - elem);
        id_sep = strrchr (head, '|');
        if (id_sep == NULL)
        {
            g_warning ("popup-modules 片段缺栏别/模块段，已忽略: \"%s\"", elem);
            g_free (head);
            continue;
        }
        column = g_strndup (head, id_sep - head);
        id = g_strdup (id_sep + 1);
        g_free (head);
        if ((g_strcmp0 (column, "L") != 0 && g_strcmp0 (column, "R") != 0)
            || *id == '\0')
        {
            g_warning ("popup-modules 片段栏别非法或模块为空，已忽略: \"%s\"",
                       elem);
            g_free (column);
            g_free (id);
            continue;
        }

        item = g_slice_new0 (CalPopupLayoutItem);
        item->module_id = id;
        item->column = column[0];
        item->order = count[column[0] == 'L' ? 0 : 1]++;
        item->enabled = flag_sep[1] == '1';
        g_ptr_array_add (items, item);
        g_free (column);
    }
    g_strfreev (elems);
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
            g_string_append_c (out, '\n');
        g_string_append_printf (out, "%c|%s|%d",
                                item->column, item->module_id,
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

/* 两栏等宽（唯一布局语义，2026-11-07 起分隔条禁拖、不再恢复持久位置）。
 * 阶段 6 U-2 起弃用 GtkPaned（拖拽已禁、分割线风格与栏内不一致、
 * handle 呈现可移动箭头光标）——改 GtkBox(horizontal) + GtkSeparator：
 * 两栏 hexpand 均分 + 内容级垫片等化 natural（ GtkPaned 按比例分配
 * natural 的旧行为由垫片保留：两栏各放 1px 高、宽 = max(两栏 natural)
 * 的透明 pixbuf GtkImage，使 natural 恒相等 → 宽度恰等） */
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
    GtkWidget *box = data;

    if (!g_object_get_data (G_OBJECT (box), "cal-equalized"))
    {
        g_object_set_data (G_OBJECT (box), "cal-equalized",
                           GINT_TO_POINTER (TRUE));
        paned_equalize_natural (g_object_get_data (G_OBJECT (box),
                                                   "cal-left-box"),
                                g_object_get_data (G_OBJECT (box),
                                                   "cal-right-box"));
    }
    return FALSE;
}

static void
paned_equalize_on_map (GtkWidget *box, gpointer user_data)
{
    (void) user_data;
    g_idle_add (paned_equalize_on_idle, box);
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
    GtkWidget *hbox, *sep, *lbox, *rbox;
    guint j;

    registered = cal_popup_modules_get_registered (&n_registered);

    /* 解析布局：已知模块按布局放置；未出现的按模块初始启用态决定是否
     * 按默认位置追加（default_enabled TRUE = 常规模块前向兼容追加，
     * FALSE = 天气等按需勾选模块不出现）；启用态为 FALSE 的不构建
     * （§3.19 v2 复选框语义） */
    for (i = 0; i < n_registered; i++)
    {
        const CalPopupModule *m = registered[i];
        Placement *p;
        gboolean in_layout = FALSE;
        gboolean enabled = m->default_enabled;  /* 未列入布局串 = 模块初始
                                                 * 启用态（天气 FALSE 不出现） */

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
        if (!enabled)
            continue;               /* 未启用（布局未勾选，或未列入且初始
                                     * 态 FALSE）：本弹窗不构建、不刷新 */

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

    /* U-2：GtkBox + GtkSeparator（无 handle → 无拖拽光标；分割线风格
     * 与栏内一致） */
    hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
    lbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    rbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
    sep = gtk_separator_new (GTK_ORIENTATION_VERTICAL);
    gtk_box_pack_start (GTK_BOX (hbox), lbox, TRUE, TRUE, 0);
    gtk_box_pack_start (GTK_BOX (hbox), sep, FALSE, FALSE, 0);
    gtk_box_pack_start (GTK_BOX (hbox), rbox, TRUE, TRUE, 0);
    g_object_set_data (G_OBJECT (hbox), "cal-left-box", lbox);
    g_object_set_data (G_OBJECT (hbox), "cal-right-box", rbox);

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

    /* 左右两栏分别按 (order, 注册序) 装箱；U-3：模块行改自然高度
     * （pack FALSE——板块高度随内部信息量自适应） */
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
                GtkWidget *vsep = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);

                gtk_widget_set_margin_top (vsep, 8);
                gtk_widget_set_margin_bottom (vsep, 8);
                gtk_box_pack_start (target, vsep, FALSE, FALSE, 0);
            }

            /* 模块标题不在弹窗渲染（2026-11-07 用户要求）；title 仅作
             * 设置"窗口布局"列表的显示名 */
            gtk_box_pack_start (GTK_BOX (row), content, FALSE, FALSE, 0);
            g_object_set_data (G_OBJECT (row), "cal-module",
                               (gpointer) p->module);
            g_object_set_data (G_OBJECT (row), "cal-module-content",
                               content);
            gtk_box_pack_start (target, row, FALSE, FALSE, 0);
        }
        g_ptr_array_unref (column);
    }
    g_ptr_array_foreach (placements, free_placement, NULL);
    g_ptr_array_unref (placements);

    /* 两栏等宽：子件 show 后（首次 map）量宽补垫片 */
    g_signal_connect (hbox, "map",
                      G_CALLBACK (paned_equalize_on_map), NULL);

    if (left_box != NULL)
        *left_box = lbox;
    if (right_box != NULL)
        *right_box = rbox;
    return hbox;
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

/* 广播弹窗显隐（可选钩子；遍历与 update_all 同构）。修复批次 W：
 * 世界时钟秒级 tick 随弹窗可见性生灭（B-5"关闭即停"），不再常驻 */
void
cal_popup_modules_set_active_all (GtkWidget *panel, gboolean active)
{
    const gchar *boxes[] = { "cal-left-box", "cal-right-box" };
    guint b;

    g_return_if_fail (panel != NULL);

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

            if (m != NULL && m->set_active != NULL && content != NULL)
                m->set_active (content, active);
        }
        g_list_free (children);
    }
}
