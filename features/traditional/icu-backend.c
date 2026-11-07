/*
 * features/traditional/icu-backend.c - ICU 运行时可选后端实现（design.md §3.10）
 *
 * 运行时 g_module 动态加载 libicui18n：候选 soname 降序探测（.79/.78/…/
 * 无版本号），任一成功且全部符号解析成功即可用。函数指针与 UCalendar/
 * UDateFormat 句柄缓存；所有查询在 UTC 时区、当日正午毫秒上进行
 * （与生成器/一致性测试同一约定，避免任何时区边界影响）。
 *
 * - convert：EXTENDED_YEAR / MONTH / IS_LEAP / DAY_OF_MONTH
 *   （chinese 历语义与内置农历一致：EXTENDED_YEAR = 正月初一所在公历年，
 *   MONTH = 月号-1 且闰月与基础月共用号）；month_days 由相邻月初毫秒差算出。
 * - format_day：传统日号数字（design.md §3.16）。
 * - format_detail：ICU 本地化格式化（udat 按对应 calendar 输出完整日期，
 *   locale 取默认 + @calendar= 关键字；UTF-16 经 g_utf16_to_utf8 转出）。
 */

#include "icu-backend.h"
#include "features/traditional/chinese-lunar.h"
#include "festival-data.h"
#include <glib/gi18n.h>
#include <gmodule.h>
#include <unicode/ucal.h>
#include <unicode/udat.h>

typedef struct
{
    GModule *module;

    /* ucal：换算（与生成器同款字段语义） */
    UCalendar * (*ucal_open) (const UChar *zoneID, int32_t zoneIDLength,
                              const char *locale, UCalendarType type,
                              UErrorCode *status);
    void        (*ucal_close) (UCalendar *calendar);
    void        (*ucal_setMillis) (UCalendar *calendar, UDate millis,
                                   UErrorCode *status);
    void        (*ucal_set) (UCalendar *calendar, UCalendarDateFields field,
                             int32_t value);
    int32_t     (*ucal_get) (UCalendar *calendar,
                             UCalendarDateFields field, UErrorCode *status);
    void        (*ucal_add) (UCalendar *calendar, UCalendarDateFields field,
                             int32_t amount, UErrorCode *status);
    UDate       (*ucal_getMillis) (UCalendar *calendar, UErrorCode *status);

    /* udat：本地化详情格式化 */
    UDateFormat * (*udat_open) (UDateFormatStyle timeStyle,
                                UDateFormatStyle dateStyle,
                                const char *locale,
                                const UChar *tzID, int32_t tzIDLength,
                                const UChar *pattern, int32_t patternLength,
                                UErrorCode *status);
    int32_t       (*udat_format) (UDateFormat *format, UDate dateToFormat,
                                   UChar *result, int32_t resultLength,
                                   UFieldPosition *pos, UErrorCode *status);
    void          (*udat_close) (UDateFormat *format);
} IcuApi;

static IcuApi   api;
static gboolean probed = FALSE;
static gboolean available = FALSE;

static UCalendar   *cal_chinese = NULL;
static UCalendar   *cal_buddhist = NULL;
static UDateFormat *fmt_chinese = NULL;
static UDateFormat *fmt_buddhist = NULL;

/* 候选 soname：新版本在前，末位无版本号（随 -dev 包提供） */
static const gchar *default_candidates[] =
{
    "libicui18n.so.79", "libicui18n.so.78", "libicui18n.so.77",
    "libicui18n.so.76", "libicui18n.so.75", "libicui18n.so.74",
    "libicui18n.so.73", "libicui18n.so.72", "libicui18n.so.71",
    "libicui18n.so.70", "libicui18n.so.69", "libicui18n.so.68",
    "libicui18n.so.67", "libicui18n.so.66", "libicui18n.so.65",
    "libicui18n.so.64", "libicui18n.so.63",
    "libicui18n.so",
    NULL,
};

static const UChar utc_zone[] = { 'U', 'T', 'C', 0 };

/* ICU 头文件（urename.h）在编译期把 API 名重命名为 <name>_<版本>（如
 * ucal_open_78），多数发行版仅导出带版本符号。g_module_symbol 需要真实
 * 导出名：用宏字符串化取得"当前头文件版本"的名字，同时尝试无版本名以
 * 兼容导出原始符号的系统。 */
#define CAL_ICU_STR2(x) #x
#define CAL_ICU_STR(x)  CAL_ICU_STR2(x)

typedef struct
{
    const gchar *plain;      /* 无版本导出名 */
    const gchar *versioned;  /* 头文件版本导出名（编译期展开） */
} IcuSymbol;

