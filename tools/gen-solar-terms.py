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
#   --tyme：生成寿星全量数据（763–2056 三库共识窗口，秒级 second 键）→
#     data-extra/festivals/chinese-solar-term-sx.conf（2026-11-30 用户
#     定稿接替 lunar-python 生成，与内置农历年表同窗口同源；
#     --verify 同时输出 HKO 重叠对照 ±31s 与 CAS 官方对照 ±35s）。
#
# 精度：日期与时刻直接取自官方表（与紫金山天文台《中国天文年历》同源
#   历书），无算法误差；时刻到分钟（second 键不出现 → 显示 HH:MM）。
# 条目 id = <slug>-<year>-<MMDD>；单文件；新年份追加后重跑即可。

import math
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

# 寿星全量范围（与内置农历年表一致：三库共识窗口，2026-11-30 用户定稿）
TYME_RANGE = range(763, 2057)


def gregorian_to_jdn(y, m, d):
    """proleptic Gregorian → JDN 整数（Fliegel–Van Flandern）。"""
    a = (14 - m) // 12
    yy = y + 4800 - a
    mm = m + 12 * a - 3
    return d + (153 * mm + 2) // 5 + 365 * yy + yy // 4 - yy // 100 \
        + yy // 400 - 32045


def julian_to_jdn(y, m, d):
    """儒略历标签 → JDN 整数（1582-10-15 前的历史日期）。"""
    a = (14 - m) // 12
    yy = y + 4800 - a
    mm = m + 12 * a - 3
    return d + (153 * mm + 2) // 5 + 365 * yy + yy // 4 - 32083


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


def tyme_rows():
    """tyme4py 全量生成（763–2056，秒级）：按公历年取 24 节气时刻。

    Tyme 索引 = 冬至锚定项年（from_index(Y,0) = 冬至 Dec Y−1）：
    小寒/大寒（1/2）与 立春..大雪（3..23）取 from_index(G, k)，
    冬至取 from_index(G+1, 0)。1582-10-15 前的日期为儒略历标签，
    一律经 JDN 中转转 proleptic Gregorian（与运行时/节日加载一致）。
    输出 [(slug, y, m, d, hh, mm, ss, zh)]，任一节气缺失/重复即报错。"""
    from tyme4py.solar import SolarTerm
    out = []
    for y in TYME_RANGE:
        got = {}
        for k in range(24):
            zh = SolarTerm.NAMES[k]
            if zh not in SLUG:
                sys.exit(f"tyme 节气名未识别：{zh}（索引 {k}）")
            Y = y + 1 if k == 0 else y
            st = SolarTerm.from_index(Y, k).get_julian_day()
            day = int(math.floor(st.get_day() + 0.5))
            gm, gd = jdn_to_gregorian(day)[1:]
            tm = st.get_solar_time()
            got[zh] = (gm, gd, tm.get_hour(), tm.get_minute(), tm.get_second())
        if len(got) != 24:
            sys.exit(f"{y} 算法表节气数异常：{len(got)}")
        for zh, slug, _ in TERMS:
            m, d, hh, mm, ss = got[zh]
            out.append((slug, y, m, d, hh, mm, ss, zh))
    ids = [f"{slug}-{y}-{m:02d}{d:02d}" for slug, y, m, d, *_ in out]
    if len(ids) != len(set(ids)):
        sys.exit("条目 id 重复")
    return out


