/*
 * panel-plugin/calendar-grid.{c,h} - 自绘日历网格（design.md §3.7/§3.14，
 * 替换 GtkCalendar）
 *
 * 结构：顶部导航（‹ 年月 ›，年月可点击弹年月选择器）+ 星期表头 + 6×7 格
 * （每格两行：日号 + 副行文本）。邻月日期灰显补齐；今日/选中日高亮；
 * 周末红字（调休上班日周末不做红字）。滚轮上/下 = 上/下一月；单击格 =
 * 选中（邻月日选中后跳转该月）；每格 tooltip = 完整传统历法描述。
 *
 * 颜色模型（§3.14 预留）：每格先推导日期类别（普通/双休/法定休/调休班）
 * 再按类别→颜色映射渲染；v1 = 主题默认（周末红、调休周末不红），后期
 * 仅扩映射表零改渲染逻辑。
 */

#ifndef __CAL_CALENDAR_GRID_H__
#define __CAL_CALENDAR_GRID_H__

#include <gtk/gtk.h>
#include "panel-plugin/settings-store.h"
#include "features/feature-provider.h"

G_BEGIN_DECLS

#define CAL_TYPE_CALENDAR_GRID (cal_calendar_grid_get_type ())
G_DECLARE_FINAL_TYPE (CalCalendarGrid, cal_calendar_grid, CAL, CALENDAR_GRID, GtkBox)

GtkWidget *
cal_calendar_grid_new (CalSettingsStore *store);

/* 周起始（0=周日..6=周六，与 week-start 设置同刻度）；变更即时重建网格 */
void
cal_calendar_grid_set_week_start (CalCalendarGrid *grid, gint week_start);

/* 全量重绘（选中日不变，重取副行/类别等派生内容） */
void
cal_calendar_grid_refresh (CalCalendarGrid *grid);

/* 收起年月选择器（确定/取消/Esc 及弹窗隐藏前调用） */
void
cal_calendar_grid_close_picker (CalCalendarGrid *grid);

/* 年月选择器当前是否展开 */
gboolean
cal_calendar_grid_picker_visible (CalCalendarGrid *grid);

GDateTime *
cal_calendar_grid_get_selected (CalCalendarGrid *grid);

/* 选中日变更（框架广播与内部点击共用）；同日重复设置无动作 */
void
cal_calendar_grid_set_selected (CalCalendarGrid *grid, GDateTime *day);

/* 选中今天并回到今天所在月份 */
void
cal_calendar_grid_select_today (CalCalendarGrid *grid);

/* 翻月（±1，不改选中日）；年越界 1900–2100 时无动作 */
void
cal_calendar_grid_flip_month (CalCalendarGrid *grid, gint delta);

/* "day-selected" 信号（G_TYPE_DATE_TIME boxed 参数）：选中日变化 */
#define CAL_CALENDAR_GRID_SIGNAL_DAY_SELECTED "day-selected"

/* ── 纯函数（无 GTK 依赖，供无头单测） ──────────────────────────── */

/* 显示月首格前的占位天数（0..6）：周起始对齐偏移 */
gint
cal_calendar_grid_first_cell_offset (gint year, gint month, gint week_start);

/* 42 格布局中第 index 格（0..41）对应的日期（可能为邻月） */
void
cal_calendar_grid_cell_date (gint year, gint month, gint week_start,
                             gint index,
                             gint *out_year, gint *out_month, gint *out_day);

/* month-grid 弹窗模块（模块框架注册用，design.md §3.8） */
const CalPopupModule *
cal_month_grid_module (void);

G_END_DECLS

#endif /* !__CAL_CALENDAR_GRID_H__ */
