/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * features/weather/weather-module.{h,c} - 天气弹窗模块与功能 provider
 */

#ifndef __CAL_WEATHER_MODULE_H__
#define __CAL_WEATHER_MODULE_H__

#include "../feature-provider.h"

G_BEGIN_DECLS

const CalFeature *
cal_feature_weather (void);

G_END_DECLS

#endif /* !__CAL_WEATHER_MODULE_H__ */
