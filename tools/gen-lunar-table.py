# SPDX-License-Identifier: GPL-2.0-or-later
#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# 内置农历年表生成器（阶段 7 批次 F，design.md §3.18）——数据源换版
#
# 寿星天文历法（lunar-python，虚拟环境）替代原 ICU chinese 历法来源
# （方案 2，2026-11-14 用户定稿）。动机：ICU 新月/中气为通用天文近似
# （Calendrical Calculations 算法族），与紫金山官方编算在 12 个农历
# 年份分歧（实测 417/73384 天：置闰与月首漂移，含 2027 春节 ICU=02-07
# vs 官方 02-06）；寿星与官方对齐（节气对照 240/240，2026/2027 春节
# 与法定假日数据互证）。
# 基准：1900-01-31 = 庚子年正月初一（与原 ICU 表同日，运行时查表逻辑
# 零改动）。
#
# 用法（Python 依赖一律虚拟环境，禁止全局安装）：
#   uv venv /tmp/solar-venv
#   uv pip install --python /tmp/solar-venv/bin/python lunar-python
#   /tmp/solar-venv/bin/python tools/gen-lunar-table.py \
#     > features/traditional/lunar-table.h
#   可选 --check：全量对拍（1900-01-31..2100-12-31 共 73384 天，按 C 端
#     解码约定重构日期序列 vs lunar_python，任一不一致即报错退出）
#   可选 --oracle FILE：输出一致性测试样本（每月初一日/十五日/月末，
#     每行：公历年 公历月 公历日 农历年 月号 闰(0/1) 月内日序）。
#
# 位布局（与原 ICU 表及运行时解码约定一致）：
#   bit  0–3    闰月月号（0 = 无闰月；1–12）
#   bit  4–15   正月–腊月各月大小（1 = 大月 30 天，0 = 小月 29 天）
#   bit  16     恒 0（保留）
#   bit  17     闰月大小（1 = 大月，0 = 小月）
# 条目 = 农历 1900–2100 年逐年一条（201 条）。

import os
import re
import sys
from datetime import date, timedelta

BASE = date(1900, 1, 31)        # 庚子年正月初一（表基准）
RANGE_YEARS = 201               # 1900–2100
WALK_END = date(2101, 4, 1)     # 覆盖农历 2100 年末（2101 年春节后）

STEMS = "甲乙丙丁戊己庚辛壬癸"
BRANCHES = "子丑寅卯辰巳午未申酉戌亥"


def enumerate_days():
    """逐日枚举 lunar_python → [(date, 农历年, 月号, 闰?)]。"""
    from lunar_python import Solar
    l = Solar.fromYmd(BASE.year, BASE.month, BASE.day).getLunar()
    if not (l.getYear() == 1900 and abs(l.getMonth()) == 1 and l.getDay() == 1
            and l.getYearInGanZhi() == "庚子"):
        sys.exit("基准异常：1900-01-31 不是 1900 年（庚子）正月初一")
    seq = []
    d = BASE
    while d <= WALK_END:
        l = Solar.fromYmd(d.year, d.month, d.day).getLunar()
        seq.append((d, l.getYear(), abs(l.getMonth()),
                    "闰" in l.getMonthInChinese()))
        d += timedelta(days=1)
    return seq


def build_years(seq):
    """日序列 → [(农历年, [(月号, 闰?, 天数), ...])]，含自检。"""
    months = []                     # [year, mno, leap, start, size]
    for d, y, mno, leap in seq:
        if months and (months[-1][0], months[-1][1], months[-1][2]) == (y, mno, leap):
            months[-1][4] += 1
        else:
            months.append([y, mno, leap, d, 1])
    years = []
    for y, mno, leap, start, size in months:
        if not years or years[-1][0] != y:
            years.append((y, []))
        years[-1][1].append((mno, leap, size))

    if len(years) < RANGE_YEARS + 1 or years[0][0] != 1900 or years[-1][0] != 2101:
        sys.exit(f"年份覆盖异常：{years[0][0]}–{years[-1][0]}（应 1900–2101 覆盖段）")
    tail = years[-1]
    if tail[0] != 2101 or len(tail[1]) >= 12:
        sys.exit("表外余量异常：2101 年应为不完整覆盖段（仅正月初一起的数月）")
    years = years[:RANGE_YEARS]
    for y, ms in years:
        non_leap = [mno for mno, lp, _ in ms if not lp]
        leaps = [mno for mno, lp, _ in ms if lp]
        if non_leap != list(range(1, 13)):
            sys.exit(f"{y} 年月号异常：{non_leap}")
        if len(leaps) > 1:
            sys.exit(f"{y} 年闰月多于一个：{leaps}")
        for mno in leaps:
            i = next(i for i, (mm, lp, _) in enumerate(ms) if lp and mm == mno)
            if i == 0 or ms[i - 1][0] != mno or ms[i - 1][1]:
                sys.exit(f"{y} 年闰{mno}月未紧随其基础月")
        total = sum(s for _, _, s in ms)
        if total < 353 or total > 385:
            sys.exit(f"{y} 年总天数异常：{total}")
    return years


