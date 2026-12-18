#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# SPDX-License-Identifier: GPL-2.0-or-later
# CAS 官方日历逐日对拍（2026-11-22 入库，用户定夺；2026-12-18 更新
# 至《1821—2026 年日历》+ 单年《2027日历》）
#
# 数据源：中国科学院紫金山天文台《1821—2026 年日历》
#   data-extra/docs/cas/1821-2026日历.pdf（文本型 PDF，620 页 =
#   扉页 + 编制说明 + 206 年 × 3 页，每页 4 个月列；逐日对照农历
#   日期/纪日干支/星期，页首印节气名+月日时分，每年 6 行 × 4 个
#   = 24 节气全量，分钟级，北京时间，均为现代历书模型推算）
#   + 单年《2027日历》（tools/parse-cas-single-year.py 解析）补 2027。
#
# 编制说明关键事实（对拍口径分界，design.md §3.18）：
#   1821-1911 历表以清代《时宪书》为准；1912-1948 以民国历书/国民历
#   为准——旧历书与现代计算模型存在已知日期偏差，本表保留历史原貌
#   不修正；1949-2026 遵循国标《农历的编算和颁行》。因此：
#   - 1949-2026 段农历日期应与内置年表（寿星）逐日一致 → 分歧 = 失败
#   - 1821-1948 段分歧属"历史历书 vs 现代回推"之别 → 只量化报告不判定
#   - 纪日干支（连续纪日）与星期全段应一致 → 分歧 = 失败（解析或公式错）
#   - 节气全段应与寿星节气编译表（solar-term-sx-table.h）分钟级一致 →
#     日期/小时分歧 = 失败，仅分钟差（±1 进位口径）= 警告
#
# 用法（无第三方 Python 依赖；需要 poppler-utils 的 pdftotext）：
#   /tmp/solar-venv/bin/python tools/check-lunar-table-cas.py \
#     --single-year-json /tmp/cas-2027.json \
#     --emit-table features/traditional/lunar-table-cas.h \
#     --emit-terms-c features/traditional/solar-term-cas-table.h
#   可选 --emit-conf PATH：由提取结果生成 chinese-solar-term-cas.conf
#   （扩展节气数据源候选，默认不生成；节名/ slug 表与
#   gen-solar-terms.py 同源复制——该文件名含连字符不可 import）
#
# 退出码：0 = 现代段农历/干支/星期/节气日期全零分歧；1 = 存在失败项。

import argparse
import calendar
import re
import subprocess
import sys
from datetime import date, timedelta
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DEFAULT_PDF = REPO / "data-extra/docs/cas/1821-2026日历.pdf"
DEFAULT_TABLE = REPO / "features/traditional/lunar-table.h"
DEFAULT_SX = REPO / "features/traditional/solar-term-sx-table.h"

YEAR_FIRST = 1821
YEAR_LAST = 2026
ERA_MODERN = 1949          # 编制说明第 4 条：1949-2026 遵循国标模型
# 农历日期比对起点 = PDF 首日（年表 lunar-table.h 覆盖 763–2056，
# 含 1821-01-01 所属农历 1820 年末段，可全段比对）

STEMS = "甲乙丙丁戊己庚辛壬癸"
BRANCHES = "子丑寅卯辰巳午未申酉戌亥"
JDN_GREG_ORD = 1721425     # date.toordinal → JDN 偏移
DAY_GANZHI_K = 49          # (JDN+49) % 60 = 日干支序（甲子=0，同运行时）

MONTH_NAMES = {"正": 1, "二": 2, "三": 3, "四": 4, "五": 5, "六": 6,
               "七": 7, "八": 8, "九": 9, "十": 10, "十一": 11, "十二": 12}

DAY_NAMES = {}
for _i in range(1, 11):
    DAY_NAMES["初" + "一二三四五六七八九十"[_i - 1]] = _i
for _i in range(11, 20):
    DAY_NAMES["十" + "一二三四五六七八九"[_i - 11]] = _i
DAY_NAMES["二十"] = 20
for _i in range(21, 30):
    DAY_NAMES["廿" + "一二三四五六七八九"[_i - 21]] = _i
DAY_NAMES["三十"] = 30

# 逐日单元格：可选月名 + 日名 + 纪日干支 + 星期（-layout 列位对应）
CELL_RE = re.compile(
    r"(闰?(?:十一|十二|正|[一二三四五六七八九十])月)?\s*"
    r"(三十|二十|初[一二三四五六七八九十]|十[一二三四五六七八九]|"
    r"廿[一二三四五六七八九])\s*"
    r"([甲乙丙丁戊己庚辛壬癸][子丑寅卯辰巳午未申酉戌亥])\s*"
    r"([日一二三四五六])")
MONTH_HEADER_RE = re.compile(r"^\s*\d+\s*月\s+\d+\s*月")
YEAR_HEADER_RE = re.compile(r"公元\s*(\d{4})\s*年")

# 24 节气：名 →（年内所在公历月，slug，英文名）——slug/英文名与
# gen-solar-terms.py TERMS 同源复制（该文件名含连字符不可 import）
TERMS = {
    "小寒": (1, "xiaohan", "Minor Cold"),
    "大寒": (1, "dahan", "Major Cold"),
    "立春": (2, "lichun", "Start of Spring"),
    "雨水": (2, "yushui", "Rain Water"),
    "惊蛰": (3, "jingzhe", "Awakening of Insects"),
    "春分": (3, "chunfen", "Spring Equinox"),
    "清明": (4, "qingming", "Clear and Bright"),
    "谷雨": (4, "guyu", "Grain Rain"),
    "立夏": (5, "lixia", "Start of Summer"),
    "小满": (5, "xiaoman", "Grain Buds"),
    "芒种": (6, "mangzhong", "Grain in Ear"),
    "夏至": (6, "xiazhi", "Summer Solstice"),
    "小暑": (7, "xiaoshu", "Minor Heat"),
    "大暑": (7, "dashu", "Major Heat"),
    "立秋": (8, "liqiu", "Start of Autumn"),
    "处暑": (8, "chushu", "End of Heat"),
    "白露": (9, "bailu", "White Dew"),
    "秋分": (9, "qiufen", "Autumn Equinox"),
    "寒露": (10, "hanlu", "Cold Dew"),
    "霜降": (10, "shuangjiang", "Frost's Descent"),
    "立冬": (11, "lidong", "Start of Winter"),
    "小雪": (11, "xiaoxue", "Minor Snow"),
    "大雪": (12, "daxue", "Major Snow"),
    "冬至": (12, "dongzhi", "Winter Solstice"),
}
TERM_TOKEN_RE = re.compile(
    "(" + "|".join(sorted(TERMS, key=len, reverse=True)) + ")")