static const IcuSymbol icu_symbols[] =
{
    { "ucal_open",      CAL_ICU_STR (ucal_open)      },
    { "ucal_close",     CAL_ICU_STR (ucal_close)     },
    { "ucal_setMillis", CAL_ICU_STR (ucal_setMillis) },
    { "ucal_set",       CAL_ICU_STR (ucal_set)       },
    { "ucal_get",       CAL_ICU_STR (ucal_get)       },
    { "ucal_add",       CAL_ICU_STR (ucal_add)       },
    { "ucal_getMillis", CAL_ICU_STR (ucal_getMillis) },
    { "udat_open",      CAL_ICU_STR (udat_open)      },
    { "udat_format",    CAL_ICU_STR (udat_format)    },
    { "udat_close",     CAL_ICU_STR (udat_close)     },
};

/* ── 探测与句柄管理 ───────────────────────────────────────────── */

static void
release_handles (void)
{
    if (api.module != NULL)
    {
        if (cal_chinese != NULL)
            api.ucal_close (cal_chinese);
        if (cal_buddhist != NULL)
            api.ucal_close (cal_buddhist);
        if (fmt_chinese != NULL)
            api.udat_close (fmt_chinese);
        if (fmt_buddhist != NULL)
            api.udat_close (fmt_buddhist);
        cal_chinese = cal_buddhist = NULL;
        fmt_chinese = fmt_buddhist = NULL;
        g_module_close (api.module);
        api.module = NULL;
    }
    available = FALSE;
}

gboolean
cal_trad_icu_probe (const gchar *const *candidate_sonames)
{
    guint i;

    release_handles ();
    probed = TRUE;

    for (i = 0; candidate_sonames[i] != NULL; i++)
    {
        GModule *module = g_module_open (candidate_sonames[i],
                                         G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL);
        gpointer *slots[G_N_ELEMENTS (icu_symbols)] = {
            (gpointer *) &api.ucal_open, (gpointer *) &api.ucal_close,
            (gpointer *) &api.ucal_setMillis, (gpointer *) &api.ucal_set,
            (gpointer *) &api.ucal_get, (gpointer *) &api.ucal_add,
            (gpointer *) &api.ucal_getMillis,
            (gpointer *) &api.udat_open, (gpointer *) &api.udat_format,
            (gpointer *) &api.udat_close,
        };
        gint set_idx, sym_idx;
        gboolean all_ok = FALSE;
        UErrorCode ec;

        if (module == NULL)
            continue;

        /* 两轮符号名尝试：带版本名 → 无版本名；全部解析成功方可继续 */
        for (set_idx = 0; set_idx < 2 && !all_ok; set_idx++)
        {
            all_ok = TRUE;
            for (sym_idx = 0; sym_idx < (gint) G_N_ELEMENTS (icu_symbols); sym_idx++)
            {
                const gchar *name = (set_idx == 0)
                    ? icu_symbols[sym_idx].versioned
                    : icu_symbols[sym_idx].plain;

                if (!g_module_symbol (module, name, slots[sym_idx]))
                {
                    all_ok = FALSE;
                    g_debug ("ICU %s 缺少符号 %s", candidate_sonames[i], name);
                    break;
                }
            }
        }
        if (!all_ok)
        {
            g_module_close (module);
            continue;
        }

        api.module = module;
        ec = U_ZERO_ERROR;
        cal_chinese = api.ucal_open (utc_zone, 3, "en_US@calendar=chinese",
                                     UCAL_TRADITIONAL, &ec);
        if (U_FAILURE (ec) || cal_chinese == NULL)
            continue;
        ec = U_ZERO_ERROR;
        cal_buddhist = api.ucal_open (utc_zone, 3, "en_US@calendar=buddhist",
                                      UCAL_TRADITIONAL, &ec);
        if (U_FAILURE (ec) || cal_buddhist == NULL)
            continue;
        ec = U_ZERO_ERROR;
        /* locale 仅带 @calendar 关键字 = 默认 locale + 指定历法 */
        fmt_chinese = api.udat_open (UDAT_NONE, UDAT_FULL,
                                     "@calendar=chinese", utc_zone, 3,
                                     NULL, 0, &ec);
        if (U_FAILURE (ec) || fmt_chinese == NULL)
            continue;
        ec = U_ZERO_ERROR;
        fmt_buddhist = api.udat_open (UDAT_NONE, UDAT_FULL,
                                      "@calendar=buddhist", utc_zone, 3,
                                      NULL, 0, &ec);
        if (U_FAILURE (ec) || fmt_buddhist == NULL)
            continue;

        available = TRUE;
        g_debug ("ICU 运行时后端就绪：%s", candidate_sonames[i]);
        return TRUE;
    }

    g_debug ("ICU 运行时后端不可用（无可用 libicui18n）");
    available = FALSE;
    return FALSE;
}

