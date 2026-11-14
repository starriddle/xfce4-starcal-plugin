# SPDX-License-Identifier: GPL-2.0-or-later
#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# 离线节气数据生成器（阶段 5，design.md §3.21）
#
# 数据源（权威）：香港天文台《二十四節氣的日期及時間資料》逐年 XML
#   https://www.hko.gov.hk/en/gts/astronomy/data/files/24SolarTerms_<Year>.xml
#   （HM Nautical Almanac Office 天文年历数据，UTC+8，逐分钟；官方逐年
#   发布——实测探测（2026-11-14）仅 2019–2028 可获取，新年份发布后
#   重跑本脚本增补）
#
# 用法（开发期，产物入仓；Python 依赖一律装虚拟环境，禁止全局安装）：
#   uv venv /tmp/solar-venv
#   uv pip install --python /tmp/solar-venv/bin/python lunar-python
#   /tmp/solar-venv/bin/python tools/gen-solar-terms.py \
#     > data/festivals/chinese-solar-term-hko.conf
#   可选 --verify：用 lunar-python（寿星算法）对全部官方年份做分钟级
#   全量对照（四舍五入到分钟一致才通过，任一不一致即报错退出）。
#   --shouxing：生成寿星全量数据（1900–2100，秒级 second 键）→
#     data/festivals/chinese-solar-term-sx.conf（双源并存由用户在副行
#     优先级自行选择，2026-11-14 用户定稿；--verify 同时输出与本地
#     HKO 文件的重叠对照报告 ±31s）。
#
# 精度：日期与时刻直接取自官方表（与紫金山天文台《中国天文年历》同源
#   历书），无算法误差；时刻到分钟（second 键不出现 → 显示 HH:MM）。
# 条目 id = <slug>-<year>-<MMDD>；单文件；新年份追加后重跑即可。

import os
import re
import sys
import time
import urllib.request

BASE = ("https://www.hko.gov.hk/en/gts/astronomy/data/files/"
        "24SolarTerms_{year}.xml")
YEARS = range(2019, 2031)          # 缺失年份（404）自动跳过并提示

# XML 行序 = 年内时间序（小寒 → 冬至）
TERMS = [
    ("小寒", "xiaohan", "Minor Cold"),
    ("大寒", "dahan", "Major Cold"),
    ("立春", "lichun", "Start of Spring"),
    ("雨水", "yushui", "Rain Water"),
    ("惊蛰", "jingzhe", "Awakening of Insects"),
    ("春分", "chunfen", "Spring Equinox"),
    ("清明", "qingming", "Clear and Bright"),
    ("谷雨", "guyu", "Grain Rain"),
    ("立夏", "lixia", "Start of Summer"),
    ("小满", "xiaoman", "Grain Buds"),
    ("芒种", "mangzhong", "Grain in Ear"),
    ("夏至", "xiazhi", "Summer Solstice"),
    ("小暑", "xiaoshu", "Minor Heat"),
    ("大暑", "dashu", "Major Heat"),
    ("立秋", "liqiu", "Start of Autumn"),
    ("处暑", "chushu", "End of Heat"),
    ("白露", "bailu", "White Dew"),
    ("秋分", "qiufen", "Autumn Equinox"),
    ("寒露", "hanlu", "Cold Dew"),
    ("霜降", "shuangjiang", "Frost's Descent"),
    ("立冬", "lidong", "Start of Winter"),
    ("小雪", "xiaoxue", "Minor Snow"),
    ("大雪", "daxue", "Major Snow"),
    ("冬至", "dongzhi", "Winter Solstice"),
]
SLUG = {zh: slug for zh, slug, _ in TERMS}
EN = {zh: en for zh, _, en in TERMS}
ROW_RE = re.compile(r"<M>(\d{2})</M><D>(\d{2})</D><hm>(\d{2}):(\d{2})</hm>")

# 跨年节气拼音键 → 中文名归一（JieQi 表中这些键的中文键存上一个冬天，
# 同名拼音键才是当年；其余 17 个节气仅中文键且即为当年）
PINYIN = {"DA_XUE": "大雪", "DONG_ZHI": "冬至", "XIAO_HAN": "小寒",
          "DA_HAN": "大寒", "LI_CHUN": "立春", "YU_SHUI": "雨水",
          "JING_ZHE": "惊蛰"}

# 寿星全量范围（与内置农历年表一致）
SHOUXING_RANGE = range(1900, 2101)


def fetch_year(year, retries=3):
    """官方 XML → [(slug, y, m, d, hour, minute, zh)]；404 = 尚未发布。
    网络类错误（超时/连接失败）重试若干次（HKO 偶发瞬断）。"""
    url = BASE.format(year=year)
    for attempt in range(retries + 1):
        try:
            with urllib.request.urlopen(url, timeout=30) as resp:
                text = resp.read().decode("utf-8")
            break
        except urllib.error.HTTPError as e:
            if e.code == 404:
                print(f"提示：{year} 官方尚未发布（404），跳过", file=sys.stderr)
                return None
            raise
        except (urllib.error.URLError, TimeoutError, OSError) as e:
            if attempt == retries:
                raise
            print(f"提示：{year} 网络错误（{e}），重试 {attempt + 1}/{retries}",
                  file=sys.stderr)
            time.sleep(3)
    rows = ROW_RE.findall(text)
    if len(rows) != 24:
        sys.exit(f"{year} 官方数据行数异常：{len(rows)}（应 24）")
    out = []
    for (zh, slug, _), (m, d, hh, mm) in zip(TERMS, rows):
        out.append((slug, year, int(m), int(d), int(hh), int(mm), zh))
    return out


