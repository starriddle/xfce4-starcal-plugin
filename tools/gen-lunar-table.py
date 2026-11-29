# SPDX-License-Identifier: GPL-2.0-or-later
#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# 内置农历锚点年表生成器（批次 F2 锚点表改版，design.md §3.18）
#
# 数据源：tyme4py（6tail "Lunar 升级版"，寿星天文历法内核）农历
# 763–2056 年结构（2026-11-30 用户定稿）。**范围按农历完整年计**
# （用户定夺：农历年不按公历截断）——覆盖 = 公历 763-01-23（春节 763，
# 即农历 763 正月初一）.. 2057-02-03（农历 2056 腊月末）；公历 763 年
# 1 月春节前的日子属农历 762，降级不显示。
#
# 范围依据（2026-11-30 三库仲裁）：lunar_python / tyme4py / sxtwl 三方
# 对全部 10000 年的农历结构做了全量对比，763–2056 连续 1294 个农历年
# 三方完全一致，分歧仅存于两端（古代闰正月边界与 ΔT 外推区，44 年，
# 均已定性入档）——**农历 762 在分歧清单内（用户定夺不入表）**。
# 窗口内 Tyme 锚点链自洽、无任何结构缺陷——直接取库结构编码。
#
# 关键口径：
#   - Tyme 的 LunarMonth.get_first_julian_day() 为儒略日整数，与运行时
#     GDate 同口径（实测 1900-01-31 = 2415051）；月首 JDN 与儒略历/
#     格里历标签无关，762 起锚点全为正年。
#   - 锚点位编码 = 正月初一所在公历（proleptic Gregorian）月/日，
#     由 JDN 反演（jdn_to_gregorian）。
#   - Tyme 对 1582-10-15 前按儒略历标签解释——本生成器一律经 JDN
#     中转，不直接使用其年月日标签。
#
# 用法（Python 依赖一律虚拟环境，禁止全局安装）：
#   uv venv /tmp/solar-venv
#   uv pip install --python /tmp/solar-venv/bin/python tyme4py lunar-python
#   /tmp/solar-venv/bin/python tools/gen-lunar-table.py \
#     > features/traditional/lunar-table.h
#   可选 --check：全量对拍（公历 763-01-01..2056-12-31 共 471,745 天，
#     按 C 端解码约定重构日期序列 vs lunar_python 日级〔JDN 口径〕；
#     窗口内三方结构全等，lp 日级为有效交叉参考）
#   可选 --oracle FILE：输出一致性测试样本（分层采样，每行：公历年
#     月 日 农历年 月号 闰(0/1) 月内日序）。
#
# 位布局（每条 1 guint32）：
#   bit  0–3    闰月月号（0 = 无闰月；1–12）
#   bit  4–15   正月–腊月各月大小（1 = 大月 30 天，0 = 小月 29 天）
#   bit  16     恒 0（保留）
#   bit  17     闰月大小（1 = 大月，0 = 小月）
#   bit  18–23  正月初一锚点：bit 23 = 月−1（1 月=0 / 2 月=1），
#               bit 18–22 = 日−1（5 bit 容 1–31）
# 条目 = 农历 762–2056 年逐年一条（1295 条）；表索引 = 公历年号
# （农历 Y 年正月初一恒落公历 Y 年 1/21–2/21——生成期断言）。

import math
import sys

YEAR_MIN = 763                  # 农历 763（表首农历完整年；762 三库分歧不入表）
YEAR_MAX = 2056
RUN_JDN_MIN = None              # 农历 763 正月初一（main 中自表推导）
RUN_JDN_MAX = None              # 农历 2056 腊月末（main 中自表推导）

J2000 = 2451545.0


def gregorian_to_jdn(y, m, d):
    """proleptic Gregorian → JDN 整数（Fliegel–Van Flandern；GDate 同值）。"""
    a = (14 - m) // 12
    yy = y + 4800 - a
    mm = m + 12 * a - 3
    return d + (153 * mm + 2) // 5 + 365 * yy + yy // 4 - yy // 100 \
        + yy // 400 - 32045


def jdn_to_gregorian(jdn):
    """JDN 整数 → proleptic Gregorian (y, m, d)（正演公式反演）。"""
    y = ((jdn - int(J2000)) * 400) // 146097 + 2026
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


# ---- Tyme 基底 ----