# 旧历书日期注记（编制说明第 5 条）："1)旧历书中小满时间为 5 月 21 日。"
# ——按注记正文的节气名关联（2027 版式外的脚注标记有跨行/错位，见 1844）
OLD_DATE_NOTE_RE = re.compile(
    r"(\d+)\)\s*旧历书中(.+?)时间为\s*(\d+)\s*月\s*(\d+)\s*日")

WEEKDAY_NUM = {"一": 0, "二": 1, "三": 2, "四": 3,
               "五": 4, "六": 5, "日": 6}          # date.weekday() 口径


def page_text(pdf, first, last):
    out = subprocess.run(["pdftotext", "-layout",
                          "-f", str(first), "-l", str(last), str(pdf), "-"],
                         check=True, capture_output=True, text=True)
    return out.stdout


def parse_pdf(pdf):
    """全 PDF → (days, terms, old_dates, errors, end_year, footnotes)。
    days: date → dict(年月日闰/干支/星期)；terms: (年, 节名) → (月, 日,
    时, 分)；old_dates: (年, 节名) → (旧历书月, 日)。页码 = 1 扉页
    2 说明，3 起每年 3 页（每页 4 个月列）。"""
    days = {}
    terms = {}
    old_dates = {}              # 旧历书日期注记（编制说明第 5 条）
    errors = []
    footnotes = []              # 行内旧历书偏差脚注标记（历史段信息项）
    cur_year = YEAR_FIRST - 1   # 首年 1 月 1 日属前一农历年（1821-01-01 → 1820）
    cur_month = {}              # 列序 → [月号, 闰?]（月名出现时更新）

    for y in range(YEAR_FIRST, YEAR_LAST + 1):
        cur_month = {}          # 列状态逐年重置（1 日月名注记即锚）
        for p in range(3):
            pageno = 3 + (y - YEAR_FIRST) * 3 + p
            text = page_text(pdf, pageno, pageno)
            if f"公元 {y} 年" not in text.replace("———", " "):
                if f"公元{y}年" not in text.replace("———", "").replace(" ", ""):
                    errors.append(f"页 {pageno} 年份头缺失（应 {y}）")
                    continue

            # 旧历书日期注记（按注记正文中的节气名关联，避免跨行标记）
            for nm in OLD_DATE_NOTE_RE.finditer(text):
                zh = nm.group(2).strip()
                if zh not in TERMS:
                    errors.append(f"页 {pageno} 旧历书注记节气名未知：{zh}")
                    continue
                om, od = int(nm.group(3)), int(nm.group(4))
                if not (1 <= om <= 12 and 1 <= od <= 31):
                    errors.append(f"页 {pageno} 旧历书注记日期越界：{zh} "
                                  f"{om}-{od}")
                    continue
                if (y, zh) in old_dates:
                    errors.append(f"页 {pageno} 旧历书注记重复：{y} {zh}")
                    continue
                old_dates[(y, zh)] = (om, od)

            months = [4 * p + i + 1 for i in range(4)]   # 本页 4 列月号
            rows = {}
            for line in text.splitlines():
                if MONTH_HEADER_RE.match(line):
                    continue
                if TERM_TOKEN_RE.search(line):
                    parse_term_line(line, y, terms, errors, pageno,
                                    footnotes)
                    continue
                m = re.match(r"\s*(\d{1,2})\s+(.*)", line)
                if not m:
                    continue
                dom = int(m.group(1))
                if not 1 <= dom <= 31:
                    continue
                # 期望有值的列 = 当月天数 ≥ dom（格雷历天数独立可算）
                want = [mm for mm in months
                        if calendar.monthrange(y, mm)[1] >= dom]
                cells = list(CELL_RE.finditer(m.group(2)))
                if len(cells) != len(want):
                    errors.append(
                        f"页 {pageno} {y}-{months[0]:02d} 月段 第 {dom} 日"
                        f"：解析出 {len(cells)} 格，期望 {len(want)}"
                        f"（行：{line.strip()[:80]}）")
                    continue
                rows[dom] = {mm: c.groups() for mm, c in zip(want, cells)}

            # 列内时序处理：列序 = 公历月序、列内 = 日序（=时间序）——
            # 农历年推进（正月初一）必须按时间序生效，行序（dom 优先）
            # 会把同页后列月初的日子记在农历年推进之前
            for mm in months:
                for dom in range(1, 32):
                    cell = rows.get(dom, {}).get(mm)
                    if cell is None:
                        continue
                    name, dname, gz, wk = cell

                    def month_num(n):
                        leap = n.startswith("闰")
                        core = n[1:] if leap else n
                        return leap, MONTH_NAMES[core.rstrip("月")]

                    if dname == "初一":
                        if name is None:
                            errors.append(f"页 {pageno} {y}-{mm:02d}-{dom:02d}"
                                          f" 农历初一缺月名")
                            continue
                        leap, mno = month_num(name)
                        cur_month[mm] = [mno, leap]
                        if mno == 1 and not leap:
                            cur_year += 1
                    elif dom == 1:
                        # 公历月首行注记 = 列内现行农历月（跨月延续的锚）
                        if name is None:
                            errors.append(f"页 {pageno} {y}-{mm:02d}-01 "
                                          f"月名缺失（行：{line.strip()[:60]}）")
                            continue
                        leap, mno = month_num(name)
                        cur_month[mm] = [mno, leap]
                    elif name is not None:
                        # 非月首/非初一行不应出现月名；出现须与现行月一致
                        lm = month_num(name)
                        st = cur_month.get(mm)
                        if st and lm != tuple(st):
                            errors.append(f"页 {pageno} {y}-{mm:02d}-{dom:02d}"
                                          f" 月名注记 {name} 与列内现行月不一致")
                    st = cur_month.get(mm)
                    if st is None:
                        continue            # 列首月名缺失已报错
                    days[date(y, mm, dom)] = {
                        "y": cur_year, "m": st[0], "leap": st[1],
                        "d": DAY_NAMES[dname], "gz": gz, "wk": wk}
    # 注记必须对应到真实节气，且旧历书日期确与现历日期不同
    for (y, zh), (om, od) in sorted(old_dates.items()):
        if (y, zh) not in terms:
            errors.append(f"旧历书注记无对应节气：{y} {zh}")
            continue
        mo, d_, _, _ = terms[(y, zh)]
        if (om, od) == (mo, d_):
            errors.append(f"旧历书注记与现历日期相同：{y} {zh} {om}-{od}")
    return days, terms, old_dates, errors, cur_year, footnotes