def verify_with_lunar_python(all_rows):
    """寿星算法（lunar-python）对照：分钟级一致才通过（2026-11-14 用户
    定稿）。比对规则：官方表为四舍五入到分钟 → 算法时刻同样四舍五入
    （差 ≤30 秒视为同一分钟）；表中"冬至"等中文键存的是上一个冬天，
    跨年拼音键（DONG_ZHI 等）才是当年——统一按 名称归一 + 年份 全表
    匹配；任一条目缺失或不一致即报错退出。"""
    try:
        from lunar_python import Solar
    except ImportError:
        sys.exit("lunar-python 不可用（见头部用法：uv venv 安装），无法对照")
    mismatch = 0
    for slug, y, m, d, hh, mm, zh in all_rows:
        lunar = Solar.fromYmdHms(y, 6, 15, 12, 0, 0).getLunar()
        found = None
        for key, got in lunar.getJieQiTable().items():
            name = PINYIN.get(key, key)
            if name != zh or got.getYear() != y:
                continue
            found = got
            break
        if found is None:
            mismatch += 1
            print(f"对照缺失：{y} {zh} 官方 {m:02d}-{d:02d} {hh:02d}:{mm:02d}"
                  f" —— 算法表未覆盖", file=sys.stderr)
            continue
        delta = abs((found.getHour() * 3600 + found.getMinute() * 60
                     + found.getSecond()) - (hh * 3600 + mm * 60))
        if delta > 30:
            mismatch += 1
            print(f"对照不一致：{y} {zh} 官方 {m:02d}-{d:02d} {hh:02d}:{mm:02d}"
                  f" vs 寿星 {found.toYmdHms()}", file=sys.stderr)
    total = len(all_rows)
    print(f"寿星算法对照：{total - mismatch}/{total} 分钟级一致（四舍五入）",
          file=sys.stderr)
    if mismatch:
        sys.exit(f"算法对照未达分钟级全量一致（{mismatch}/{total} 失配）")


def shouxing_rows():
    """寿星算法全量生成（1900–2100，秒级）：每年 6/15 锚点取 JieQi 表，
    跨年键归一后按固定节气序输出 [(slug, y, m, d, hh, mm, ss, zh)]。
    任一节气缺失或重复即报错退出（对照背书：2019–2028 十年官方
    ±31s 全量一致）。"""
    from lunar_python import Solar
    out = []
    for y in SHOUXING_RANGE:
        lunar = Solar.fromYmdHms(y, 6, 15, 12, 0, 0).getLunar()
        by_name = {}
        for key, got in lunar.getJieQiTable().items():
            if got.getYear() != y:
                continue
            name = PINYIN.get(key, key)
            if name in by_name:
                sys.exit(f"{y} {name} 算法表出现重复条目")
            by_name[name] = got
        for zh, slug, _ in TERMS:
            found = by_name.get(zh)
            if found is None:
                sys.exit(f"{y} {zh} 算法表未覆盖")
            out.append((slug, y, found.getMonth(), found.getDay(),
                        found.getHour(), found.getMinute(),
                        found.getSecond(), zh))
    return out


