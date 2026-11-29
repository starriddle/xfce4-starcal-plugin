# SPDX-License-Identifier: GPL-2.0-or-later
#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# 单年 CAS 日历 PDF 解析器（批次 F3 新增；与多年合集 PDF 的解析器
# tools/check-lunar-table-cas.py 彻底分开——版式完全不同：单年 = 月历
# 网格（pdftotext -layout 两月/页，全角数字、中文数字年份、农历跨年
# 月眉碎片），多年 = 每年 3 页 4 月列；两者互不复用）。
#
# 输入：单年日历 PDF（如 data-extra/docs/cas/2026日历.pdf，含次年
# 一二月的延伸网格）。
# 输出（JSON）：
#   year          = PDF 公历年
#   terms         = 该年 24 节气 [{name, month, day, hour, minute}]
#                   （次年头两个月块内的节气按块年归属过滤）
#   lunar_months  = 农历月大小 [{lunar_year, month, big}]
#                   （月名：正=1..十二=12；农历年按干支年名推 Gregorian）
#   spring_festival = 正月初一公历日期 "YYYY-MM-DD"（网格"正月"单元格）
#   spring_festival_next = 次年正月初一（次年二月网格"正月"单元格，
#                   供次年农历月首推算；缺席为 null）
#
# 用法（依赖 poppler-utils 的 pdftotext -layout；无第三方 Python 库）：
#   /tmp/solar-venv/bin/python tools/parse-cas-single-year.py \
#     --pdf data-extra/docs/cas/2026日历.pdf --year 2026 \
#     --out /tmp/cas-2026.json

import argparse
import json
import re
import subprocess
import sys

FW = str.maketrans("０１２３４５６７８９", "0123456789")

# 节气固定公历月（小寒=1..冬至=12，与月份一一对应）
TERM_STD_MONTH = {
    "小寒": 1, "大寒": 1, "立春": 2, "雨水": 2, "惊蛰": 3, "春分": 3,
    "清明": 4, "谷雨": 4, "立夏": 5, "小满": 5, "芒种": 6, "夏至": 6,
    "小暑": 7, "大暑": 7, "立秋": 8, "处暑": 8, "白露": 9, "秋分": 9,
    "寒露": 10, "霜降": 10, "立冬": 11, "小雪": 11, "大雪": 12, "冬至": 12,
}

GREG_MONTH_CN = {"一": 1, "二": 2, "三": 3, "四": 4, "五": 5, "六": 6,
                 "七": 7, "八": 8, "九": 9, "十": 10, "十一": 11, "十二": 12}
LUNAR_MONTH_CN = {"正": 1, "二": 2, "三": 3, "四": 4, "五": 5, "六": 6,
                  "七": 7, "八": 8, "九": 9, "十": 10, "十一": 11, "十二": 12}
STEMS = "甲乙丙丁戊己庚辛壬癸"
BRANCHES = "子丑寅卯辰巳午未申酉戌亥"

BLOCK_RE = re.compile(r"(二○[○〇二一二三四五六七八九十]+)年(一|二|三|四|五|六|七|八|九|十|十一|十二)月(大|平|小)")
YEAR_CN = {"○": "0", "〇": "0", "一": "1", "二": "2", "三": "3", "四": "4",
           "五": "5", "六": "6", "七": "7", "八": "8", "九": "9"}
TERM_RE = re.compile(r"【\s*(\S+)\s*】\s*(\d+)\s*日\s*(\d+)\s*时\s*(\d+)\s*分")
LUNAR_SIZE_RE = re.compile(r"(正|二|三|四|五|六|七|八|九|十|十一|十二)\s*月\s*(大|平|小)")
LUNAR_YEAR_RE = re.compile(
    r"农历\s*([甲乙丙丁戊己庚辛壬癸][子丑寅卯辰巳午未申酉戌亥])\s*年?")
SPRING_CELL_RE = re.compile(r"(\d{1,2})\s*正月")


def gan_zhi_year(gz, pdf_year):
    """干支年名 → 邻近 pdf_year 的公历年（(年−4) mod 60 = 序）。"""
    stem, branch = gz[0], gz[1:]
    si, bi = STEMS.index(stem), BRANCHES.index(branch)
    n = next(k for k in range(60) if k % 10 == si and k % 12 == bi)
    for cand in range(pdf_year - 2, pdf_year + 3):
        if (cand - 4) % 60 == n:
            return cand
    sys.exit(f"干支年名无法定位：{gz}（pdf_year={pdf_year}）")