def encode(years):
    """按运行时解码约定编码 → [(农历年, entry)]。"""
    out = []
    for y, ms in years:
        e = 0
        leap_no = 0
        for mno, leap, size in ms:
            if leap:
                leap_no = mno
                if size == 30:
                    e |= 1 << 17
            else:
                if size == 30:
                    e |= 1 << (4 + mno - 1)
        out.append((y, e | leap_no))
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


def check_roundtrip(entries):
    """全量对拍：按位解码重构日期序列 vs lunar_python（73384 天）。"""
    seq = enumerate_days()
    d = BASE
    idx = 0
    diff = 0
    for y, e in entries:
        for mno, leap, size in decode_entry(e):
            for _ in range(size):
                if idx >= len(seq):
                    sys.exit("重构序列超出枚举范围")
                _, ly, lm, lp = seq[idx]
                if seq[idx][0] != d:
                    sys.exit(f"重构日期错位：{d} vs 枚举 {seq[idx][0]}")
                if (ly, lm, lp) != (y, mno, leap):
                    diff += 1
                    if diff <= 5:
                        print(f"对拍不一致: {d} 表=({y},{mno}月{'闰' if leap else ''}) "
                              f"寿星=({ly},{lm}月{'闰' if lp else ''})", file=sys.stderr)
                idx += 1
                d += timedelta(days=1)
    if idx != len(seq):
        # 表覆盖段之后应为农历 2101 年（表外余量，首个即 2101 正月初一）
        rest = seq[idx:]
        if not rest or rest[0][1] != 2101 or rest[0][2] != 1 \
                or rest[0][3] or any(r[1] != 2101 for r in rest):
            sys.exit("表外余量异常：应为农历 2101 年（超出表范围，正常截断）")
    if diff:
        sys.exit(f"全量对拍存在 {diff} 处不一致")
    print(f"全量对拍：{idx} 天零分歧（1900-01-31 至农历 2100 年末，"
          f"位编码往返无损；表外余量 {len(seq) - idx} 天为农历 2101 年）",
          file=sys.stderr)


def write_header(entries, out):
    out.write("#ifndef __CAL_LUNAR_TABLE_H__\n")
    out.write("#define __CAL_LUNAR_TABLE_H__\n")
    out.write("/* 内置农历年表（1900–2100，201 条）——阶段 7 批次 F 数据源换版：\n")
    out.write(" * 寿星天文历法（lunar-python）生成，替代原 ICU chinese 历法来源。\n")
    out.write(" * 动机：ICU 新月/中气为通用天文近似（Calendrical Calculations 算法族），\n")
    out.write(" * 与紫金山官方编算在 12 个农历年份分歧（实测 417/73384 天：置闰与月首\n")
    out.write(" * 漂移，含 2027 春节 ICU=02-07 vs 官方 02-06）；寿星与官方对齐\n")
    out.write(" * （节气对照 240/240，2026/2027 春节与法定假日数据互证）。\n")
    out.write(" * 基准：1900-01-31 = 庚子年正月初一（与原 ICU 表同日，运行时查表逻辑\n")
    out.write(" * 零改动）。本文件为生成产物，请勿手工修改；重新生成与全量对拍：\n")
    out.write(" * /tmp/solar-venv/bin/python tools/gen-lunar-table.py --check > 本文件\n")
    out.write(" * （--oracle FILE 输出一致性测试样本）。\n")
    out.write(" *\n")
    out.write(" * 位布局：\n")
    out.write(" *   bit  0–3    闰月月号（0 = 无闰月；1–12）\n")
    out.write(" *   bit  4–15   正月–腊月各月大小（1 = 大月 30 天，0 = 小月 29 天）\n")
    out.write(" *   bit  16     恒 0（保留）\n")
    out.write(" *   bit  17     闰月大小（1 = 大月，0 = 小月）\n")
    out.write(" */\n")
    out.write(f"#define CAL_LUNAR_TABLE_BASE_YEAR 1900\n")
    out.write(f"#define CAL_LUNAR_TABLE_YEARS {RANGE_YEARS}\n")
    out.write("static const guint32 cal_lunar_table[CAL_LUNAR_TABLE_YEARS] =\n")
    out.write("{\n")
    for i, (_, e) in enumerate(entries):
        sep = "    " if (i + 1) % 6 == 0 or i + 1 == len(entries) else ""
        out.write(f"    0x{e:08X},{sep}")
        if (i + 1) % 6 == 0:
            out.write("\n")
    out.write("\n};\n")
    out.write("#endif /* !__CAL_LUNAR_TABLE_H__ */\n")