static void
register_calendars (void)
{
    CalFestivalData *data = cal_festival_data_get_default ();

    if (cal_trad_icu_available ())
    {
        cal_festival_data_add_calendar (data, "icu:chinese",
                                        cal_trad_icu_convert_chinese);
        cal_festival_data_add_calendar (data, "icu:buddhist",
                                        cal_trad_icu_convert_buddhist);
    }
    else
    {
        /* 降级：撤销注册（convert = NULL 不可达 → 条目静默跳过）。
         * 默认单例生命周期内 ICU 可用性不变（构造期探测一次），
         * 此处仅为测试钩子 probe() 注入失败路径后保持一致。 */
        cal_festival_data_add_calendar (data, "icu:chinese", NULL);
        cal_festival_data_add_calendar (data, "icu:buddhist", NULL);
    }
}

const gchar *const *
cal_trad_icu_default_candidates (void)
{
    return default_candidates;
}

void
cal_trad_icu_init (void)
{
    if (!probed)
        cal_trad_icu_probe (default_candidates);
    register_calendars ();
}

gboolean
cal_trad_icu_available (void)
{
    if (!probed)
        cal_trad_icu_probe (default_candidates);
    return available;
}

/* ── 换算与格式化 ─────────────────────────────────────────────── */

/* 被测日 → UTC 正午毫秒（与 convert/udat 共用同一基准） */
static UDate
day_to_utc_noon (GDateTime *day)
{
    GDateTime *utc;
    gint64 ms;

    utc = g_date_time_new_utc (g_date_time_get_year (day),
                               g_date_time_get_month (day),
                               g_date_time_get_day_of_month (day),
                               12, 0, 0);
    ms = g_date_time_to_unix (utc) * G_GINT64_CONSTANT (1000);
    g_date_time_unref (utc);
    return (UDate) ms;
}

/* 年号取法：chinese 历的 UCAL_YEAR 是甲子循环序号（不能用），
 * 正确年号 = EXTENDED_YEAR（正月初一所在公历年，与内置农历同约定）；
 * buddhist 历相反：UCAL_YEAR 即佛历年号（BE = 公历 + 543），
 * EXTENDED_YEAR 是公历基年。 */
typedef enum
{
    ICU_YEAR_FIELD_EXTENDED,
    ICU_YEAR_FIELD_YEAR
} IcuYearField;

static gboolean
icu_convert (UCalendar *cal, IcuYearField year_field,
             GDateTime *day, CalTradDate *out)
{
    UErrorCode ec = U_ZERO_ERROR;
    gint64 year, month_idx, is_leap, dom;
    UDate ms_start, ms_next;

    if (!cal_trad_icu_available () || cal == NULL)
        return FALSE;

    api.ucal_setMillis (cal, day_to_utc_noon (day), &ec);
    if (U_FAILURE (ec))
        return FALSE;

    year = api.ucal_get (cal, (year_field == ICU_YEAR_FIELD_EXTENDED)
                                    ? UCAL_EXTENDED_YEAR : UCAL_YEAR, &ec);
    month_idx = api.ucal_get (cal, UCAL_MONTH, &ec);
    is_leap = api.ucal_get (cal, UCAL_IS_LEAP_MONTH, &ec);
    dom = api.ucal_get (cal, UCAL_DAY_OF_MONTH, &ec);
    if (U_FAILURE (ec))
        return FALSE;

    /* 月长 = 本月初到下月初的毫秒差（从月初 1 日锚定 + MONTH 步进永不
     * 触发日期钳位；UTC 无 DST，差值为整天） */
    api.ucal_add (cal, UCAL_DAY_OF_MONTH, -((gint32) dom) + 1, &ec);
    if (U_FAILURE (ec))
        return FALSE;
    ms_start = api.ucal_getMillis (cal, &ec);
    api.ucal_add (cal, UCAL_MONTH, 1, &ec);
    if (U_FAILURE (ec))
        return FALSE;
    ms_next = api.ucal_getMillis (cal, &ec);
    if (U_FAILURE (ec))
        return FALSE;

    out->year = (gint) year;
    out->month = (gint) month_idx + 1;
    out->day = (gint) dom;
    out->leap_month = (is_leap != 0);
    out->month_days = (gint) ((ms_next - ms_start) / (24 * 3600 * G_GINT64_CONSTANT (1000)));
    return TRUE;
}

gboolean
cal_trad_icu_convert_chinese (GDateTime *day, CalTradDate *out)
{
    return icu_convert (cal_chinese, ICU_YEAR_FIELD_EXTENDED, day, out);
}

