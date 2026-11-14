# 人工验证清单（阶段 8：集中人工验证）

> **状态（2026-11-14）：清单建立，待用户执行。** 本清单收拢阶段 4 暂缓
> 项与阶段 6 移入项（2026-11-09 两度暂缓、2026-11-14 随阶段 7 收口移入
> 阶段 8）；范围重定见下节。全部通过后冻结归档。

> 流程与跟踪规则沿用 stage3–7：通过 → 打勾 `[x]`；未通过保持 `[ ]`
> 并在修复批次承接（注明承接自哪一项）；因设计调整消失的项不打勾，
> 标注"已随 XX 调整移除"。

## 范围重定说明（2026-11-14 开工，详见 plan.md 阶段 8）

1. **T-4（阶段 6）"ICU 卸载/重装"前提失效**：阶段 7 批次 G 已将 ICU
   整体移除（无 ICU 可卸载/重装，缺失备注机制废止）。重定为**存量
   `icu:*` 旧配置回退内置**验证——backend_by_id 的未知 id 回退 +
   g_warning 路径是批次 G 实现、却无专项验收项的唯一残留面（见 B-1）。
2. **T-12（阶段 6）"阶段 1–5 回归"期望值换源**：阶段 7 批次 F 起内置
   农历数据源自寿星（官方），ICU 数据不再存在于任何路径。回归锚点
   一律用寿星官方事实（**2027 春节 = 02-06**，非 ICU 的 02-07；见 B-2）。
3. **B-5（阶段 4）"关闭弹窗时钟即停"**：开工结构性审查判定结构性认可
   不成立 → **2026-11-14 用户定夺修复**（方案 2：各自 tick、显隐销毁
   联动）——修复批次 W + W2（recenter 自旋，回验暴露的既有缺陷）
   均已实施并**全部回验通过（2026-11-14），本项关闭**（记录见 A-1）。

## 验收前基线（2026-11-14 开工核对；修复批次 W 后更新）

- meson test **5/5 全绿**（solar-terms / popup-ui / lunar-runtime 等；
  popup-ui 含 W 新增 set_active 往返用例）。
- 安装新鲜度：build `libcalendar.so` 与
  `~/.local/lib/x86_64-linux-gnu/xfce4/panel/plugins/libcalendar.so`
  md5 一致（`830aeb445f8812e9074582f5d686dec1`，修复批次 W 后重装
  核对）——可直接 `xfce4-panel -r` 重载开测。
  **手测全程注意**：任何重新 `meson install` 后必须重核两侧 md5
  （阶段 7 新鲜度坑），再 `xfce4-panel -r` 重载。
- `xfce4-panel -r` 间隔 ≥60s（60s 内多次重启会误报"崩溃循环"提示）。
- `<base>` = 实例前缀 `/plugins/plugin-N`。查找本实例 N：
  `xfconf-query -c xfce4-panel -l -v | grep -E "plugin-[0-9]+/(format|popup-layout)"`
  ——含 popup-layout 的那个 `/plugins/plugin-N` 即本实例（多实例时可
  改一个设置再比对哪条变化）。

## 批次 A 阶段 4 暂缓项（B-5 + xfconf-query 手工项）

### A-1 B-5 关闭弹窗时钟即停（承接 stage4 B-5；**处置定夺 2026-11-14：
修复——修复批次 W（时钟显隐生灭）+ W2（recenter 自旋消除），全部
回验通过，本项关闭**）

结构性审查结论（2026-11-14 开工，已核 `plugin.c`/`panel-button.c`/
`calendar-window.c`/`worldclock-module.c`）：

- 构造期仅建 window 结构；模块面板在**首次点开弹窗时才构建** →
  未打开过弹窗 = 零秒级 tick 成立。
- 关闭弹窗 = 仅 `gtk_widget_hide`，窗口与模块复用（阶段 4 批次 I
  实锤），1s CalClock 自首次打开起**常驻 tick 至插件卸载/布局重建**
  → **"关闭即停"不成立**；`WcState` 过时注释随之更正。

