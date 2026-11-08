/*
 * features/traditional/icu-backend.h - ICU 运行时可选后端（design.md §3.10）
 *
 * 编译期仅依赖 ICU 头文件（meson partial_dependency，不链接）；运行期
 * g_module 动态加载 libicui18n（候选 soname 逐一探测），g_module_symbol
 * 解析所需函数（ucal_* / udat_* 共 9 个）。探测一次并缓存。
 *
 * 不可用降级：cal_trad_icu_available() 返回 FALSE——设置下拉不显示 ICU 项、
 * 已存 ICU 选择回写 none（批次 E 接 store）；icu:* 节日条目静默不匹配；
 * 内置农历不受影响。
 */

#ifndef __CAL_ICU_BACKEND_H__
#define __CAL_ICU_BACKEND_H__

#include "trad-backend.h"

G_BEGIN_DECLS

/* 幂等探测 + 注册可用历法（icu:chinese / icu:buddhist）到 festival-data
 * 默认单例；不可用时注册跳过。插件启动后任意时机首次调用即可。 */
void
cal_trad_icu_init (void);

/* 强制重探（阶段 6 U-1：探测点 = 启动/每次设置界面打开/启动后首次打开
 * 弹窗——感知运行中途的 ICU 包安装/卸载）；重探后同步 festival-data
 * 默认单例的注册状态。 */
void
cal_trad_icu_refresh (void);

/* 探测结果（init 后有效） */
gboolean
cal_trad_icu_available (void);

/* 测试钩子：以指定候选 soname 列表探测（NULL 结尾），覆盖可用/降级两路。
 * 成功后同时刷新 festival-data 默认单例的注册状态。 */
gboolean
cal_trad_icu_probe (const gchar *const *candidate_sonames);

/* 测试钩子（阶段 6 U-1）：覆盖 init/refresh 所用候选列表（NULL = 恢复
 * 内置默认）——模拟运行中途 ICU 缺失/恢复的重探路径 */
void
cal_trad_icu_set_candidates (const gchar *const *candidates);

/* 默认候选 soname 列表（NULL 结尾；测试恢复用） */
const gchar *const *
cal_trad_icu_default_candidates (void);

/* 首批 ICU 历法（用户确认缩减：chinese + buddhist） */
const CalTradBackend *
cal_trad_backend_icu_chinese (void);

const CalTradBackend *
cal_trad_backend_icu_buddhist (void);

/* festival-data 可换算历法注册用的转换胶水（CalFestivalCalConvert 签名） */
gboolean
cal_trad_icu_convert_chinese (GDateTime *day, CalTradDate *out);

gboolean
cal_trad_icu_convert_buddhist (GDateTime *day, CalTradDate *out);

G_END_DECLS

#endif /* !__CAL_ICU_BACKEND_H__ */