def parse_term_line(line, year, terms, errors, pageno, footnotes):
    """节气行：节名 月 日 时 分 ×4（-layout 列距不等，token 逐个走）。
    节名可带旧历书偏差脚注标记（编制说明第 5 条："夏至1)" / "小雪1"
    两形态）——去除后照常收录，并单独记入 footnotes（信息项）。"""
    toks = line.split()
    i = 0
    while i < len(toks):
        name = re.sub(r"[0-9)）]+$", "", toks[i])
        if name in TERMS:
            nums = toks[i + 1:i + 5]
            if len(nums) != 4 or not all(n.isdigit() for n in nums):
                errors.append(f"页 {pageno} 节气行 token 异常（{toks[i]}…）")
                break
            mo, d, h, mi = map(int, nums)
            terms[(year, name)] = (mo, d, h, mi)
            if name != toks[i]:
                footnotes.append((year, name, toks[i]))
            i += 5
        else:
            i += 1


def decode_table(table, end):
    """与 C 端 backend_convert 同序解码 → {date: (年, 月, 闰, 日)}。

    批次 F2 锚点表：表首年锚点位（bit 18–23）定解码起点（农历 762
    年正月初一，公历 762 年 1–2 月内），逐条月序累加走至 end。"""
    text = table.read_text(encoding="utf-8")
    base = int(re.search(r"#define CAL_LUNAR_TABLE_BASE_YEAR (\d+)",
                         text).group(1))
    body = text.split("cal_lunar_table")[1]
    entries = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", body)]
    e0 = entries[0]
    d = date(base, 1 + ((e0 >> 23) & 1), 1 + ((e0 >> 18) & 0x1F))
    out = {}
    for yi, e in enumerate(entries):
        y = base + yi
        leap_no = e & 0xF
        for m in range(1, 13):
            day = 1
            size = 30 if (e >> (4 + m - 1)) & 1 else 29
            for _ in range(size):
                if d > end:
                    return out
                out[d] = (y, m, False, day)
                d += timedelta(days=1)
                day += 1
            if m == leap_no:
                day = 1
                size = 30 if (e >> 17) & 1 else 29
                for _ in range(size):
                    if d > end:
                        return out
                    out[d] = (y, m, True, day)
                    d += timedelta(days=1)
                    day += 1
    return out


def parse_sx_table(path):
    """寿星节气编译表（solar-term-sx-table.h）→
    {(年, 节名): (月, 日, 时, 分, 秒)}。"""
    text = path.read_text(encoding="utf-8")
    base = int(re.search(r"#define SX_TERM_BASE_YEAR (\d+)", text).group(1))
    years = int(re.search(r"#define SX_TERM_YEARS (\d+)", text).group(1))
    body = text.split("cal_solar_term_sx")[1]
    vals = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", body)]
    if len(vals) != years * 24:
        sys.exit(f"寿星节气编译表条数异常：{len(vals)}（应 {years * 24}）")
    order = list(TERMS)         # 与 gen-solar-terms.py TERMS 同序（小寒→冬至）
    out = {}
    for yi in range(years):
        y = base + yi
        for k, zh in enumerate(order):
            v = vals[yi * 24 + k]
            out[(y, zh)] = (TERMS[zh][0], v & 0x1F, (v >> 5) & 0x1F,
                            (v >> 10) & 0x3F, (v >> 16) & 0x3F)
    return out


def ganzhi_of(dt):
    idx = (dt.toordinal() + JDN_GREG_ORD + DAY_GANZHI_K) % 60
    return STEMS[idx % 10] + BRANCHES[idx % 12]


