/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/clock.h - 时间源：定时 tick 并发出当前时间
 */

#ifndef __CAL_CLOCK_H__
#define __CAL_CLOCK_H__

#include <glib-object.h>

G_BEGIN_DECLS

#define CAL_TYPE_CLOCK (cal_clock_get_type ())
G_DECLARE_FINAL_TYPE (CalClock, cal_clock, CAL, CLOCK, GObject)

/* @interval_ms 刷新间隔毫秒；60000 时自动对齐到分钟边界 */
CalClock *
cal_clock_new (guint interval_ms);

void
cal_clock_set_interval (CalClock *clock,
                        guint interval_ms);

guint
cal_clock_get_interval (CalClock *clock);

/*
 * "tick" 信号：每次刷新发出，携带当前 GDateTime（信号期间有效，接收者如需持有须自引）。
 * void user_callback (CalClock *clock, GDateTime *now, gpointer user_data);
 */
#define CAL_CLOCK_SIGNAL_TICK "tick"

G_END_DECLS

#endif /* !__CAL_CLOCK_H__ */