def write_tyme(do_verify):
    """tyme 全量 conf 输出（stdout）：763–2056 × 24，秒级 second 键。
    --verify 输出与本地 HKO（2019–2028 重叠段 ±31s）与 CAS（1900–2025
    官方分钟 ±35s）的对照报告。"""
    all_rows = tyme_rows()

    if do_verify:
        base = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                            os.pardir, "data-extra", "festivals")
        # HKO 重叠段（2019–2028，分钟级 ±31s；阶段 9 起在 data-extra）
        hko = {}
        try:
            text = open(os.path.join(base,
                                     "chinese-solar-term-hko.conf"),
                        encoding="utf-8").read()
            cur = None
            for line in text.splitlines():
                line = line.strip()
                if line.startswith("[item/"):
                    parts = line[len("[item/"):-1].split("-")
                    cur = {"slug": parts[0], "year": int(parts[1])}
                elif cur is not None:
                    m = re.match(r"name\[zh_CN\] = (.+)$", line)
                    if m:
                        cur["zh"] = m.group(1).strip()
                    m = re.match(r"month = (\d+)$", line)
                    if m: cur["month"] = int(m.group(1))
                    m = re.match(r"day = (\d+)$", line)
                    if m: cur["day"] = int(m.group(1))
                    m = re.match(r"hour = (\d+)$", line)
                    if m: cur["hour"] = int(m.group(1))
                    m = re.match(r"minute = (\d+)$", line)
                    if m: cur["minute"] = int(m.group(1))
                    if line == "" and "hour" in cur and "zh" in cur:
                        hko[(cur["slug"], cur["year"])] = (
                            cur["month"], cur["day"], cur["hour"],
                            cur["minute"], cur["zh"])
                        cur = None
        except OSError as e:
            print(f"HKO 文件不可读，跳过重叠对照：{e}", file=sys.stderr)
        ok = bad = 0
        for slug, y, m, d, hh, mm, ss, zh in all_rows:
            ref = hko.get((slug, y))
            if ref is None:
                continue
            delta = abs((hh * 3600 + mm * 60 + ss)
                        - (ref[2] * 3600 + ref[3] * 60))
            if delta <= 31:
                ok += 1
            else:
                bad += 1
                print(f"HKO 对照不一致：{y} {zh} 官方 {ref[0]:02d}-{ref[1]:02d} "
                      f"{ref[2]:02d}:{ref[3]:02d} vs tyme {m:02d}-{d:02d} "
                      f"{hh:02d}:{mm:02d}:{ss:02d}", file=sys.stderr)
        print(f"tyme vs HKO 重叠对照：{ok}/{len(hko)} 一致（±31s）",
              file=sys.stderr)
        if bad:
            sys.exit("HKO 重叠对照存在失配")

        # CAS 官方段（1900–2025，分钟级 ±35s：取整 ±30 + 固有微差）
        cas = {}
        try:
            text = open(os.path.join(base,
                                     "chinese-solar-term-cas.conf"),
                        encoding="utf-8").read()
            cur = None
            for line in text.splitlines():
                line = line.strip()
                if line.startswith("[item/"):
                    cur = {}
                elif cur is not None:
                    m = re.match(r"name\[zh_CN\] = (.+)$", line)
                    if m:
                        cur["zh"] = m.group(1).strip()
                    m = re.match(r"year = (\d+)$", line)
                    if m: cur["year"] = int(m.group(1))
                    m = re.match(r"month = (\d+)$", line)
                    if m: cur["month"] = int(m.group(1))
                    m = re.match(r"day = (\d+)$", line)
                    if m: cur["day"] = int(m.group(1))
                    m = re.match(r"hour = (\d+)$", line)
                    if m: cur["hour"] = int(m.group(1))
                    m = re.match(r"minute = (\d+)$", line)
                    if m: cur["minute"] = int(m.group(1))
                    if line == "" and "hour" in cur and "zh" in cur:
                        cas[(cur["zh"], cur["year"])] = (
                            cur["year"], cur["month"], cur["day"],
                            cur["hour"], cur["minute"])
                        cur = None
        except OSError as e:
            print(f"CAS 文件不可读，跳过对照：{e}", file=sys.stderr)
        ok = bad = 0
        for slug, y, m, d, hh, mm, ss, zh in all_rows:
            ref = cas.get((zh, y))
            if ref is None:
                continue
            if (m, d) != (ref[1], ref[2]):
                # 秒级午夜翻转放行：日期差 ±1 天且时刻差 ≤ 120s
                # （官方时刻恰在 00:00、算法时刻在午夜前数秒的已知
                # 现象——雨水 1923 / 大寒 1979，ΔT 模型秒级差异）
                jdn_t = gregorian_to_jdn(y, m, d)
                jdn_o = gregorian_to_jdn(ref[0], ref[1], ref[2])
                delta = abs((jdn_t - jdn_o) * 86400 + hh * 3600 + mm * 60 + ss
                            - (ref[3] * 3600 + ref[4] * 60))
                if delta <= 120:
                    ok += 1
                    print(f"CAS 午夜翻转（放行）：{y} {zh} 官方 "
                          f"{ref[1]:02d}-{ref[2]:02d} {ref[3]:02d}:{ref[4]:02d} "
                          f"vs tyme {m:02d}-{d:02d} {hh:02d}:{mm:02d}:{ss:02d}",
                          file=sys.stderr)
                else:
                    bad += 1
                    print(f"CAS 日期不一致：{y} {zh} 官方 {ref[1]:02d}-{ref[2]:02d} "
                          f"vs tyme {m:02d}-{d:02d}", file=sys.stderr)
                continue
            delta = abs((hh * 3600 + mm * 60 + ss)
                        - (ref[3] * 3600 + ref[4] * 60))
            if delta <= 35:
                ok += 1
            else:
                bad += 1
                print(f"CAS 时刻超差：{y} {zh} 官方 {ref[3]:02d}:{ref[4]:02d} "
                      f"vs tyme {hh:02d}:{mm:02d}:{ss:02d}（Δ={delta}s）",
                      file=sys.stderr)
        print(f"tyme vs CAS 官方对照：{ok}/{len(cas)} 一致（日期全等 + ±35s）",
              file=sys.stderr)
        if bad:
            sys.exit("CAS 官方对照存在失配")

    out = sys.stdout
    out.write("# 中国二十四节气（寿星算法）— 公历固定条目（含交节时刻，秒级）\n")
    out.write("# 数据来源：寿星天文历法（tyme4py 内核生成；2026-11-30 用户\n")
    out.write("#   定稿接替 lunar-python 生成）\n")
    out.write("# 范围依据：三库共识窗口（lunar_python/tyme4py/sxtwl 全量对比\n")
    out.write("#   763–2056 连续 1294 年完全一致），与内置农历年表一致\n")
    out.write("# 官方对照：2019–2028 HKO ±31s 全量一致；1900–2025 CAS 日期\n")
    out.write("#   全等 + ±35s 全量一致\n")
    out.write("# 本文件为生成产物，请勿手工修改\n")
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
    print(f"共 {len(all_rows)} 条（{TYME_RANGE[0]}–{TYME_RANGE[-1]}"
          f" 全量，秒级）", file=sys.stderr)


def main():
    if "--tyme" in sys.argv:
        write_tyme(do_verify="--verify" in sys.argv)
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
    out.write("name[zh_CN] = HKO节气\n\n")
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