gboolean
cal_trad_icu_convert_buddhist (GDateTime *day, CalTradDate *out)
{
    return icu_convert (cal_buddhist, ICU_YEAR_FIELD_YEAR, day, out);
}

/* CalTradDate → 该历法日期字段 → 毫秒 → udat 本地化完整日期文本 */
static gchar *
icu_format_detail (UCalendar *cal, UDateFormat *fmt, const CalTradDate *date)
{
    UErrorCode ec = U_ZERO_ERROR;
    UDate ms;
    UChar buf[256];
    gint32 len;
    gunichar2 *utf16;
    glong items_read = 0, items_written = 0;
    gchar *utf8;

    if (!cal_trad_icu_available () || cal == NULL || fmt == NULL)
        return NULL;

    api.ucal_set (cal, UCAL_EXTENDED_YEAR, date->year);
    api.ucal_set (cal, UCAL_MONTH, date->month - 1);
    api.ucal_set (cal, UCAL_IS_LEAP_MONTH, date->leap_month ? 1 : 0);
    api.ucal_set (cal, UCAL_DAY_OF_MONTH, date->day);
    ms = api.ucal_getMillis (cal, &ec);
    if (U_FAILURE (ec))
        return NULL;

    len = api.udat_format (fmt, ms, buf, (int32_t) G_N_ELEMENTS (buf),
                           NULL, &ec);
    if (U_FAILURE (ec) || len <= 0)
        return NULL;

    /* udat_format 返回缓冲区字符数；UTF-16 → UTF-8 走 GLib */
    utf16 = g_new0 (gunichar2, len);
    memcpy (utf16, buf, len * sizeof (gunichar2));
    utf8 = g_utf16_to_utf8 (utf16, len, &items_read, &items_written, NULL);
    g_free (utf16);
    return utf8;
}

/* ── 后端单例 ─────────────────────────────────────────────────── */

static gboolean
backend_convert_chinese (const CalTradBackend *self,
                         GDateTime *day, CalTradDate *out)
{
    (void) self;
    return cal_trad_icu_convert_chinese (day, out);
}

static gboolean
backend_convert_buddhist (const CalTradBackend *self,
                          GDateTime *day, CalTradDate *out)
{
    (void) self;
    return cal_trad_icu_convert_buddhist (day, out);
}

static gchar *
backend_format_day_chinese (const CalTradBackend *self, const CalTradDate *date)
{
    g_return_val_if_fail (date != NULL, NULL);
    (void) self;
    /* 2026-11-07 副行定制（农历类）：初一 → 中文月名，其余 → 中文日名；
     * 与内置农历共用 chinese-lunar.c 的名称表 */
    return g_strdup (cal_lunar_sub_name (date->month, date->day,
                                         date->leap_month));
}

static gchar *
backend_format_day_buddhist (const CalTradBackend *self, const CalTradDate *date)
{
    g_return_val_if_fail (date != NULL, NULL);
    (void) self;

    /* 2026-11-07 佛历显示规则（用户定义）：佛历月/日与公历一致、仅年份
     * 体系不同（换年点非公历 12/31→1/1）。副行仅在换年前后 2 天
     * （12/31、1/1）显示对应年份以消歧，其余日期副行留空 */
    if ((date->month == 12 && date->day == 31) ||
        (date->month == 1 && date->day == 1))
        return g_strdup_printf ("佛历 %d", date->year);
    return NULL;
}

static gchar *
backend_format_detail_chinese (const CalTradBackend *self, const CalTradDate *date)
{
    (void) self;
    return icu_format_detail (cal_chinese, fmt_chinese, date);
}

static gchar *
backend_format_detail_buddhist (const CalTradBackend *self, const CalTradDate *date)
{
    (void) self;

    /* 2026-11-07 佛历显示规则（用户定义）：详情为固定格式
     * "佛历 XXXX年XX月XX日"（BE 年 = 公历年 + 543；月/日与公历一致） */
    if (date == NULL)
        return NULL;
    return g_strdup_printf ("佛历 %d年%02d月%02d日",
                            date->year, date->month, date->day);
}

static const CalTradBackend icu_chinese_backend =
{
    "icu:chinese",
    N_ ("Lunar (ICU)"),
    backend_convert_chinese,
    backend_format_day_chinese,
    backend_format_detail_chinese,
};

static const CalTradBackend icu_buddhist_backend =
{
    "icu:buddhist",
    N_ ("Buddhist (ICU)"),
    backend_convert_buddhist,
    backend_format_day_buddhist,
    backend_format_detail_buddhist,
};

const CalTradBackend *
cal_trad_backend_icu_chinese (void)
{
    return &icu_chinese_backend;
}

const CalTradBackend *
cal_trad_backend_icu_buddhist (void)
{
    return &icu_buddhist_backend;
}