**用户定夺（2026-11-14 三案讨论）**：选**方案 2（各自 tick，一旦不显示
即销毁）**；共享 tick hub 暂不做（评估：边际收益 ≤1–2 wake/s 且仅在
"弹窗开+标签带秒"重叠窗口，不值 ~100 行跨层抽象——留作未来有更多
秒级消费者时再议）；形态取 tooltip 同款"销毁重建"（非 CalClock 启停
API）。实现（修复批次 W）：

- `CalPopupModule` 增可选 `set_active` 钩子（NULL = 不参与，
  date-detail/month-grid 显式 NULL）+ `cal_popup_modules_set_active_all`
  显隐广播（与 update_all 同构遍历）；
- 世界时钟 `wc_clock_start`/`wc_clock_stop`（幂等守卫；启动即渲染防
  陈旧），`wc_module_create` 不再创建时钟；
- calendar-window 三处接线：on_show → TRUE、on_hide → FALSE、布局
  重建且弹窗可见 → TRUE；
- **秒边界对齐共识确认（无需改动）**：`core/clock.c` 秒模式每次触发
  重算"下一整秒边界"延迟（不锁启动相位、自校正不漂移）——显示秒时
  在毫秒 ≈0 处刷新，误差 = 调度延迟（常态 1–15ms），不存在 500ms 类
  稳定错相。
- **tick 间隔两级共识（2026-11-14 用户定夺）**：含秒 → 1000ms、不含秒
  → 60000ms；不细分小时/天级——分钟级为一切无秒格式的正确上界，
  四级判定收益 ≈0.04 CPU 秒/天不可测、预设全落秒/分两级、归类错误
  有"显示陈旧"新风险；世界时钟未来自定义格式沿用同一判定。已入档
  design.md §3.2（§3.20 旧"分钟比对/常驻自动成立"表述同步更正）。

- 自动验证：`rm -rf build` 全新配置全量重编**零警告**（顺带修掉批次 H
  留下的 `minute` 未用变量潜伏警告——增量编译未重编该目标故未暴露，
  批次 I"quiet meson 隐藏陈旧目标"教训重演）+ meson test 5/5 全绿
  （popup-ui 新增 set_active 往返幂等用例）。

- [ ] **W-回验1 关闭即停（唤醒观测；powertop 未安装，2026-11-14 改
  用 /proc 计数法，零安装）**：`PID=$(pgrep -f libcalendar.so | head -1)`
  （多实例时逐个观察）；每个状态采样 60 秒——前后各执行一次
  `grep ctxt /proc/$PID/status`，voluntary + nonvoluntary 求差——
  ①未点开过弹窗：≈1–2 次/分（仅按钮分钟钟）；②弹窗打开：≈60 次/分
  （世界时钟 +1/秒）；③关闭弹窗：回落 ≈1–2 次/分（重开恢复 ≈60）。
  佐证 = 结构性证据已成立（W 批：create 不建时钟 / hide 销毁 +
  set_active 往返幂等测试 + 安装 md5 一致）；如仍需 powertop 物理
  印证，按 docs/system-packages.md 依赖记录政策安装后可复核。
  **首轮观测（2026-11-14 用户执行）**：①基线 ~0.2/秒通过、②悬浮
  ~15/秒（1 秒 tick × ~15 次主循环往返，正常）通过、③弹窗打开态
  **异常**——~6.6 万次 write/秒、wrapper ~50% + Xorg ~55% CPU，perf
  实锤为 recenter 自旋（见 W2，承接修复）。**W2 后 ③ 复测通过
  （2026-11-14）：syscw 7 次/秒 ≈ 1Hz tick 正常量级、CPU 0%——
  三态全部通过，本项关闭**。
- [x] **W-回验2 功能回归**（2026-11-14 用户确认通过）：弹窗世界时钟
  打开即显示且逐秒照常（无陈旧时间）；关闭重开正常；翻月/选中日/
  设置增删城市联动不受影响；弹窗开着时改布局（面板重建）时钟照常
  逐秒。

