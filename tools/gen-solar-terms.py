# SPDX-License-Identifier: GPL-2.0-or-later
#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# 寿星节气内置编译表生成器（批次 F3，design.md §3.21）
#
# 数据源：tyme4py（6tail "Lunar 升级版"，寿星天文历法内核）——公历
# 763–2056 每年 24 节气（秒级）。2026-11-30 用户定夺：节气源改内置
# 编译表（conf 文件归零；HKO 源同期移除；中国节气由
# tools/check-lunar-table-cas.py --emit-terms-c 生成，同格式）。
#
# 每节气 1 个 guint32：bit 0-4 日（1-31）、bit 5-9 时（0-23）、
# bit 10-15 分（0-59）、bit 16-21 秒（0-59）；bit 22-31 保留。
# 每节气公历月恒定（小寒恒 1 月..冬至恒 12 月——全量数据验证），
# 月不入表，由运行时节气名表给出。表索引 = (年 − 763) × 24 + 节气序
# （节气序 = 小寒→冬至年内时间序，与运行时名表同序）。
#
# 用法（Python 依赖一律虚拟环境，禁止全局安装）：
#   uv venv /tmp/solar-venv
#   uv pip install --python /tmp/solar-venv/bin/python tyme4py
#   /tmp/solar-venv/bin/python tools/gen-solar-terms.py \
#     > features/traditional/solar-term-sx-table.h

import math
import sys

TERM_BASE_YEAR = 763
TERM_YEARS = 2056 - 763 + 1

# 节气序（年内时间序）：中文名 / slug / 英文名 / 固定公历月
TERMS = [
    ("小寒", "xiaohan", "Minor Cold", 1),
    ("大寒", "dahan", "Major Cold", 1),
    ("立春", "lichun", "Start of Spring", 2),
    ("雨水", "yushui", "Rain Water", 2),
    ("惊蛰", "jingzhe", "Awakening of Insects", 3),
    ("春分", "chunfen", "Spring Equinox", 3),
    ("清明", "qingming", "Clear and Bright", 4),
    ("谷雨", "guyu", "Grain Rain", 4),
    ("立夏", "lixia", "Start of Summer", 5),
    ("小满", "xiaoman", "Grain Buds", 5),
    ("芒种", "mangzhong", "Grain in Ear", 6),
    ("夏至", "xiazhi", "Summer Solstice", 6),
    ("小暑", "xiaoshu", "Minor Heat", 7),
    ("大暑", "dashu", "Major Heat", 7),
    ("立秋", "liqiu", "Start of Autumn", 8),
    ("处暑", "chushu", "End of Heat", 8),
    ("白露", "bailu", "White Dew", 9),
    ("秋分", "qiufen", "Autumn Equinox", 9),
    ("寒露", "hanlu", "Cold Dew", 10),
    ("霜降", "shuangjiang", "Frost's Descent", 10),
    ("立冬", "lidong", "Start of Winter", 11),
    ("小雪", "xiaoxue", "Minor Snow", 11),
    ("大雪", "daxue", "Major Snow", 12),
    ("冬至", "dongzhi", "Winter Solstice", 12),
]

# Tyme 节气序（SolarTerm.NAMES，冬至=0 冬至锚定项年）→ 中文名
TYME_NAMES = ["冬至", "小寒", "大寒", "立春", "雨水", "惊蛰", "春分",
              "清明", "谷雨", "立夏", "小满", "芒种", "夏至", "小暑",
              "大暑", "立秋", "处暑", "白露", "秋分", "寒露", "霜降",
              "立冬", "小雪", "大雪"]

NL = chr(10)



def gregorian_to_jdn(y, m, d):
    """proleptic Gregorian → JDN 整数（Fliegel–Van Flandern）。"""
    a = (14 - m) // 12
    yy = y + 4800 - a
    mm = m + 12 * a - 3
    return d + (153 * mm + 2) // 5 + 365 * yy + yy // 4 - yy // 100 \
        + yy // 400 - 32045