def write_oracle(path):
    """一致性测试样本：每月初一日/十五日/月末（每行 7 字段）。"""
    seq = enumerate_days()
    months = []
    for d, y, mno, leap in seq:
        if months and (months[-1][0], months[-1][1], months[-1][2]) == (y, mno, leap):
            months[-1][4] += 1
        else:
            months.append([y, mno, leap, d, 1])
    with open(path, "w", encoding="utf-8") as f:
        f.write("# 内置农历一致性测试 oracle（寿星 lunar-python 生成，批次 F）\n")
        f.write("# 字段：公历年 公历月 公历日 农历年 月号 闰(0/1) 月内日序\n")
        f.write("# 口径：每月初一日、十五日、月末（原 ICU 采样口径的扩展）\n")
        n = 0
        for y, mno, leap, start, size in months:
            if y > 2100:
                break
            for dom in sorted({1, 15, size}):
                dt = start + timedelta(days=dom - 1)
                f.write(f"{dt.year} {dt.month} {dt.day} {y} {mno} {int(leap)} {dom}\n")
                n += 1
        print(f"oracle 样本：{n} 行 → {path}", file=sys.stderr)


def main():
    do_check = "--check" in sys.argv
    oracle_path = None
    if "--oracle" in sys.argv:
        i = sys.argv.index("--oracle")
        if i + 1 >= len(sys.argv):
            sys.exit("--oracle 需要文件路径参数")
        oracle_path = sys.argv[i + 1]

    years = build_years(enumerate_days())
    entries = encode(years)
    if len(entries) != RANGE_YEARS:
        sys.exit("编码条目数异常")

    # 春节互证（与法定假日数据：2026/2027）
    d = BASE
    dates = {y: None for y in (2026, 2027)}
    for y, e in entries:
        for mno, leap, size in decode_entry(e):
            if y in dates and mno == 1 and not leap:
                dates[y] = d
            d += timedelta(days=size)
    if dates[2026] != date(2026, 2, 17) or dates[2027] != date(2027, 2, 6):
        sys.exit(f"春节互证失败：2026={dates[2026]} 2027={dates[2027]}")
    print("春节互证：2026-02-17 ✓ 2027-02-06 ✓（与法定假日数据一致）",
          file=sys.stderr)

    if do_check:
        check_roundtrip(entries)
    if oracle_path:
        write_oracle(oracle_path)

    # 与原 ICU 表差异统计（旧表须完整可解析——注意 stdout 重定向目标
    # 即本文件时会在进程启动时被截断，此步骤改由外部比对完成）
    old_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                            os.pardir, "features", "traditional",
                            "lunar-table.h")
    try:
        old = open(old_path, encoding="utf-8").read()
        body = old.split("cal_lunar_table")[1].split("};")[0]
        ovals = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", body)]
    except (OSError, IndexError):
        ovals = []
    if len(ovals) == RANGE_YEARS:
        entries_e = [e for _, e in entries]
        diffs = [1900 + i for i, (a, b) in enumerate(zip(ovals, entries_e))
                 if a != b]
        print(f"与原 ICU 表差异：{len(diffs)} 条（{' '.join(map(str, diffs[:14]))}"
              f"{'...' if len(diffs) > 14 else ''}）", file=sys.stderr)
    else:
        print("旧表不可解析（可能已被本次输出覆盖），差异统计请以"
              " git show HEAD 对照", file=sys.stderr)

    write_header(entries, sys.stdout)
    print(f"共 {RANGE_YEARS} 条（1900–2100）", file=sys.stderr)


if __name__ == "__main__":
    main()