def tyme_year_months(Y):
    """tyme4py 农历 Y 年月表 [(月号, 闰?, 天数, 首日JDN)]。"""
    from tyme4py.lunar import LunarYear
    out = []
    for m in LunarYear.from_year(Y).get_months():
        if m.get_year() != Y:
            continue
        fj = m.get_first_julian_day()
        if isinstance(fj, int):
            jdn = fj
        elif isinstance(fj, float):
            jdn = int(math.floor(fj + 0.5))
        else:
            jdn = int(math.floor(fj.get_day() + 0.5))
        out.append((m.get_month(), m.is_leap(), m.get_day_count(), jdn))
    return out


def check_year_structure(Y, months):
    """逐年结构校验：12/13 月、月号 1..12、闰随基础月、年长 351–387。"""
    non_leap = [mn for mn, lp, _, _ in months if not lp]
    if non_leap != list(range(1, 13)):
        sys.exit(f"{Y} 年月号异常：{non_leap}")
    leaps = [mn for mn, lp, _, _ in months if lp]
    if len(leaps) > 1:
        sys.exit(f"{Y} 年闰月多于一个：{leaps}")
    for mno in leaps:
        idx = next(i for i, (mn, lp, _, _) in enumerate(months)
                   if lp and mn == mno)
        if idx == 0 or months[idx - 1][0] != mno or months[idx - 1][1]:
            sys.exit(f"{Y} 年闰{mno}月未紧随其基础月")
    total = sum(sz for _, _, sz, _ in months)
    if total < 351 or total > 387:
        sys.exit(f"{Y} 年总天数异常：{total}")


def build_years():
    """Tyme 基底 → [(农历年, 锚点JDN, 月表)]，含全表锚点链自洽断言。"""
    years = []
    for Y in range(YEAR_MIN, YEAR_MAX + 1):
        months = tyme_year_months(Y)
        check_year_structure(Y, months)
        anchor = next(jd for mn, lp, _, jd in months if mn == 1 and not lp)
        years.append((Y, anchor, months))
    for i in range(len(years) - 1):
        y, anchor, months = years[i]
        total = sum(sz for _, _, sz, _ in months)
        gap = years[i + 1][1] - anchor
        if gap != total:
            sys.exit(f"{y}→{y+1} 锚点链断裂：差 {gap} ≠ 年长 {total}")
    return years


def encode_years(years):
    """按运行时解码约定编码 → [(农历年, entry)]，含锚点断言。"""
    out = []
    for y, anchor, months in years:
        ay, am, ad = jdn_to_gregorian(anchor)
        if ay != y:
            sys.exit(f"{y} 年锚点所在公历年异常：{ay}（应同年）")
        if not ((am == 1 and 21 <= ad <= 31) or (am == 2 and 1 <= ad <= 21)):
            sys.exit(f"{y} 年锚点月日越界：{am}-{ad}（应 1/21–2/21）")
        e = 0
        leap_no = 0
        for mno, leap, size, _ in months:
            if leap:
                leap_no = mno
                if size == 30:
                    e |= 1 << 17
            else:
                if size == 30:
                    e |= 1 << (4 + mno - 1)
        e |= leap_no
        e |= (((am - 1) << 5) | (ad - 1)) << 18
        out.append((y, e))
    return out


def decode_entry(e):
    """按 C 端 convert 顺序解码 → [(月号, 闰?, 天数)]。"""
    leap_no = e & 0xF
    ms = []
    for m in range(1, 13):
        ms.append((m, False, 30 if (e >> (4 + m - 1)) & 1 else 29))
        if m == leap_no:
            ms.append((m, True, 30 if (e >> 17) & 1 else 29))
    return ms


def decode_anchor(e):
    """锚点位解码 → (月, 日)（公历农历 Y 年 1–2 月内）。"""
    return 1 + ((e >> 23) & 1), 1 + ((e >> 18) & 0x1F)


def reconstruct(entries):
    """按表重构逐日序列：yield (公历年, 月, 日, jdn, 农历年, 月号, 闰?, 日序)。"""
    for y, e in entries:
        am, ad = decode_anchor(e)
        jdn = gregorian_to_jdn(y, am, ad)
        for mno, leap, size in decode_entry(e):
            for dom in range(1, size + 1):
                gy, gm, gd = jdn_to_gregorian(jdn)
                yield gy, gm, gd, jdn, y, mno, leap, dom
                jdn += 1