def jdn_to_gregorian(jdn):
    """JDN 整数 → proleptic Gregorian (y, m, d)（正演公式反演）。"""
    y = ((jdn - 2451545) * 400) // 146097 + 2026
    while gregorian_to_jdn(y, 1, 1) > jdn:
        y -= 1
    while gregorian_to_jdn(y + 1, 1, 1) <= jdn:
        y += 1
    doy = jdn - gregorian_to_jdn(y, 1, 1)
    leap = (y % 4 == 0 and y % 100 != 0) or y % 400 == 0
    for m, length in enumerate(
            (31, 29 if leap else 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31),
            start=1):
        if doy < length:
            return y, m, doy + 1
        doy -= length
    raise AssertionError("年内日序越界")


def collect_rows():
    """tyme4py → [(年, [(中文名, 月, 日, 时, 分, 秒) × 24])]。

    Tyme 索引 = 冬至锚定项年（from_index(Y, 0) = 冬至 Dec Y−1）：
    本年节气 = 小寒/大寒取 from_index(Y, 1/2)，立春..大雪取
    from_index(Y, 3..23)，冬至取 from_index(Y+1, 0)。"""
    from tyme4py.solar import SolarTerm
    rows = []
    for y in range(TERM_BASE_YEAR, TERM_BASE_YEAR + TERM_YEARS):
        got = {}
        for k in range(24):
            zh = TYME_NAMES[k]
            Y = y + 1 if k == 0 else y
            jd = SolarTerm.from_index(Y, k).get_julian_day().get_day()
            day = int(math.floor(jd + 0.5))
            gy, gm, gd = jdn_to_gregorian(day)
            st = SolarTerm.from_index(Y, k).get_julian_day().get_solar_time()
            got[zh] = (gm, gd, st.get_hour(), st.get_minute(),
                       st.get_second())
        out = []
        for zh, slug, en, std_month in TERMS:
            if zh not in got:
                sys.exit(f"{y} {zh} 算法表未覆盖")
            mo, d, h, mi, s = got[zh]
            if mo != std_month:
                sys.exit(f"{y} {zh} 月份异常：{mo}（固定月应 {std_month}）")
            out.append((zh, mo, d, h, mi, s))
        rows.append((y, out))
    return rows


def pack(d, h, mi, s):
    """日/时/分/秒 → guint32（bit 0-4 日、5-9 时、10-15 分、16-21 秒）。"""
    return (d & 0x1F) | ((h & 0x1F) << 5) | ((mi & 0x3F) << 10) | \
        ((s & 0x3F) << 16)


def main():
    rows = collect_rows()
    lines = []
    a = lines.append
    a("#ifndef __SOLAR_TERM_SX_TABLE_H__")
    a("#define __SOLAR_TERM_SX_TABLE_H__")
    a("/* 寿星节气内置编译表（公历 763–2056 完整覆盖，共 31056 条）——")
    a(" * 批次 F3（2026-11-30 用户定夺：节气源改内置编译表，conf 文件")
    a(" * 归零；HKO 源同期移除）。数据 = 寿星天文历法（tyme4py 内核）")
    a(" * 秒级节气时刻；生成 tools/gen-solar-terms.py。")
    a(" *")
    a(" * 每节气 1 个 guint32：bit 0-4 日、bit 5-9 时、bit 10-15 分、")
    a(" * bit 16-21 秒；月 = 各节气固定公历月（运行时名表给出）。")
    a(" * 节气序 = 小寒→冬至（年内时间序，与 festival-data.c 名表同序），")
    a(" * 表索引 = (公历年 − 763) × 24 + 节气序。本文件为生成产物，")
    a(" * 请勿手工修改。")
    a(" */")
    a("#define SX_TERM_BASE_YEAR 763")
    a(f"#define SX_TERM_YEARS {TERM_YEARS}")
    a("static const guint32 cal_solar_term_sx[SX_TERM_YEARS * 24] =")
    a("{")
    n = 0
    for y, terms in rows:
        a(f"    /* == {y} 年 == */")
        for zh, mo, d, h, mi, s in terms:
            v = pack(d, h, mi, s)
            a(f"    0x{v:08X}, /* {zh} {mo:02d}-{d:02d} "
              f"{h:02d}:{mi:02d}:{s:02d} */")
            n += 1
    a("};")
    a("#endif /* !__SOLAR_TERM_SX_TABLE_H__ */")
    sys.stdout.write(NL.join(lines) + NL)
    print(f"共 {n} 条（{TERM_BASE_YEAR}–{TERM_BASE_YEAR + TERM_YEARS - 1}"
          f" × 24，秒级）", file=sys.stderr)


if __name__ == "__main__":
    main()