def main():
    ap = argparse.ArgumentParser(description="CAS 官方日历逐日对拍")
    ap.add_argument("--pdf", type=Path, default=DEFAULT_PDF)
    ap.add_argument("--table", type=Path, default=DEFAULT_TABLE)
    ap.add_argument("--sx", type=Path, default=DEFAULT_SX)
    ap.add_argument("--limit", type=int, default=10,
                    help="每类分歧最多打印条数")
    ap.add_argument("--emit-terms-c", type=Path, default=None,
                    help="生成 CAS 节气内置编译表 solar-term-cas-table.h"
                         "（公历 1821–2027 共 4968 条，分钟级，"
                         "批次 F3）")
    ap.add_argument("--emit-conf", type=Path, default=None,
                    help="生成 CAS 节气 conf（扩展数据源候选）")
    ap.add_argument("--emit-table", type=Path, default=None,
                    help="由提取结果生成 CAS 农历锚点年表 "
                         "lunar-table-cas.h（农历 1821–2027 共 207 条，"
                         "批次 F3 新增传统历法数据源）")
    ap.add_argument("--single-year-json", type=Path, default=None,
                    help="单年 PDF 解析 JSON（tools/parse-cas-single-year.py "
                         "输出）：补 2027 农历结构与 2027 节气"
                         "（单年与多年版式不同，解析彻底分开）")

    def _load_single_year(path):
        if path is None:
            return None
        import json
        return json.loads(path.read_text(encoding="utf-8"))
    args = ap.parse_args()
    single_year = _load_single_year(args.single_year_json)
    if single_year is not None and single_year["year"] != YEAR_LAST + 1:
        sys.exit(f"单年 JSON 年份异常：{single_year['year']}（应 {YEAR_LAST + 1}）")

    print(f"解析 PDF：{args.pdf}", file=sys.stderr)
    days, terms, old_dates, errors, end_year, footnotes = parse_pdf(args.pdf)
    print(f"提取：{len(days)} 日（{YEAR_FIRST}-01-01..{YEAR_LAST}-12-31 应 "
          f"{sum(366 if calendar.isleap(y) else 365 for y in range(YEAR_FIRST, YEAR_LAST + 1))} 日），"
          f"节气 {len(terms)} 个，旧历书日期注记 {len(old_dates)} 处，"
          f"农历年末推进至 {end_year}", file=sys.stderr)
    if old_dates:
        print(f"旧历书日期注记 {len(old_dates)} 处（编制说明第 5 条，"
              f"信息项）：" + "、".join(f"{y}{zh}"
                                       for y, zh in sorted(old_dates)),
              file=sys.stderr)

    fails = 0
    if errors:
        fails += len(errors)
        print(f"\n── 解析错误 {len(errors)} 处（前 {args.limit}）──", file=sys.stderr)
        for e in errors[:args.limit]:
            print("  " + e, file=sys.stderr)

    # ── 星期（解析正确性硬校验） ──────────────────────────────
    bad_wk = [(d, v["wk"]) for d, v in days.items()
              if WEEKDAY_NUM[v["wk"]] != d.weekday()]
    print(f"\n星期校验：{'零分歧 ✓' if not bad_wk else f'{len(bad_wk)} 处分歧'}",
          file=sys.stderr)
    for d, wk in bad_wk[:args.limit]:
        print(f"  {d} PDF={wk} 实际={'一二三四五六日'[d.weekday()]}", file=sys.stderr)
    fails += len(bad_wk)

    # ── 纪日干支（连续纪日，全段硬校验） ─────────────────────
    bad_gz = [(d, v["gz"], ganzhi_of(d)) for d, v in days.items()
              if v["gz"] != ganzhi_of(d)]
    print(f"纪日干支校验（(JDN+49)%60）：{'零分歧 ✓' if not bad_gz else f'{len(bad_gz)} 处分歧'}",
          file=sys.stderr)
    for d, gz, want in bad_gz[:args.limit]:
        print(f"  {d} PDF={gz} 公式={want}", file=sys.stderr)
    fails += len(bad_gz)

    # ── 农历日期 vs 内置年表 ─────────────────────────────────
    table_days = decode_table(args.table, date(YEAR_LAST, 12, 31))
    start = date(YEAR_FIRST, 1, 1)
    modern, historic = [], []
    for d, v in days.items():
        if d < start:
            continue
        t = table_days.get(d)
        if t is None:
            continue
        pdf_t = (v["y"], v["m"], v["leap"], v["d"])
        if pdf_t != t:
            (modern if d.year >= ERA_MODERN else historic).append((d, t, pdf_t))
    print(f"\n农历日期对拍（起点 {start}）：", file=sys.stderr)
    print(f"  现代段 1949–{YEAR_LAST}：{'零分歧 ✓' if not modern else f'{len(modern)} 处分歧'}",
          file=sys.stderr)
    for d, t, p in modern[:args.limit]:
        y, m, lp, dd = p
        print(f"  {d} 表={t[0]}年{t[1]}月{'闰' if t[2] else ''}{t[3]} "
              f"PDF={y}年{m}月{'闰' if lp else ''}{dd}", file=sys.stderr)
    print(f"  历史段 {YEAR_FIRST}–1948（旧历书口径，只量化不判定）：{len(historic)} 处分歧",
          file=sys.stderr)
    hy = sorted({d.year for d, _, _ in historic})
    if hy:
        print(f"    涉及公历年 {len(hy)} 个：{hy[0]}–{hy[-1]}"
              f"（{', '.join(map(str, hy[:12]))}{'…' if len(hy) > 12 else ''}）",
              file=sys.stderr)
    for d, t, p in historic[:args.limit]:
        y, m, lp, dd = p
        print(f"    {d} 表={t[0]}年{t[1]}月{'闰' if t[2] else ''}{t[3]} "
              f"PDF={y}年{m}月{'闰' if lp else ''}{dd}", file=sys.stderr)
    fails += len(modern)

    # ── 节气 vs 寿星节气编译表 ───────────────────────────────
    # PDF 分钟 = 四舍五入（实测全部分歧样例寿星秒值 ≥30）；寿星时刻按
    # 秒四舍五入到分钟后再比，跨 0 点进位单列（警告不判失败）
    sx = parse_sx_table(args.sx) if args.sx.exists() else {}
    all_terms = dict(terms)
    if single_year is not None:
        for t in single_year["terms"]:
            key = (single_year["year"], t["name"])
            if key in all_terms:
                sys.exit(f"单年节气与主 PDF 重复：{key}")
            all_terms[key] = (t["month"], t["day"], t["hour"], t["minute"])
    date_diff, min_diff, carry_diff, missing = [], [], [], []
    for (y, zh), (mo, d_, h, mi) in sorted(all_terms.items()):
        ref = sx.get((y, zh))
        if ref is None:
            missing.append((y, zh))
            continue
        sm, sd, sh, smi, ssec = ref
        total = sh * 60 + smi + (1 if (ssec or 0) >= 30 else 0)
        exp_d = date(y, sm, sd)
        if total >= 1440:
            exp_d += timedelta(days=1)
            eh, emi = 0, 0
        else:
            eh, emi = divmod(total, 60)
        pdf_t = (mo, d_, h, mi)
        exp_t = (exp_d.month, exp_d.day, eh, emi)
        # 分钟残差容差 1 分：PDF 与寿星对同一时刻的秒级模型差落在
        # 半分钟界附近时（秒=29/30），分钟值可差 1——信息项不判失败
        drift = abs((h * 60 + mi)
                    - (sh * 60 + smi + (1 if (ssec or 0) >= 30 else 0)))
        if pdf_t == exp_t:
            if (sm, sd) != (exp_d.month, exp_d.day):
                carry_diff.append((y, zh, pdf_t, ref))
        elif (mo, d_) == (exp_d.month, exp_d.day) and drift <= 1:
            min_diff.append((y, zh, pdf_t, ref))
        else:
            date_diff.append((y, zh, pdf_t, ref))
    print(f"\n节气对拍 vs 寿星节气编译表（{len(all_terms)} 个，PDF=分钟四舍五入口径）：",
          file=sys.stderr)
    print(f"  实质分歧：{'零 ✓' if not date_diff else len(date_diff)}；"
          f"半分钟界残差（≤1 分，信息项）：{len(min_diff)}；"
          f"跨 0 点进位：{len(carry_diff)}；"
          f"寿星缺失：{len(missing)}", file=sys.stderr)
    for y, zh, p, ref in date_diff[:args.limit]:
        print(f"  ✗ {y} {zh} PDF={p} 寿星={ref[:4]}(秒={ref[4]})", file=sys.stderr)
    for y, zh, p, ref in min_diff[:args.limit]:
        print(f"  · {y} {zh} PDF={p} 寿星={ref[:4]}(秒={ref[4]})", file=sys.stderr)
    for y, zh, p, ref in carry_diff[:args.limit]:
        print(f"  · {y} {zh} 跨 0 点进位 PDF={p} 寿星={ref[:4]}(秒={ref[4]})",
              file=sys.stderr)
    fails += len(date_diff)

    # ── 结论 ────────────────────────────────────────────────
    if fails:
        print(f"\n结论：{fails} 项失败（现代段农历/干支/星期/节气日期中存在分歧）",
              file=sys.stderr)
        sys.exit(1)
    print(f"\n结论：对拍通过——星期/纪日干支全段零分歧；现代段（1949–{YEAR_LAST}）"
          f"农历日期零分歧（历史段 {len(historic)} 处为旧历书口径差异）；"
          f"节气与寿星分钟级一致（仅分钟差 {len(min_diff)} 处为进位口径）",
          file=sys.stderr)

    if args.emit_terms_c:
        emit_terms_c(args.emit_terms_c, terms, single_year, old_dates)
    if args.emit_table:
        emit_table(args.emit_table, days, args.table, single_year)
    if args.emit_conf:
        emit_conf(args.emit_conf, terms, single_year)