### 修复批次 W2 recenter 自旋消除（2026-11-14，W-回验1 ③异常暴露）

**诊断链（留档）**：对照实验（其余 wrapper syscw 全零、面板正常）→
Xorg 陪烧 ~55% + xcb_writev ~6.6 万次/秒 → 窗口树 0.5s diff = 0（无
几何变化）→ sudo perf 实锤 **79.63% 在 `cal_calendar_window_recenter_idle`
→ recenter_now → xfce_panel_plugin_position_widget（gtk_window_get_position
→ XQueryTree 同步往返 ~37%）+ gdk_window_get_origin ~23% +
gtk_window_move 1.35%**——move 每循环发出但几何不变（未落地）→
configure 自触发 → 死循环 ~1.6 万循环/秒。弹窗关闭即归零（打开门控）。

**根因边界**：move 未落地的底层原因（X 迟滞 / WM 干预 / get_origin
与真实位置失同步）未完全定案，守卫修复与具体原因无关。触发条件疑似
多显示器几何相关（本机 3200×2000 双屏，面板底部 y≈1804）。

- 修复：`recenter_now` 收敛守卫——目标与上次相同而窗口仍未到位 →
  停手（真外部扰动改变输入→改变目标→自然放行）；on_show 复位守卫
  （每次打开允许一轮新居中）。
- [x] **W2-回验1 自旋消除**（2026-11-14 W2 后实测通过）：弹窗打开态
  —— CPU Δ3s = **0 ticks（0%）**（修复前 ~50%）；syscw 5s = **7 次/秒**
  （修复前 5.3–6.6 万次/秒，降 4 个数量级；7/s ≈ 世界时钟 1Hz tick 的
  正常 X 请求量级）。
- [x] **W2-回验2 居中回归**（2026-11-14 用户确认通过）：弹窗打开即
  水平居中于按钮（守卫未误伤正常居中）。
- [x] **W2-回验3 真扰动放行**（2026-11-14 用户确认通过）：面板移动
  位置/换显示器后重开弹窗 → 仍正确居中（守卫未阻断真实重定位）。

### A-2 C-5 布局串 v2 兼容（承接 stage4 C-5，真正未验项）

- [ ] **C-5a 旧三段式解析**：先记录当前值
  `xfconf-query -c xfce4-panel -p <base>/popup-layout`，然后手工写入
  旧格式（无开关位）：
  `xfconf-query -c xfce4-panel -p <base>/popup-layout -s "L:0:month-grid,R:0:date-detail,R:1:world-clock"`
  → 重载面板（外部编辑的兜底路径）→ 月历网格/日期详情/世界时钟三模块
  全部显示（三段式视为启用）、无模块缺失或残留。
- [ ] **C-5b 新四段式写回**：在设置"日历布局"中任意移动一次模块 →
  `xfconf-query -c xfce4-panel -p <base>/popup-layout` 每个片段均为
  四段式（`列:序:模块id:开关`，以 `:0`/`:1` 结尾）。
- [ ] **C-5c 收尾恢复**：将布局调回验收前状态（或手工写回记录的原值）。

### A-3 D-7/E-3/J-1/L-1 相关检查复核（stage4 第 7 轮已过，按 plan 归入集中执行，当前构建下快速确认）

- [ ] **D-7 复核**：`xfconf-query -c xfce4-panel -p <base>/worldclock-entries`
  显示 `名称|时区`（多行、换行分隔）；重载面板后城市设置保持。
- [ ] **E-3 复核**：手工写入非法时区条目（**替换写入**，先记录原值）：
  `xfconf-query -c xfce4-panel -p <base>/worldclock-entries -s $'坏|Mars/X\n东京|Asia/Tokyo'`
  → 重载面板 → "坏|Mars/X"被跳过（时区校验守卫）、东京正常、无崩溃；
  添加对话框输入三级时区 America/Argentina/Buenos_Aires 正常添加且
  UTC-03:00。测后恢复原值。