def parse(pdf, year):
    text = subprocess.run(["pdftotext", "-layout", str(pdf), "-"],
                          capture_output=True, text=True, check=True).stdout
    lines = [l.translate(FW) for l in text.splitlines()]

    terms = []
    lunar_months = []
    spring = None
    spring_next = None
    cur_gy = None         # 当前块公历年
    cur_gm = None         # 当前块公历月
    cur_lunar_year = None  # 当前块农历年（月眉年名，Gregorian）

    for l in lines:
        bm = BLOCK_RE.search(l)
        if bm:
            ycn = "".join(YEAR_CN.get(c, c) for c in bm.group(1))
            cur_gy = int(ycn)
            cur_gm = GREG_MONTH_CN[bm.group(2)]
            cur_lunar_year = None
            # 不 continue——块标记行可同含农历月眉（layout 同行排版）

        # 节气行（仅本年块内；次年块内的条目按块年排除）
        for m in TERM_RE.finditer(l):
            nm = m.group(1)
            if nm not in TERM_STD_MONTH:
                sys.exit(f"未知节气名：{nm}")
            month = TERM_STD_MONTH[nm]
            if cur_gy == year:
                terms.append({"name": nm, "month": month, "day": int(m.group(2)),
                              "hour": int(m.group(3)), "minute": int(m.group(4))})

        # 农历月眉：年名 / (月名, 大小) 碎片（跨行排版；日历单元格行
        # 有公历日前缀，排除——月眉碎片行无前导数字）
        if not re.match(r"\s*\d", l):
            ym = re.search(r"农历\s*([甲乙丙丁戊己庚辛壬癸][子丑寅卯辰巳午未申酉戌亥])", l) \
                or re.search(r"([甲乙丙丁戊己庚辛壬癸][子丑寅卯辰巳午未申酉戌亥])年", l)
            if ym:
                cur_lunar_year = gan_zhi_year(ym.group(1), year)
            if cur_lunar_year is not None:
                for m in LUNAR_SIZE_RE.finditer(l):
                    lunar_months.append({"lunar_year": cur_lunar_year,
                                         "month": LUNAR_MONTH_CN[m.group(1)],
                                         "big": m.group(2) == "大"})

        # 春节单元格（正月注记 = 农历正月初一；仅本年块）
        sm = SPRING_CELL_RE.search(l)
        if sm and cur_gy == year and cur_gm == 2 and spring is None:
            spring = f"{year}-02-{int(sm.group(1)):02d}"  # 春节恒在 2 月
        if sm and cur_gy == year + 1 and cur_gm == 2 and spring_next is None:
            spring_next = f"{year + 1}-02-{int(sm.group(1)):02d}"

    # 节气 24 条核验（每节气恰一条、月 = 固定月）
    seen = {}
    for t in terms:
        if t["name"] in seen:
            sys.exit(f"节气重复：{t['name']}")
        seen[t["name"]] = t
    if sorted(seen) != sorted(TERM_STD_MONTH):
        sys.exit(f"节气缺失：{sorted(set(TERM_STD_MONTH) - set(seen))}")
    for t in terms:
        if t["month"] != TERM_STD_MONTH[t["name"]]:
            sys.exit(f"节气月份异常：{t}")

    # 农历月去重（同 (年, 月) 重复 = 月眉碎片重扫）
    uniq = {}
    for m in lunar_months:
        uniq[(m["lunar_year"], m["month"])] = m
    lunar_months = sorted(uniq.values(), key=lambda x: (x["lunar_year"], x["month"]))

    if spring is None:
        sys.exit("春节（正月单元格）未找到")
    return {"year": year, "terms": terms, "lunar_months": lunar_months,
            "spring_festival": spring, "spring_festival_next": spring_next}


def main():
    ap = argparse.ArgumentParser(description="单年 CAS 日历 PDF 解析（月历网格版式）")
    ap.add_argument("--pdf", required=True, type=str)
    ap.add_argument("--year", required=True, type=int)
    ap.add_argument("--out", default=None, help="JSON 输出路径（缺省 stdout）")
    args = ap.parse_args()

    data = parse(args.pdf, args.year)
    print(f"节气 {len(data['terms'])} 条；农历月 {len(data['lunar_months'])} 个；"
          f"春节 {data['spring_festival']}"
          f"（次年 {data['spring_festival_next'] or '—'}）", file=sys.stderr)
    payload = json.dumps(data, ensure_ascii=False, indent=1)
    if args.out:
        open(args.out, "w", encoding="utf-8").write(payload)
    else:
        print(payload)


if __name__ == "__main__":
    main()