def check_roundtrip(entries):
    """全量对拍：重构序列 vs lunar_python 日级（运行时全范围 =
    农历 763 正月初一 .. 农历 2056 腊月末）。"""
    from lunar_python import Solar
    diff = 0
    checked = 0
    for gy, gm, gd, jdn, y, mno, leap, dom in reconstruct(entries):
        if jdn > RUN_JDN_MAX:
            break
        l = Solar.fromJulianDay(jdn - 0.5).getLunar()
        if (l.getYear(), abs(l.getMonth()), l.getMonth() < 0, l.getDay()) \
                != (y, mno, leap, dom):
            diff += 1
            if diff <= 5:
                print(f"对拍不一致 {gy}-{gm:02d}-{gd:02d} "
                      f"表=({y},{mno}月{'闰' if leap else ''},{dom}日) "
                      f"lp=({l.getYear()},{l.getMonth()}月,{l.getDay()}日)",
                      file=sys.stderr)
        checked += 1
    expect = RUN_JDN_MAX - RUN_JDN_MIN + 1
    if checked != expect:
        sys.exit(f"对拍覆盖异常：{checked} 天（应 {expect}）")
    if diff:
        sys.exit(f"全量对拍存在 {diff} 处不一致")
    print(f"全量对拍：{checked} 天零分歧（农历 763 正月初一 .. 2056 腊月末，"
          f"vs lunar_python 日级；窗口内三方结构全等）", file=sys.stderr)


def write_oracle(path, entries):
    """一致性测试样本（分层采样，仅运行时可达段；收集后按日期排序
    写出——首末日补采行并入排序，保证测试加载器的递增断言）。"""
    rows = []
    for y, e in entries:
        am, ad = decode_anchor(e)
        months = decode_entry(e)
        jdn = gregorian_to_jdn(y, am, ad)
        for mi, (mno, leap, size) in enumerate(months):
            is_last = mi == len(months) - 1
            if 1900 <= y <= 2056 or y % 100 == 0:
                doms = {1, 15, size}
            else:
                doms = set()
                if mno == 1 and not leap:
                    doms.add(1)             # 正月初一
                if leap:
                    doms.update((1, size))  # 闰月首末
                if is_last:
                    doms.add(size)          # 除夕
            for dom in sorted(doms):
                jd = jdn + dom - 1
                if RUN_JDN_MIN <= jd <= RUN_JDN_MAX:
                    rows.append((jd, y, mno, leap, dom))
            jdn += size
    # 首末日显式补采（并入排序）
    for jd in (RUN_JDN_MIN, RUN_JDN_MAX):
        for y2, m2, lp2, dom2 in _locate(entries, jd):
            rows.append((jd, y2, m2, lp2, dom2))
    rows.sort()
    dedup = []
    prev = None
    for r in rows:
        if prev is not None and r[0] == prev:
            continue
        dedup.append(r)
        prev = r[0]
    rows = dedup
    with open(path, "w", encoding="utf-8") as f:
        f.write("# 内置农历一致性测试 oracle（寿星天文历法 tyme4py 生成，批次 F2）\n")
        f.write("# 字段：公历年 公历月 公历日 农历年 月号 闰(0/1) 月内日序\n")
        f.write("# 口径：每农历年正月初一+除夕必采；每闰月初一/月末必采；\n")
        f.write("#       每 100 个农历年全月（初一/十五/月末）；1900–2056\n")
        f.write("#       保持全月口径（与 CAS 官方对拍段连续）；首末日必采\n")
        for jd, y, mno, leap, dom in rows:
            gy, gm, gd = jdn_to_gregorian(jd)
            f.write(f"{gy} {gm} {gd} {y} {mno} {int(leap)} {dom}\n")
    print(f"oracle 样本：{len(rows)} 行 → {path}", file=sys.stderr)


def _locate(entries, jdn):
    """jdn → [(农历年, 月号, 闰?, 日序)]：锚点定位 + 月循环（与 C 端同构）。"""
    for y, e in entries:
        am, ad = decode_anchor(e)
        start = gregorian_to_jdn(y, am, ad)
        months = decode_entry(e)
        total = sum(s for _, _, s in months)
        if start <= jdn < start + total:
            rem = jdn - start
            for mno, leap, size in months:
                if rem < size:
                    return [(y, mno, leap, rem + 1)]
                rem -= size
            sys.exit("定位月循环不可达（年表自洽异常）")
    sys.exit(f"定位异常：jdn={jdn} 不在表覆盖段")


