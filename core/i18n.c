/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * core/i18n.c - 展示语言应用实现（机制见 core/i18n.h）
 */

#include "i18n.h"

#include <locale.h>
#include <string.h>

/* 支持语言表（与 po/LINGUAS 同步维护；native_name 母语名不翻译） */
static const gchar *const LOCALE_ZH_CN[] = { "zh_CN.UTF-8", "zh_CN", NULL };
static const gchar *const LOCALE_EN[] = { "C.UTF-8", "C", NULL };

static const CalI18nLanguage cal_i18n_language_table[] =
{
    { "zh_CN", "简体中文", LOCALE_ZH_CN },
    { "en",    "English",  LOCALE_EN },
};

const CalI18nLanguage *
cal_i18n_languages (gsize *length)
{
    if (length != NULL)
        *length = G_N_ELEMENTS (cal_i18n_language_table);
    return cal_i18n_language_table;
}

/* ── 构造期快照 ──────────────────────────────────────────────────── */

static gchar **saved_language_names = NULL; /* 系统语言链（g_get_language_names 快照） */
static gchar *saved_lang = NULL;            /* 系统 LANG 原值（NULL = 未设置） */
static gchar *saved_language = NULL;        /* 系统 LANGUAGE 原值（NULL = 未设置） */

void
cal_i18n_init (void)
{
    const gchar *lang;
    const gchar *language;

    if (saved_language_names != NULL)
        return;                         /* 幂等（wrapper 进程内仅构造期一次） */

    /* gtk_init 已按系统 env 完成 setlocale：此刻语言链 = 系统语言。
     * 快照拷贝——此后运行期任何 env/setlocale 覆盖都不影响"默认态
     * 实际生效语言"的计算与默认态的恢复 */
    saved_language_names = g_strdupv ((gchar **) g_get_language_names ());
    lang = g_getenv ("LANG");
    language = g_getenv ("LANGUAGE");
    saved_lang = g_strdup (lang);
    saved_language = g_strdup (language);
}

/* 语言链条目与支持表 code 匹配：整码相等，或共前缀以下一段界
 * （"zh"↔"zh_CN"、"en_US"↔"en"）；"C"/"POSIX" 永不匹配 */
static gboolean
language_matches (const gchar *name, const gchar *code)
{
    gsize len;

    if (name == NULL || *name == '\0')
        return FALSE;
    if (g_strcmp0 (name, "C") == 0 || g_strcmp0 (name, "POSIX") == 0)
        return FALSE;
    if (g_strcmp0 (name, code) == 0)
        return TRUE;

    len = strlen (name);
    if (strncmp (code, name, len) == 0 && (code[len] == '_' || code[len] == '\0'))
        return TRUE;
    len = strlen (code);
    if (strncmp (name, code, len) == 0 && (name[len] == '_' || name[len] == '\0'))
        return TRUE;
    return FALSE;
}

const CalI18nLanguage *
cal_i18n_effective_default (void)
{
    gsize i;
    guint j;

    if (saved_language_names == NULL)
        return NULL;                    /* 未 init（不应发生）；按英文显示 */

    for (j = 0; saved_language_names[j] != NULL; j++)
    {
        for (i = 0; i < G_N_ELEMENTS (cal_i18n_language_table); i++)
        {
            if (language_matches (saved_language_names[j],
                                  cal_i18n_language_table[i].code))
                return &cal_i18n_language_table[i];
        }
    }
    return NULL;                        /* 系统语言不受支持 → 英文 */
}

/* ── 应用 ───────────────────────────────────────────────────────── */

/* locale 候选逐个尝试 setlocale(LC_ALL, ...)；成功返回所设名，全败 NULL */
static const gchar *
try_set_locale (const gchar *const *candidates)
{
    gsize i;

    for (i = 0; candidates[i] != NULL; i++)
    {
        if (setlocale (LC_ALL, candidates[i]) != NULL)
            return candidates[i];
    }
    return NULL;
}

void
cal_i18n_apply_language (const gchar *lang)
{
    const CalI18nLanguage *entry = NULL;
    gsize n, i;

    if (lang != NULL && *lang != '\0')
    {
        n = G_N_ELEMENTS (cal_i18n_language_table);
        for (i = 0; i < n; i++)
        {
            if (g_strcmp0 (cal_i18n_language_table[i].code, lang) == 0)
            {
                entry = &cal_i18n_language_table[i];
                break;
            }
        }
        if (entry == NULL)
        {
            g_warning ("不支持的语言 \"%s\"，按系统默认处理", lang);
            lang = NULL;
        }
    }

    if (lang == NULL || *lang == '\0')
    {
        /* 默认：恢复系统 env 快照 → setlocale(LC_ALL, "")。
         * 系统语言不受支持时 gettext 无目录可装，自动回退英文 msgid */
        if (saved_lang != NULL)
            g_setenv ("LANG", saved_lang, TRUE);
        else
            g_unsetenv ("LANG");
        if (saved_language != NULL)
            g_setenv ("LANGUAGE", saved_language, TRUE);
        else
            g_unsetenv ("LANGUAGE");
        setlocale (LC_ALL, "");
        return;
    }

    /* 显式语言：覆盖 env（glibc：LANGUAGE 在 LC_MESSAGES 非 C 时优先于
     * locale 决定目录），再直接 setlocale 到候选 locale（LC_TIME 等
     * 类目同步切换，%A 等随即按新语言输出）。C.UTF-8 兜底保证必成功 */
    g_setenv ("LANGUAGE", entry->code, TRUE);
    if (try_set_locale (entry->locale_candidates) == NULL)
        setlocale (LC_ALL, "");         /* 候选全败（理论不可达）：保持原 locale */
}