def write_shouxing(do_overlap):
    """寿星全量 conf 输出（stdout）：1900–2100 × 24，秒级 second 键。
    --verify 同时输出与本地 HKO 文件的重叠对照报告（±31s）。"""
    all_rows = shouxing_rows()
    ids = [f"{slug}-{y}-{m:02d}{d:02d}" for slug, y, m, d, *_ in all_rows]
    if len(ids) != len(set(ids)):
        sys.exit("寿星条目 id 重复")

    if do_overlap:
        hko_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                os.pardir, "data", "festivals",
                                "chinese-solar-term-hko.conf")
        hko = {}
        try:
            text = open(hko_path, encoding="utf-8").read()
        except OSError as e:
            sys.exit(f"HKO 文件不可读（{hko_path}）：{e}")
        for slug, y, zh, mo, d, hh, mm in re.findall(
                r"\[item/([a-z]+)-(\d{4})-\d{4}\]\nname = .+?\n"
                r"name\[zh_CN\] = (.+?)\ntype = gregorian\nyear = \d+\n"
                r"month = (\d+)\nday = (\d+)\nhour = (\d+)\nminute = (\d+)\n",
                text):
            hko[(slug, int(y))] = (int(mo), int(d), int(hh), int(mm), zh)
        ok = 0
        for slug, y, m, d, hh, mm, ss, zh in all_rows:
            ref = hko.get((slug, y))
            if ref is None:
                continue                       # 文件重叠段之外的年份
            delta = abs((hh * 3600 + mm * 60 + ss)
                        - (ref[2] * 3600 + ref[3] * 60))
            if delta <= 31:
                ok += 1
            else:
                print(f"对照不一致：{y} {zh} 官方 {ref[0]:02d}-{ref[1]:02d} "
                      f"{ref[2]:02d}:{ref[3]:02d} vs 寿星 {m:02d}-{d:02d} "
                      f"{hh:02d}:{mm:02d}:{ss:02d}", file=sys.stderr)
        print(f"寿星 vs HKO 重叠对照：{ok}/{len(hko)} 一致（±31s）",
              file=sys.stderr)

    out = sys.stdout
    out.write("# 中国二十四节气（寿星算法）— 公历固定条目（含交节时刻，秒级）\n")
    out.write("# 数据来源：寿星天文历法（lunar-python 算法生成；官方对照\n")
    out.write("#   2019–2028 十年 ±31s 全量一致——与 HKO 历书偏离恒不超过 31 秒）\n")
    out.write(f"# 范围：{SHOUXING_RANGE[0]}–{SHOUXING_RANGE[-1]} 全量（与内置\n")
    out.write("#   农历年表一致）。本文件为生成产物，请勿手工修改\n")
    out.write("# 时刻到秒（second 键 → 显示 HH:MM:SS）\n")
    out.write("# 条目 id = <slug>-<year>-<MMDD>；隐藏示例：[chinese-solar-term-sx/qingming-*]\n")
    out.write("\n[general]\n")
    out.write("id = chinese-solar-term-sx\n")
    out.write("name = Shouxing Solar Terms\n")
    out.write("name[zh_CN] = 寿星节气\n\n")
    cur_year = None
    for slug, y, m, d, hh, mm, ss, zh in all_rows:
        if y != cur_year:
            cur_year = y
            out.write(f"# ── {y} 年 ──────────────────────────────\n")
        out.write(f"[item/{slug}-{y}-{m:02d}{d:02d}]\n")
        out.write(f"name = {EN[zh]}\n")
        out.write(f"name[zh_CN] = {zh}\n")
        out.write("type = gregorian\n")
        out.write(f"year = {y}\n")
        out.write(f"month = {m}\n")
        out.write(f"day = {d}\n")
        out.write(f"hour = {hh}\n")
        out.write(f"minute = {mm}\n")
        out.write(f"second = {ss}\n\n")
    print(f"共 {len(all_rows)} 条（{SHOUXING_RANGE[0]}–{SHOUXING_RANGE[-1]}"
          f" 全量，秒级）", file=sys.stderr)


def main():
    if "--shouxing" in sys.argv:
        write_shouxing(do_overlap="--verify" in sys.argv)
        return
    do_verify = "--verify" in sys.argv
    do_verify = "--verify" in sys.argv
    years = []
    all_rows = []
    for year in YEARS:
        rows = fetch_year(year)
        if rows is None:
            continue
        years.append(year)
        all_rows.extend(rows)
    if not years:
        sys.exit("无任何官方数据年份可用")
    if do_verify:
        verify_with_lunar_python(all_rows)

    ids = [f"{slug}-{y}-{m:02d}{d:02d}" for slug, y, m, d, *_ in all_rows]
    if len(ids) != len(set(ids)):
        sys.exit("条目 id 重复")

    out = sys.stdout
    out.write("# 中国二十四节气（HKO 官方）— 公历固定条目（含交节时刻）\n")
    out.write("# 数据来源：香港天文台《二十四節氣的日期及時間資料》\n")
    out.write("#   （HM Nautical Almanac Office 天文年历数据，UTC+8，逐分钟）\n")
    out.write(f"# 范围：{years[0]}–{years[-1]}（官方已发布年份；新年份发布后\n")
    out.write("#   重跑 tools/gen-solar-terms.py 增补）。本文件为生成产物，\n")
    out.write("#   请勿手工修改\n")
    out.write("# 时刻到分钟（无 second 键 → 显示 HH:MM）\n")
    out.write("# 条目 id = <slug>-<year>-<MMDD>；隐藏示例：[chinese-solar-term-hko/qingming-*]\n")
    out.write("\n[general]\n")
    out.write("id = chinese-solar-term-hko\n")
    out.write("name = HKO Solar Terms\n")
    out.write("name[zh_CN] = HKO 节气\n\n")
    cur_year = None
    for slug, y, m, d, hh, mm, zh in all_rows:
        if y != cur_year:
            cur_year = y
            out.write(f"# ── {y} 年 ──────────────────────────────\n")
        out.write(f"[item/{slug}-{y}-{m:02d}{d:02d}]\n")
        out.write(f"name = {EN[zh]}\n")
        out.write(f"name[zh_CN] = {zh}\n")
        out.write("type = gregorian\n")
        out.write(f"year = {y}\n")
        out.write(f"month = {m}\n")
        out.write(f"day = {d}\n")
        out.write(f"hour = {hh}\n")
        out.write(f"minute = {mm}\n\n")
    print(f"共 {len(all_rows)} 条（{years[0]}–{years[-1]}，"
          f"{len(years)} 年）", file=sys.stderr)


if __name__ == "__main__":
    main()