def emit_table(path, days, shouxing_table_path, single_year):
    """CAS 逐日农历 → 锚点年表（与内置农历同格式，每 guint32：
    闰月 4b + 各月大小位 + 闰月大小 1b + 正月初一锚点 6b）。

    覆盖 = 农历 1821–2027 年共 207 条（公历 1821-02-03 正月初一起，
    至 2028-01-25 农历 2027 腊月末）。1821-01-01..02-02 属农历 1820
    年末段（CAS 无其正月锚点）不入表，运行时优雅降级。末端扩展
    （--single-year-json，单年 2027 日历 PDF 解析）：农历 2026 腊月
    （大小 + 春节回推）与农历 2027 全年（月大小 + 正月初一锚点）。
    断言：结构 1..12 + 闰随基础月、锚点链自洽（anchor[N+1]−anchor[N]
    = 年长）、逐日往返与提取一致（提取段内）、对寿星年表（tyme4py
    基底）1821–2027 段全等（CAS 对拍零分歧的独立复核）。"""
    # 月游走：按 (农历年, 月号, 闰) 分组连续日期段
    runs = []                           # [农历年, 月号, 闰, 起date, 天数]
    for d in sorted(days):
        v = days[d]
        key = (v["y"], v["m"], v["leap"])
        if runs and (runs[-1][0], runs[-1][1], runs[-1][2]) == key                 and (d - runs[-1][3]).days == runs[-1][4]:
            runs[-1][4] += 1
        else:
            runs.append([v["y"], v["m"], v["leap"], d, 1])
    years = {}
    for y, mno, lp, start, size in runs:
        if y < YEAR_FIRST:
            continue                    # 农历 1820 年末段不入表
        years.setdefault(y, []).append((mno, lp, size, start))
    # 末端扩展（单年 JSON）：农历 prev_year 腊月 + 农历 sy_year 全年
    if single_year is None:
        sys.exit("--emit-table 需要 --single-year-json（单年 PDF 解析结果，"
                 "补末端农历年结构）")
    sy_sizes = {(m["lunar_year"], m["month"]): m["big"] for m in
                single_year["lunar_months"]}
    sy_year = int(single_year["year"])
    prev_year = sy_year - 1
    sy_spring = single_year["spring_festival"]        # sy_year 正月初一
    spring_date = date(int(sy_spring[:4]), int(sy_spring[5:7]),
                       int(sy_spring[8:10]))
    # prev_year 腊月：大小自单年月眉（"十二月小"），月首 = 春节回推
    if (prev_year, 12) not in sy_sizes:
        sys.exit(f"单年 JSON 缺农历 {prev_year} 十二月大小")
    dec_size = 30 if sy_sizes[(prev_year, 12)] else 29
    dec_start = spring_date - timedelta(days=dec_size)
    if prev_year not in years:
        sys.exit(f"提取段缺农历 {prev_year} 年")
    # 提取段末月被数据端截断（prev_year 十一月：数据止 YEAR_LAST-12-31）
    # → 真值 = 腊月初一 − 该月月初（回推），并断言 29/30
    last_run = years[prev_year][-1]
    run_end = last_run[3] + timedelta(days=last_run[2] - 1)
    if run_end == date(YEAR_LAST, 12, 31) and last_run[3].month == 12:
        true_size = (dec_start - last_run[3]).days
        if true_size not in (29, 30):
            sys.exit(f"截断月回推异常：农历 {prev_year} "
                     f"{last_run[1]} 月真值 {true_size} 天")
        years[prev_year][-1] = (last_run[0], last_run[1], true_size,
                                last_run[3])
    years[prev_year].append((12, False, dec_size, dec_start))
    # sy_year 全年（正月起 12 个月，锚点 = 春节）
    months_sy = []
    cur = spring_date
    for mno in range(1, 13):
        if (sy_year, mno) not in sy_sizes:
            sys.exit(f"单年 JSON 缺农历 {sy_year} {mno} 月大小")
        size = 30 if sy_sizes[(sy_year, mno)] else 29
        months_sy.append((mno, False, size, cur))
        cur = cur + timedelta(days=size)
    years[sy_year] = months_sy
    table_last = sy_year
    missing = [y for y in range(YEAR_FIRST, table_last + 1) if y not in years]
    if missing:
        sys.exit(f"农历年覆盖缺失：{missing}")

    entries = []
    for y in sorted(years):
        if y > table_last:
            continue
        ms = sorted(years[y], key=lambda x: x[3])
        non_leap = [mn for mn, lp, _, _ in ms if not lp]
        if non_leap != list(range(1, 13)):
            sys.exit(f"{y} 年月号异常：{non_leap}")
        leaps = [mn for mn, lp, _, _ in ms if lp]
        if len(leaps) > 1:
            sys.exit(f"{y} 年闰月多于一个：{leaps}")
        for mno in leaps:
            i = next(i for i, (mn, lp, _, _) in enumerate(ms) if lp and mn == mno)
            if i == 0 or ms[i - 1][0] != mno or ms[i - 1][1]:
                sys.exit(f"{y} 年闰{mno}月未紧随其基础月")
        total = sum(sz for _, _, sz, _ in ms)
        if total < 351 or total > 387:
            sys.exit(f"{y} 年总天数异常：{total}")
        anchor = next(st for mn, lp, sz, st in ms if mn == 1 and not lp)
        ay, am, ad = anchor.year, anchor.month, anchor.day
        if ay != y or not ((am == 1 and 21 <= ad <= 31)
                           or (am == 2 and 1 <= ad <= 21)):
            sys.exit(f"{y} 年锚点异常：{ay}-{am:02d}-{ad:02d}（应同年 1/21–2/21）")
        e = 0
        leap_no = 0
        for mno, lp, size, _ in ms:
            if lp:
                leap_no = mno
                if size == 30:
                    e |= 1 << 17
            else:
                if size == 30:
                    e |= 1 << (4 + mno - 1)
        e |= leap_no
        e |= (((am - 1) << 5) | (ad - 1)) << 18
        entries.append((y, e))
    # 锚点链自洽
    idx = {y: i for i, (y, _) in enumerate(entries)}
    for y, e in entries[:-1]:
        total = sum(sz for _, _, sz, _ in years[y])
        nxt = entries[idx[y] + 1][1]
        am, ad = 1 + ((e >> 23) & 1), 1 + ((e >> 18) & 0x1F)
        am2, ad2 = 1 + ((nxt >> 23) & 1), 1 + ((nxt >> 18) & 0x1F)
        gap = (date(y + 1, am2, ad2) - date(y, am, ad)).days
        if gap != total:
            sys.exit(f"{y}→{y+1} 锚点链断裂：差 {gap} ≠ 年长 {total}")
    # 逐日往返：解码表 vs 提取数据（正月初一(1821) 起）
    dec = {}
    for y, e in entries:
        am, ad = 1 + ((e >> 23) & 1), 1 + ((e >> 18) & 0x1F)
        d = date(y, am, ad)
        leap_no = e & 0xF
        for m in range(1, 13):
            size = 30 if (e >> (4 + m - 1)) & 1 else 29
            for dom in range(1, size + 1):
                dec[d] = (y, m, False, dom)
                d += timedelta(days=1)
            if m == leap_no:
                size = 30 if (e >> 17) & 1 else 29
                for dom in range(1, size + 1):
                    dec[d] = (y, m, True, dom)
                    d += timedelta(days=1)
    first = date(YEAR_FIRST, 1 + ((entries[0][1] >> 23) & 1),
                 1 + ((entries[0][1] >> 18) & 0x1F))
    bad = [d for d in dec
           if days.get(d) and (days[d]["y"], days[d]["m"], days[d]["leap"],
                               days[d]["d"]) != dec[d]]
    # 提取段（1821-01-01..2026-12-31）内的天数必须全被表覆盖
    not_covered = [d for d in days if d >= first and d not in dec]
    if bad or not_covered:
        sys.exit(f"往返失败：{len(bad)} 处不一致 / 提取段未覆盖 "
                 f"{len(not_covered)} 天")
    overlap = sum(1 for d in dec if d in days)
    print(f"往返校验：提取段 {overlap} 天一致"
          f"（自 {first}）；表延段 {len(dec) - overlap}"
          f" 天（{prev_year} 腊月 + {sy_year}，单年 JSON 补充）",
          file=sys.stderr)
    # 对寿星年表全等（1821–2027 段；CAS 对拍零分歧的独立复核）
    sx = shouxing_table_path.read_text(encoding="utf-8")
    sx_base = int(re.search(r"#define CAL_LUNAR_TABLE_BASE_YEAR (\d+)",
                            sx).group(1))
    sx_entries = [int(x, 16) for x in
                  re.findall(r"0x[0-9A-Fa-f]+",
                             sx.split("cal_lunar_table")[1])]
    diff = [y for y, e in entries
            if sx_entries[y - sx_base] != e]
    if diff:
        sys.exit(f"对寿星年表不等值：{diff[:5]}")
    print(f"对寿星年表等值：{entries[0][0]}–{entries[-1][0]} 全段 "
          f"{len(entries)} 条一致（CAS 对拍零分歧复核）", file=sys.stderr)

    def entry_total_days(e):
        total = 0
        leap_no = e & 0xF
        for m in range(1, 13):
            total += 30 if (e >> (4 + m - 1)) & 1 else 29
            if m == leap_no:
                total += 30 if (e >> 17) & 1 else 29
        return total

    last_y, last_e = entries[-1]
    last_anchor = date(last_y, 1 + ((last_e >> 23) & 1),
                       1 + ((last_e >> 18) & 0x1F))
    last_end = last_anchor + timedelta(days=entry_total_days(last_e) - 1)

    with open(path, "w", encoding="utf-8") as f:
        f.write("#ifndef __CAL_LUNAR_TABLE_CAS_H__\n")
        f.write("#define __CAL_LUNAR_TABLE_CAS_H__\n")
        f.write(f"/* CAS 官方农历锚点年表（农历 {entries[0][0]}–{last_y}，"
                f"{len(entries)} 条）——批次 F3\n")
        f.write(" * 新增传统历法数据源（2026-11-30 用户定夺）：数据 = 紫金山\n")
        f.write(" * 天文台《1821—2026年日历》逐日提取 + 单年《2027日历》\n")
        f.write(" * 月眉/春节（tools/check-lunar-table-cas.py --emit-table\n")
        f.write(" * --single-year-json，纯官方数据零算法）。覆盖公历\n")
        f.write(f" * {first.isoformat()}（正月初一）..{last_end.isoformat()}"
                f"（农历 {last_y} 腊月末）；\n")
        f.write(f" * {YEAR_FIRST}-01-01..{(first - timedelta(days=1)).isoformat()}"
                f" 属农历 {YEAR_FIRST - 1} 年末段（CAS 无其\n")
        f.write(" * 正月锚点）不入表，运行时优雅降级。\n")
        f.write(f" * 对寿星年表（tyme4py）{entries[0][0]}–{last_y} 段全等"
                "（对拍零分歧复核）。\n")
        f.write(" * 位布局与内置农历锚点年表一致（见 lunar-table.h）。\n")
        f.write(" * 本文件为生成产物，请勿手工修改。\n")
        f.write(" */\n")
        f.write(f"#define CAL_LUNAR_TABLE_CAS_BASE_YEAR {YEAR_FIRST}\n")
        f.write(f"#define CAL_LUNAR_TABLE_CAS_YEARS {len(entries)}\n")
        f.write("static const guint32 cal_lunar_table_cas["
                "CAL_LUNAR_TABLE_CAS_YEARS] =\n")
        f.write("{\n")
        for i, (_, e) in enumerate(entries):
            sep = "    " if (i + 1) % 8 == 0 or i + 1 == len(entries) else ""
            f.write(f"    0x{e:08X},{sep}")
            if (i + 1) % 8 == 0:
                f.write("\n")
        f.write("\n};\n")
        f.write("#endif /* !__CAL_LUNAR_TABLE_CAS_H__ */\n")
    print(f"共 {len(entries)} 条（农历 {YEAR_FIRST}–{table_last}）",
          file=sys.stderr)


