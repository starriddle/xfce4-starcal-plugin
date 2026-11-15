/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/i18n.h - 展示语言应用（阶段 10）
 *
 * 语言选择语义（用户定夺）：
 * - 添加插件（新实例）：无 /language 键 = 默认（系统语言；不受支持时
 *   gettext 自动回退英文 msgid）；
 * - 用户在设置界面选择：写入 /language，xfconf 持久化；
 * - 插件重载（面板重启/重登录）：构造期读键应用，维持所选语言；
 * - 移除插件重加（出厂商路径）：配置子树清空，回到默认语言。
 *
 * 进程模型：desktop X-XFCE-Internal=false → 插件独占 wrapper 进程
 * （每实例一进程），本模块的 env/setlocale 改动不外溢面板与其他插件，
 * 多实例语言可各自独立。
 */

#ifndef __CAL_I18N_H__
#define __CAL_I18N_H__

#include <glib.h>

G_BEGIN_DECLS

/* 支持语言表项。code = gettext 语言码（与 po/LINGUAS 同步维护，新增
 * 语言 = po 加一行 + 此表加一表项）；native_name = 母语名（不翻译，
 * 任何界面语言下恒定显示）；locale_candidates = setlocale 候选列表
 * （NULL 结尾，以首个 setlocale(LC_ALL) 成功者为准；en 用 "C.UTF-8"
 * 兜底保证 setlocale 必成功，目录缺失时 msgid 即英文）。 */
typedef struct
{
    const gchar *code;
    const gchar *native_name;
    const gchar *const *locale_candidates;
} CalI18nLanguage;

/* 支持语言表（transfer none） */
const CalI18nLanguage *
cal_i18n_languages (gsize *length);

/* 默认态实际生效语言：按构造期系统语言链（快照）匹配支持表，
 * 首个命中者为准；无命中返回 NULL（调用方按英文显示） */
const CalI18nLanguage *
cal_i18n_effective_default (void);

/* 构造期一次性调用：保存系统 LANG/LANGUAGE env 与语言链快照
 * （默认态恢复与默认态标签计算都用快照，不受运行期覆盖影响） */
void
cal_i18n_init (void);

/* 应用语言：lang = NULL/空串 = 默认（恢复系统 env 快照 + setlocale）；
 * 否则须为语言表内 code（不识别的 code 警告后按默认处理）。
 * 只改 env 与 locale；textdomain 绑定由插件侧负责（幂等）。 */
void
cal_i18n_apply_language (const gchar *lang);

G_END_DECLS

#endif /* !__CAL_I18N_H__ */
