/*
 * features/features.c - 功能 provider 注册表（design.md §3.6）
 *
 * 静态注册：新功能在此追加一行。数组 NULL 结尾，遍历者以 NULL 为界。
 */

#include "feature-provider.h"

/* 阶段 3 批次 B 注册 traditional；阶段 4 追加 worldclock */
static const CalFeature *registered_features[] =
{
    NULL,
};

const CalFeature * const *
cal_features_get_all (gsize *n)
{
    gsize count = 0;

    while (registered_features[count] != NULL)
        count++;

    if (n != NULL)
        *n = count;
    return registered_features;
}