def emit_terms_c(path, terms, single_year=None, old_dates=None):
    """CAS 节气 → 内置编译表（与寿星节气表同格式）。

    每节气 1 个 guint32：bit 0-4 日、5-9 时、10-15 分、16-21 秒（CAS
    分钟级，秒 = 0）；bit 22-25 旧历书月（0 = 无注记）、bit 26-30
    旧历书日、bit 31 保留（旧历书日期来自编制说明第 5 条脚注，仅
    CAS 节气有）。月 = 各节气固定公历月（生成期断言）。节气序 =
    小寒→冬至（与 festival-data.c 名表同序），表索引 =
    (公历年 − 1821) × 24 + 节气序。"""
    merged = dict(terms)
    if single_year is not None:
        sy = single_year
        for t in sy["terms"]:
            key = (sy["year"], t["name"])
            merged[key] = (t["month"], t["day"], t["hour"], t["minute"])
    terms = merged
    old_dates = old_dates or {}
    zh_slug = {"小寒": "xiaohan", "大寒": "dahan", "立春": "lichun",
               "雨水": "yushui", "惊蛰": "jingzhe", "春分": "chunfen",
               "清明": "qingming", "谷雨": "guyu", "立夏": "lixia",
               "小满": "xiaoman", "芒种": "mangzhong", "夏至": "xiazhi",
               "小暑": "xiaoshu", "大暑": "dashu", "立秋": "liqiu",
               "处暑": "chushu", "白露": "bailu", "秋分": "qiufen",
               "寒露": "hanlu", "霜降": "shuangjiang", "立冬": "lidong",
               "小雪": "xiaoxue", "大雪": "daxue", "冬至": "dongzhi"}
    order = ["小寒", "大寒", "立春", "雨水", "惊蛰", "春分", "清明",
             "谷雨", "立夏", "小满", "芒种", "夏至", "小暑", "大暑",
             "立秋", "处暑", "白露", "秋分", "寒露", "霜降", "立冬",
             "小雪", "大雪", "冬至"]
    std_month = {"小寒": 1, "大寒": 1, "立春": 2, "雨水": 2, "惊蛰": 3,
                 "春分": 3, "清明": 4, "谷雨": 4, "立夏": 5, "小满": 5,
                 "芒种": 6, "夏至": 6, "小暑": 7, "大暑": 7, "立秋": 8,
                 "处暑": 8, "白露": 9, "秋分": 9, "寒露": 10, "霜降": 10,
                 "立冬": 11, "小雪": 11, "大雪": 12, "冬至": 12}
    first = YEAR_FIRST
    last = max(y for y, _ in terms)
    years = list(range(first, last + 1))
    lines = []
    a = lines.append
    a("#ifndef __SOLAR_TERM_CAS_TABLE_H__")
    a("#define __SOLAR_TERM_CAS_TABLE_H__")
    a(f"/* 中国节气内置编译表（公历 {first}–{last} 完整覆盖，共 "
      f"{len(years) * 24} 条）——")
    a(" * 批次 F3（2026-11-30 用户定夺：节气源改内置编译表，conf 文件")
    a(" * 归零）。数据 = 紫金山天文台《1821—2026年日历》逐节气提取 +")
    a(" * 单年《2027日历》（tools/check-lunar-table-cas.py，纯官方数据）。")
    a(" *")
    a(" * 每节气 1 个 guint32：bit 0-4 日、bit 5-9 时、bit 10-15 分；")
    a(" * bit 16-21 秒 = 0（CAS 分钟级，显示 HH:MM）；bit 22-25 旧历书")
    a(" * 月（0 = 无注记，编制说明第 5 条脚注）、bit 26-30 旧历书日、")
    a(" * bit 31 保留。月 = 各节气固定公历月。节气序 = 小寒→冬至（与")
    a(" * festival-data.c 名表同序），表索引 =")
    a(f" * (公历年 − {first}) × 24 + 节气序。本文件为生成产物，请勿手工修改。")
    a(" */")
    a(f"#define CAS_TERM_BASE_YEAR {first}")
    a(f"#define CAS_TERM_YEARS {len(years)}")
    a("static const guint32 cal_solar_term_cas[CAS_TERM_YEARS * 24] =")
    a("{")
    n = 0
    old_n = 0
    for y in years:
        a(f"    /* == {y} 年 == */")
        for zh in order:
            mo, d, h, mi = terms[(y, zh)]
            if mo != std_month[zh]:
                sys.exit(f"{y} {zh} 月份异常：{mo}（固定月应 {std_month[zh]}）")
            v = (d & 0x1F) | ((h & 0x1F) << 5) | ((mi & 0x3F) << 10)
            note = ""
            if (y, zh) in old_dates:
                om, od = old_dates[(y, zh)]
                if not (1 <= om <= 12 and 1 <= od <= 31):
                    sys.exit(f"{y} {zh} 旧历书日期越界：{om}-{od}")
                v |= ((om & 0xF) << 22) | ((od & 0x1F) << 26)
                old_n += 1
                note = f"；旧历书 {om:02d}-{od:02d}"
            a(f"    0x{v:08X}, /* {zh} {mo:02d}-{d:02d} {h:02d}:{mi:02d}"
              f"{note} */")
            n += 1
    a("};")
    a("#endif /* !__SOLAR_TERM_CAS_TABLE_H__ */")
    NL = chr(10)
    path.write_text(NL.join(lines) + NL, encoding="utf-8")
    print(f"共 {n} 条（{first}–{last} × 24，分钟级；含旧历书日期注记 "
          f"{old_n} 条）", file=sys.stderr)


