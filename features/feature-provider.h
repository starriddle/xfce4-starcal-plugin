/*
 * features/feature-provider.h - 功能 provider 与弹窗模块统一接口（design.md §3.6）
 *
 * 核心只认本接口：弹窗两栏面板按布局把各模块 widget 装入左右两栏，
 * 网格选中日/翻月变化 → 依次调用各模块 update。新功能 = 新子目录实现
 * 接口（含模块表）+ 在 features/features.c 注册一行，不修改核心；
 * 未来天气/日程等即新 provider + 新 module_id。
 */

#ifndef __CAL_FEATURE_PROVIDER_H__
#define __CAL_FEATURE_PROVIDER_H__

#include <gtk/gtk.h>
#include "panel-plugin/settings-store.h"

G_BEGIN_DECLS

/*
 * 弹窗模块：provider（或核心）向两栏面板注册的可摆放单元。
 * - module_id 持久化于 xfconf popup-modules（如 "month-grid"），发布后不可改；
 * - title 为 msgid（N_ 标记），使用处经 _() 翻译，NULL = 无标题（如月历）；
 * - default_column/default_order：用户布局串未覆盖该模块时的默认摆放。
 */
typedef struct
{
    const gchar *module_id;       /* "month-grid" / "date-detail" / "festival-info"（原 special-days） / "world-clock" / ... */
    const gchar *title;           /* 模块标题（N_ 标记 msgid，NULL=无标题，如月历） */
    const gchar *default_column;  /* "left" / "right"：未出现在用户布局时的默认栏 */
    gint         default_order;   /* 同列默认顺序（未出现在用户布局时追加到同序模块之后） */
    GtkWidget *(*create) (CalSettingsStore *store);
    void       (*update) (CalSettingsStore *store, GtkWidget *widget, GDateTime *selected);
    /* 可选（NULL = 不参与）：弹窗显隐联动，widget 为 create 返回的内容件。
     * 修复批次 W：世界时钟秒级 tick 随弹窗可见性生灭（B-5"关闭即停"），
     * 由 cal_popup_modules_set_active_all 广播 */
    void       (*set_active) (GtkWidget *widget, gboolean active);
    /* 未列入布局串时的初始启用态（内置默认布局是否出现）。TRUE = 常规模块
     * （默认布局按默认栏别出现）；FALSE = 需在设置布局列表勾选后才显示
     * （2026-11-21 天气实装引入——天气按需勾选，不出现在内置默认布局） */
    gboolean    default_enabled;
} CalPopupModule;

/*
 * 功能 provider：一个可插拔功能（传统历法 / 世界时钟 / ...）。
 * display_name 为 msgid（N_ 标记），使用处经 _() 翻译；get_day_text 供
 * 网格每日格副行文本使用（返回值由调用方 g_free，未命中返回 NULL）。
 */
typedef struct _CalFeature CalFeature;
struct _CalFeature
{
    const gchar *id;              /* "traditional" / "worldclock" / ... */
    const gchar *display_name;    /* 本地化显示名（N_ 标记 msgid，设置区块标题） */
    const CalPopupModule *(*get_popup_modules) (gsize *n);        /* 该功能贡献的模块集 */
    gchar     *(*get_day_text)    (CalSettingsStore *store, GDateTime *day); /* 网格每日格副行文本 */
    GtkWidget *(*create_settings_block) (CalSettingsStore *store);   /* 设置对话框内容块 */
    void (*create_settings_row) (CalSettingsStore *store, GtkGrid *grid, gint row);
                                  /* 可选（阶段 6 U-1）："月历面板"统一网格
                                   * 内挂一行；NULL = 无。列语义（2026-11-21
                                   * 对齐改版，跨板块列宽只在单一 Grid 内
                                   * 生效）：col 0 = 勾选指示器、col 1 = 文案
                                   * （halign START）、col 2-3 = 控件 */
};

/*
 * 注册表（features/features.c）：阶段 3 注册 traditional，阶段 4 追加
 * worldclock。返回 NULL 结尾数组；n 可为 NULL。
 */
const CalFeature * const *
cal_features_get_all (gsize *n);

G_END_DECLS

#endif /* !__CAL_FEATURE_PROVIDER_H__ */
