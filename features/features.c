/*
 * features/features.c - 功能 provider 注册表（design.md §3.6）
 *
 * 静态注册：新功能在 cal_features_get_all 内追加一行。数组 NULL 结尾，
 * 遍历者以 NULL 为界。惰性构建（首次调用时装配，主循环上下文）。
 */

#include "feature-provider.h"
#include "features/traditional/traditional.h"
#include "features/worldclock/worldclock-module.h"
#include "features/weather/weather-module.h"

const CalFeature * const *
cal_features_get_all (gsize *n)
{
    /* 阶段 3 批次 B 注册 traditional；阶段 4 批次 B 追加 worldclock；
     * 2026-12-22 追加 weather（弹窗天气模块）。数组 NULL 结尾 */
    static const CalFeature *features[] = { NULL, NULL, NULL };
    static gsize initialized = 0;

    if (g_once_init_enter (&initialized))
    {
        features[0] = cal_feature_traditional ();
        features[1] = cal_feature_worldclock ();
        features[2] = cal_feature_weather ();
        g_once_init_leave (&initialized, 1);
    }

    if (n != NULL)
        *n = 3;
    return features;
}