def emit_conf(path, terms, single_year=None):
    zh_name = {"cas": "中国节气", "en": "Chinese Solar Terms"}
    if single_year is not None:
        # 单年 JSON 节气并入（2026 年，分钟级；与 tyme SX conf 对拍 ±35s）
        sy = single_year
        added = 0
        for t in sy["terms"]:
            key = (sy["year"], t["name"])
            if key in terms:
                sys.exit(f"单年节气与主 PDF 重复：{key}")
            terms[key] = (t["month"], t["day"], t["hour"], t["minute"])
            added += 1
        print(f"单年节气并入：{added} 条（{sy['year']} 年）", file=sys.stderr)
        range_note = (f"{YEAR_FIRST}–{sy['year']}（官方日历 1821—2026 合集 + 单年 "
                      f"{sy['year']} 日历；两版式解析彻底分开："
                      "tools/check-lunar-table-cas.py / "
                      "tools/parse-cas-single-year.py）")
    else:
        range_note = f"{YEAR_FIRST}–{YEAR_LAST}（官方日历覆盖段）"
    lines = [
        "# 中国二十四节气（紫金山天文台 CAS 官方日历）— 公历固定条目（含交节时刻）",
        "# 数据来源：中国科学院紫金山天文台《1821—2026 年日历》",
        "#   （data-extra/docs/cas/1821-2026日历.pdf；国标《农历的编算和颁行》",
        "#   同源编算机构，北京时间，分钟级，现代历书模型推算）",
        "# 生成：/tmp/solar-venv/bin/python tools/check-lunar-table-cas.py \\",
        "#     --emit-conf data-extra/festivals/chinese-solar-term-cas.conf",
        f"# 范围：{range_note}。本文件为生成产物，请勿手工修改。",
        "# 时刻到分钟（无 second 键 → 显示 HH:MM）",
        "# 条目 id = <slug>-<year>-<MMDD>",
        "",
        "[general]",
        "id = chinese-solar-term-cas",
        f"name = {zh_name['en']}",
        f"name[zh_CN] = {zh_name['cas']}",
        "",
    ]
    n = 0
    for (y, zh), (mo, d_, h, mi) in sorted(terms.items()):
        slug, en = TERMS[zh][1], TERMS[zh][2]
        lines.append(f"[item/{slug}-{y}-{mo:02d}{d_:02d}]")
        lines.append(f"name = {en}")
        lines.append(f"name[zh_CN] = {zh}")
        lines.append("type = gregorian")
        lines.append(f"year = {y}")
        lines.append(f"month = {mo}")
        lines.append(f"day = {d_}")
        lines.append(f"hour = {h}")
        lines.append(f"minute = {mi}")
        lines.append("")
        n += 1
    path.write_text("\n".join(lines), encoding="utf-8")
    print(f"CAS 节气 conf：{n} 条 → {path}", file=sys.stderr)


if __name__ == "__main__":
    main()
