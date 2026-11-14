/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/clock.c - 时间源实现（GObject + 超时源）
 */

#include "core/clock.h"

/* 类结构体已由头文件 G_DECLARE_FINAL_TYPE 定义 */

struct _CalClock
{
    GObject __parent__;

    guint source_id;
    guint interval_ms;
};

enum
{
    SIGNAL_TICK,
    N_SIGNALS
};

static guint cal_clock_signals[N_SIGNALS] = { 0, };

G_DEFINE_TYPE (CalClock, cal_clock, G_TYPE_OBJECT)

static void
cal_clock_finalize (GObject *object)
{
    CalClock *clock = CAL_CLOCK (object);

    if (clock->source_id != 0)
    {
        g_source_remove (clock->source_id);
        clock->source_id = 0;
    }

    G_OBJECT_CLASS (cal_clock_parent_class)->finalize (object);
}

static void
cal_clock_class_init (CalClockClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->finalize = cal_clock_finalize;

    cal_clock_signals[SIGNAL_TICK] =
        g_signal_new (CAL_CLOCK_SIGNAL_TICK,
                      CAL_TYPE_CLOCK, G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, G_TYPE_DATE_TIME);
}

static void
cal_clock_init (CalClock *clock)
{
    clock->source_id = 0;
    clock->interval_ms = 60000;
}

static gboolean cal_clock_fire (gpointer user_data);

/* 计算下一次触发延迟：分钟模式对齐到下一个分钟边界，避免整分漂移 */
static guint
cal_clock_next_delay_ms (const CalClock *clock)
{
    GDateTime *now;
    guint delay;

    switch (clock->interval_ms)
    {
        case 1000:
            /* 秒模式：对齐到下一整秒边界（不锁定启动相位） */
            now = g_date_time_new_now_local ();
            delay = 1000 - (guint) (g_date_time_get_microsecond (now) / 1000);
            g_date_time_unref (now);
            break;

        case 60000:
            /* 分模式：对齐到下一整分边界。分钟内已流逝的毫秒数 =
             * 整数秒 × 1000 + 微秒/1000。注意不能用 g_date_time_get_seconds
             * （含小数秒），再叠加 get_microsecond 会重复计数并下溢 guint。
             */
            now = g_date_time_new_now_local ();
            delay = 60000 - (guint) (g_date_time_get_second (now) * 1000
                                     + g_date_time_get_microsecond (now) / 1000);
            g_date_time_unref (now);
            break;

        default:
            delay = clock->interval_ms;
            break;
    }

    if (delay == 0)
        delay = clock->interval_ms;

    return delay;
}

static void
cal_clock_reschedule (CalClock *clock)
{
    if (clock->source_id != 0)
    {
        g_source_remove (clock->source_id);
        clock->source_id = 0;
    }

    clock->source_id = g_timeout_add (cal_clock_next_delay_ms (clock),
                                      cal_clock_fire, clock);
}

static gboolean
cal_clock_fire (gpointer user_data)
{
    CalClock *clock = CAL_CLOCK (user_data);
    GDateTime *now;

    /* 触发前先清 id：信号处理中可能改 interval 触发重排 */
    clock->source_id = 0;

    now = g_date_time_new_now_local ();
    g_signal_emit (clock, cal_clock_signals[SIGNAL_TICK], 0, now);
    g_date_time_unref (now);

    cal_clock_reschedule (clock);
    return G_SOURCE_REMOVE;
}

CalClock *
cal_clock_new (guint interval_ms)
{
    CalClock *clock = g_object_new (CAL_TYPE_CLOCK, NULL);

    cal_clock_set_interval (clock, interval_ms);
    return clock;
}

void
cal_clock_set_interval (CalClock *clock,
                        guint interval_ms)
{
    g_return_if_fail (CAL_IS_CLOCK (clock));
    g_return_if_fail (interval_ms > 0);

    if (clock->interval_ms == interval_ms && clock->source_id != 0)
        return;

    clock->interval_ms = interval_ms;
    cal_clock_reschedule (clock);
}

guint
cal_clock_get_interval (CalClock *clock)
{
    g_return_val_if_fail (CAL_IS_CLOCK (clock), 0);
    return clock->interval_ms;
}