- [ ] **J-1 复核**：重载面板 → 预置东京/纽约正常显示（读路径）；
  增删/连续排序多次无会话异常；重载后设置保持；
  `journalctl --user -b 0 | grep "G_TYPE_STRV"` 无新增。
- [ ] **L-1 复核**：外部 `xfconf-query` 改 `worldclock-entries` →
  设置列表不实时变、重开设置对话框后刷新（与节日/布局列表一致）。

## 批次 B 阶段 6 移入项（2026-11-14 重定范围）

### B-1 T-4′ 存量 icu:* 旧配置回退内置（承接 stage6 T-4 重定）

模拟"阶段 3–6 老配置升级到当前版"：存量选择为已不存在的 `icu:buddhist`。

- 预置（键已存在则去掉 `-n -t …`）：
  `xfconf-query -c xfce4-panel -p <base>/traditional-enabled -n -t bool -s true`
  `xfconf-query -c xfce4-panel -p <base>/traditional-calendar -n -t string -s "icu:buddhist"`
  → `xfce4-panel -r` 重载（≥60s 间隔）。
- [ ] **B-1a 回退显示**：弹窗详情农历行照常显示**内置中国农历**内容
  （批次 H 终稿格式），无崩溃、无空行残留。
- [ ] **B-1b 告警记录**：`journalctl --user -b 0 | grep "未知历法 id"`
  出现 g_warning（`traditional-calendar 未知历法 id "icu:buddhist"，
  回退内置农历`），且仅此一次、不刷屏。
- [ ] **B-1c 存量值不自动改写**：设置下拉**无选中项**（空白——存量 id
  无匹配项，当前实现语义，非缺陷记录）；重开设置前后 xfconf 值仍为
  `icu:buddhist`。
- [ ] **B-1d 恢复路径**：在设置中重选"中国农历" → xfconf 值归一为
  `lunar-zh`，显示一切正常；重载后保持。
- 备注：T-11（佛历显示）随 ICU 移除已不可复现——佛历后续按需重新
  实现（框架扩展位保留，plan 阶段 7 批次 G 已记录）。

### B-2 T-12′ 阶段 1–5 回归（承接 stage6 T-12 重定：锚点一律寿星官方）

- [ ] **B-2a 阶段 1 时钟**：预设 4 种格式切换 + 自定义 strftime 生效；
  tooltip 开关 + 独立格式（秒数每秒跳动）。
- [ ] **B-2b 阶段 2 设置持久化**：改动即时生效、重载面板后保留；
  `LANG=zh_CN.UTF-8` 界面中文。
- [ ] **B-2c 阶段 3 弹窗**：两栏布局/翻月/今日按钮/周起始/年月选择器
  （dual spinbutton + 滚轮）/Esc 关闭；副行优先级启停与排序生效；
  两个实例互不影响。
- [ ] **B-2d 节日锚点（寿星官方，非 ICU）**：2027-02-06 春节、
  2027-02-05 除夕、2026-02-17 春节——副行/节日信息行/tooltip 命中
  正确（**2027-02-07 不得显示春节**——ICU 分歧示例的反向核对）；
  2027 法定假日副行"休息"照常。
- [ ] **B-2e 阶段 4 世界时钟**：本地行逐秒；城市行 `mm-dd HH:MM:SS`
  （批次 H 终稿格式）；每行城市数 1/2 切换。
- [ ] **B-2f 阶段 5 节气**：2026-04-05 清明、2027-02-04 立春——副行/
  tooltip/节日信息行节气命中（含时刻行）正确。
- [ ] **B-2g 终稿格式锚点（今天 2026-11-14）**：详情公历行
  `2026年11月14日 星期六`（%x %A 无前缀，I-1 终稿）；农历行
  `中国农历·丙午（马）年，十月（大）建亥，初六（壬辰）`（H-2 终稿；
  日干支壬辰为链验锚点）；月历导航/年月标签照常。