def main():
    global RUN_JDN_MIN, RUN_JDN_MAX
    do_check = "--check" in sys.argv
    oracle_path = None
    if "--oracle" in sys.argv:
        i = sys.argv.index("--oracle")
        if i + 1 >= len(sys.argv):
            sys.exit("--oracle 需要文件路径参数")
        oracle_path = sys.argv[i + 1]

    years = build_years()
    entries = encode_years(years)
    if len(entries) != YEAR_MAX - YEAR_MIN + 1:
        sys.exit("编码条目数异常")
    # 运行时窗口（农历完整年）：表首年正月初一 .. 表末年腊月末
    RUN_JDN_MIN = gregorian_to_jdn(YEAR_MIN, *decode_anchor(entries[0][1]))
    last_e = entries[-1][1]
    last_total = sum(s for _, _, s in decode_entry(last_e))
    RUN_JDN_MAX = gregorian_to_jdn(YEAR_MAX, *decode_anchor(last_e)) \
        + last_total - 1

    # 春节互证（与法定假日数据：2026/2027）
    for fy, expect in ((2026, (2026, 2, 17)), (2027, (2027, 2, 6))):
        am, ad = decode_anchor(dict(entries)[fy])
        if (fy, am, ad) != expect:
            sys.exit(f"春节互证失败：{fy} 年正月初一 = {fy}-{am:02d}-{ad:02d}"
                     f"（应 {expect[0]}-{expect[1]:02d}-{expect[2]:02d}）")
    print("春节互证：2026-02-17 ✓ 2027-02-06 ✓（与法定假日数据一致）",
          file=sys.stderr)

    # 锚点观测窗口（断言 1/21–2/21，实测报告）
    days1 = []
    days2 = []
    for y, e in entries:
        am, ad = decode_anchor(e)
        (days1 if am == 1 else days2).append(ad)
    print(f"锚点窗口实测：1 月 {min(days1)}–{max(days1)} 日、"
          f"2 月 {min(days2)}–{max(days2)} 日（全 {len(entries)} 年）",
          file=sys.stderr)

    if do_check:
        check_roundtrip(entries)
    if oracle_path:
        write_oracle(oracle_path, entries)

    write_header(entries, sys.stdout)
    print(f"共 {len(entries)} 条（农历 {YEAR_MIN}–{YEAR_MAX}）",
          file=sys.stderr)


def write_header(entries, out):
    out.write("#ifndef __CAL_LUNAR_TABLE_H__\n")
    out.write("#define __CAL_LUNAR_TABLE_H__\n")
    out.write("/* 内置农历锚点年表（农历 762–2056，1295 条）——批次 F2 锚点表\n")
    out.write(" * 改版 + 扩年域（2026-11-30 用户定稿，design.md §3.18）：\n")
    out.write(" * 寿星天文历法（tyme4py 内核）生成，公历骨架 763–2056 全覆盖。\n")
    out.write(" * 范围依据 = 三库仲裁（lunar_python/tyme4py/sxtwl 全量对比）：\n")
    out.write(" * 763–2056 连续 1294 年三方完全一致（ΔT 被史料与实测钉死的\n")
    out.write(" * 共识窗口），两端分歧已定性入档。公历 763 年开头属农历 762\n")
    out.write(" * 年年末段——表首整年条目覆盖。锚点位 = 正月初一所在公历\n")
    out.write(" * （proleptic Gregorian）月/日。本文件为生成产物，请勿手工修改；\n")
    out.write(" * 重新生成与全量对拍：\n")
    out.write(" * /tmp/solar-venv/bin/python tools/gen-lunar-table.py --check \\\n")
    out.write(" *   > 本文件（--oracle FILE 输出一致性测试样本）。\n")
    out.write(" *\n")
    out.write(" * 位布局：\n")
    out.write(" *   bit  0–3    闰月月号（0 = 无闰月；1–12）\n")
    out.write(" *   bit  4–15   正月–腊月各月大小（1 = 大月 30 天，0 = 小月 29 天）\n")
    out.write(" *   bit  16     恒 0（保留）\n")
    out.write(" *   bit  17     闰月大小（1 = 大月，0 = 小月）\n")
    out.write(" *   bit  18–23  正月初一锚点：bit 23 = 月−1（1月=0/2月=1），\n")
    out.write(" *               bit 18–22 = 日−1（农历 Y 年正月初一恒落公历\n")
    out.write(" *               Y 年 1/21–2/21，表索引 = 公历年号；表末年条目\n")
    out.write(" *               的月序延伸至公历下一年春节前）\n")
    out.write(" */\n")
    out.write("#define CAL_LUNAR_TABLE_BASE_YEAR 763\n")
    out.write(f"#define CAL_LUNAR_TABLE_YEARS {len(entries)}\n")
    out.write("static const guint32 cal_lunar_table[CAL_LUNAR_TABLE_YEARS] =\n")
    out.write("{\n")
    for i, (_, e) in enumerate(entries):
        sep = "    " if (i + 1) % 8 == 0 or i + 1 == len(entries) else ""
        out.write(f"    0x{e:08X},{sep}")
        if (i + 1) % 8 == 0:
            out.write("\n")
    out.write("\n};\n")
    out.write("#endif /* !__CAL_LUNAR_TABLE_H__ */\n")


if __name__ == "__main__":
    main()
