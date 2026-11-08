# xfce4-calendar-plugin 实施计划

> 版本 v1.0（2026-11-04）｜状态：执行中
> 本文档是项目总体实施计划。执行中的重大调整在此同步更新；需求细节见 [requirements.md](requirements.md)，技术方案见 [design.md](design.md)。

## 1. 项目概述

在 xfce4-panel 中加载的日历插件：面板上显示时间（格式可自定义），悬浮显示另一套格式的 tooltip，点击弹出日历窗口；支持多语言；模块化架构，后续叠加传统历法与世界时钟。

| 项目 | 值 |
|------|------|
| 项目名 / 包名 | `xfce4-calendar-plugin` |
| 内部插件名 | `calendar`（库 `libcalendar.so` + 描述文件 `calendar.desktop`） |
| 语言 / 工具链 | C（GTK3）+ meson |
| 运行环境 | Xfce 4.20+（面板为 GTK3，插件与其同进程加载）；本机已确认：Xubuntu 26.10 / Xfce 4.20 / GTK 3.24.52 |
| 开发期安装前缀 | `$HOME/.local`（不触碰系统目录，删除即回退） |

## 2. 已确认的关键决策

| 决策项 | 结论 | 依据 |
|--------|------|------|
| 开发语言 | C + GTK3 | 插件为 C ABI 共享库、面板同进程加载；Xfce 4.20 面板仍为 GTK3，不可混用 GTK4 |
| 构建系统 | meson | Xfce 官方插件已支持 meson，比 autotools 简洁 |
| 项目命名 | `xfce4-calendar-plugin` / 内部名 `calendar` | 遵循 Xfce Goodies 命名惯例；已核实无重名冲突 |
| 多实例 | 支持（`X-XFCE-Unique=false`） | 与面板内置时钟插件行为一致；各实例设置独立 |
| "悬浮样式"含义 | tooltip 独立格式设置 | 用户澄清：即时钟插件的 Tooltip 功能，不做按钮悬停 CSS 特效 |
| 传统历法方案 | 统一 provider 接口，双后端并存 | 用户确认：内置源码历法与 ICU 历法在下拉中并列可选；首批接入 ICU + 内置农历 |
| 依赖记录政策 | 分类记录 + 可回退 | 用户要求：开发/运行时依赖分开，记录自动带入的传递依赖，见 [system-packages.md](system-packages.md) |
| Xfce 版本下限 | 严格 4.20+（meson pin `>= 4.20.0`） | 用户确认：与运行环境要求对齐；4.18 及更早不支持（构建即拒绝） |

## 3. 文档归档

```
docs/
├── plan.md            # 实施计划（本文档）
├── requirements.md    # 需求文档
├── design.md          # 设计文档
└── system-packages.md # 系统依赖安装与回退记录（持续维护）
```

## 4. 里程碑

**工作流约定**：每个阶段开始前，先把已完成成果做一次本地 `git commit`（不自动推送）；提交信息按阶段编号。

### 阶段 0：文档 → 依赖 → 骨架（已完成）
1. [x] 保存本计划到 `docs/plan.md`
2. [x] 需求文档 `docs/requirements.md`
3. [x] 设计文档 `docs/design.md`
4. [x] 文档交用户确认（已确认，含多实例 F7、严格 4.20+、本机环境等澄清）
5. [x] 依赖分类安装与记录（① 开发依赖 ② 运行时依赖 ③ 自动带入 84 包；含 libbz2 对齐事件与连带移除恢复，见 system-packages.md）
6. [x] 运行环境确认：Xubuntu 26.10 / Xfce 4.20 / GTK 3.24.52（用户提供，满足严格 4.20+ 策略）
7. [x] 创建项目骨架 + `git init`

### 阶段 1：时钟基础（已完成，含三轮修复）
- [x] `panel-plugin/plugin.c`：`XFCE_PANEL_PLUGIN_REGISTER` 注册（以 4.20 头文件为准修正宏名），多实例
- [x] `panel-plugin/panel-button.c`：GDateTime 定时刷新 + 格式渲染（预设：24h/12h/带秒/日期+时间；自定义 strftime）
- [x] 悬浮提示：开关 + 独立格式（悬浮期间独立时间源，秒数每秒跳动）
- [x] `panel-plugin/calendar-window.c`：点击弹 GtkCalendar 弹窗（定位/失焦关闭/Esc，复用 `xfce_panel_plugin_popup_window`）
- [x] 修复记录：desktop 文件按面板 4.20 契约重写；分钟对齐延迟 guint 下溢（时钟停摆）改整数秒算术；秒模式对齐墙钟整秒边界

### 阶段 2：设置持久化 + 多语言（已完成，含三次修复）
- [x] xfconf channel `xfce4-calendar-plugin`，`xfce_panel_plugin_get_property_base()` 按实例存取，`xfconf_g_property_bind` 双向绑定
- [x] `panel-plugin/settings-dialog.c`：XfceTitledDialog 外观页（预设下拉+自定义输入联动、tooltip 开关），改动即时生效；生命周期=方案 A（关闭即销毁，二级指针回置）
- [x] gettext：meson i18n、`po/LINGUAS`（zh_CN）、`POTFILES.in`、desktop 本地化（msgfmt --desktop）
- [x] 修复记录：g_signal_connect_object 误用（notify 链路断）、store 默认值缺失、对话框悬空指针

### 阶段 3：传统历法（**编码+人工验收完成 2026-11-07**——批次 A–F 见下表与 docs/manual-test-checklist-stage3.md）

**实施批次（子阶段 A–F，每批通用流程：开工前确认上一批已提交 → 编码 → 编译零警告 → 自动验证 → 提交；推送按需）。流程调整（用户确认 2026-11-07）：各批人工验证统一推迟到全部批次完成后依次进行；批次 D/E 的手测以自动化替代验证（无头/离屏测试 + 截图自查），人工验收项逐批记入 docs/manual-test-checklist-stage3.md**：

| 批次 | 内容（对应任务） | 验证方式 |
|------|------------------|---------|
| **A 历法地基** | provider/模块接口（3.1）+ 农历年表生成器与 lunar-table.h（3.2）+ chinese-lunar.c 农历后端（3.3）+ 一致性测试 test-lunar-icu（3.10 测试部分） | **可全自动验证**（meson test 全绿） |
| **B 数据文件与源链** | 内置节日类型数据文件 + festival-data.c 加载器（3.5）+ traditional.c 源链/优先级解析/两模块（3.6） | 加载器冒烟 + 依赖 D 的 UI |
| **C ICU 运行时后端** | icu-backend.c：g_module 动态加载/探测降级/chinese+佛历（3.4） | 编译 + 本机可用路径验证 + 降级代码审查 |
| **D 自绘网格 + 两栏模块框架** | calendar-grid（3.7）+ 模块框架/核心模块/布局解析（3.8）+ calendar-window 接入——**第一次有可见 UI** | **用户手测**：两栏布局/翻月/年月选择器/周起始/副行文本/详情模块 |
| **E 设置整合 + i18n** | store 五项（3.9）+ 设置对话框四区块 + po 更新（3.11） | **用户手测**：即时生效/持久化/多实例/中文 |
| **F 整体验证收尾** | 一致性测试复查 + 验收标准逐条 + 阶段 1–2 回归 + 文档状态（3.12） | 总验收 → 提交推送 |

依赖：A 为地基；B/C 依赖 A；D 依赖 A+B；E 依赖 B+D；F 收尾。当前进度：**A–F 自动化部分全部完成（2026-11-07）；待用户按清单人工验收**。

- [x] 3.1 `features/feature-provider.h` 统一接口 + 注册表（设计见 design.md §3.6）
- [x] 3.2 农历年表生成器 `tools/gen-lunar-table.c`（离线 ICU chinese 历法生成 1900–2100 压缩表）+ 生成物 `lunar-table.h` 入仓
- [x] 3.3 `features/traditional/chinese-lunar.c` 农历后端（换算/日名/详情/干支生肖）
- [x] 3.4 `features/traditional/icu-backend.c`（首批 chinese/佛历；**运行时 g_module 动态加载 libicui18n + 可用性探测**，不可用则下拉隐藏 ICU 项、已存选择回写 none——回写部分归批次 E 接 store；islamic/hebrew/persian 后续加注册行）
- [x] 3.5 **节日数据外置**（design.md §3.15）：KeyFile 格式数据文件（首批：chinese-traditional-festival / chinese-modern-observance / chinese-statutory-holidays-2026 / chinese-statutory-holidays-2027——**2026/2027 数据已由用户提供并落盘 `data/festivals/`**）+ `features/traditional/festival-data.c` 加载器（XDG 两级目录、隐藏条目解析、custom.conf 特殊源、用户自建类型注册、**首次运行生成 custom.conf.template / new-special-days.conf.template 模板（加载器只读 *.conf）**、空类型不入列表、GFileMonitor 热重载、容错跳过）。**注：GLib 2.84+ 仅支持 '#' 独占一行注释，数据文件已全部改写（值不变）**
- [x] 3.6 `features/traditional/traditional.c` feature 实现（**分类化日文本源链 + 优先级解析器**：按 day-text-priority 排序逐源询问；贡献 traditional-detail/special-days 两个弹窗模块；设置区块）——设置区块部分归批次 E
- [x] 3.7 `panel-plugin/calendar-grid.{c,h}` 自绘网格（表头/42 格/导航/**年月选择器（双下拉+确定取消）**/选中/高亮/tooltip，design.md §3.14）
- [x] 3.8 **弹窗两栏模块框架**（design.md §3.19）：CalPopupModule 表、核心模块（month-grid/gregorian-detail）、布局解析与 GtkPaned 装箱、模块 update 广播——paned-position 持久化归批次 E 接 store
- [x] 3.9 store：traditional-calendar（默认 none，开关与选择合一）、week-start（**0–6 任意一天，7 项下拉**）、**day-text-priority**、**popup-layout / paned-position**；设置对话框加"传统历法"区块（合并下拉，ICU 项按探测可用性显示，类型列表含用户自建类型）、"周起始"、**副行优先级列表（双列表+四按钮：上下排序/左右启停）**、**"日历布局"区块（左右列表 + 移动/排序按钮）**
- [x] 3.10 meson：插件仅含 ICU 头文件（partial_dependency 不链接，运行时 dlopen，ldd 验证零 ICU 直链）；`tools/gen-lunar-table.c` 全链接 icu-i18n；`tests/test-lunar-icu.c` 一致性测试（meson test，全链接，5171 采样日全绿）
- [x] 3.11 i18n 新增串（节日/历法名/区块标题）+ po 更新（N_ 关键字修正后 pot 全量提取，zh_CN 25 条全翻）
- [x] 3.12 验证（一致性测试全绿 + 权威历表抽查 + UI 手测清单）→ 提交（自动化部分完成；真面板手测清单见 docs/manual-test-checklist-stage3.md，待用户验收）

### 阶段 3 后补（人工验收反馈中的功能调整/新需求，2026-11-07 起累积，统一实施）
> 用户确认：验收中属于功能调整或新需求的项不随验收即时改，统一记入本节，
> 阶段 3 验收完成后择机批量实施（含后续批次验收产生的新需求）。
> **实施状态（2026-11-07，批次 K）**：前 6 项（居中/日期详情去节日名/
> 今日按钮/圆角设置/副行定制/年月格式）已编码，验证清单见
> docs/manual-test-checklist-stage3.md 批次 K。

- [x] ~~**两栏等宽收尾**~~（**已解决，批次 J**）：分隔条禁拖设计调整后
  两栏恒等分（垫片方案），存量 paned-position 值不再恢复——真实面板中
  未生效的根因（旧版程序性位置被持久化 + connect_object 静默跳过）一并
  消除。见 docs/manual-test-checklist-stage3.md 批次 J。
- [x] ~~**弹窗/选择器圆角设置项**~~（**批次 M 整体移除**：X11 非 CSD
  窗口圆角四角无 alpha 呈黑边，用户决定改用直角并取消设置项；后续如需
  应走 CSD/alpha visual 方案）：
  应用内统一设置所有边框圆角内径（默认 0 = 直角），覆盖年月选择器
  popover（当前主题圆角过大、内容贴角）等；实现形态 = 设置项 + CSS。
- [x] **副行文本按历法定制显示（批次 K）**：农历（内置/ICU 同规则）副行显示中文日名
  （初二…三十），**每月初一显示中文月名**（正月…腊月，含冬月/腊月特殊名——
  `MONTH_NAMES` 表已具备）；其他 ICU 历法（佛历等）各自定义显示规则。
  实现形态待定：按历法各自设置 vs 统一设置 + 历法数据处理后传入（届时定）。
- [x] **每格 tooltip 三行结构（批次 K）**：①完整公历（年月日+星期）②完整传统历法
  （干支（生肖）年+月名+日名，如"丙午年（马）十一月初五"）③命中节日名；
  有则显示、无则不显示，每项一行。
- [x] **年月标签格式自定义设置项（批次 K）**：默认 locale `%B %Y`（zh_CN 显示
  "十一月 2026"），可在设置中自定义 strftime 格式串（如 "2026年11月"）。
- [ ] **年月选择器语义备注**（无 UI 改动，验证项）：年份 = 公历年（月历以
  公历为骨架）；传统历法数据未覆盖的时段副行留空（现状已满足：超农历表
  范围 1900–2100 或未启用传统历法 → 兜底文本为空）。
- [x] **弹窗水平居中对齐（批次 K）**：弹出窗口的水平中点
  对齐插件在面板上显示区域的中点（当前为左对齐插件区域）；注意
  `xfce_panel_plugin_position_widget` 的定位在 layer-shell（Wayland）
  下走 margin 路径，两种后端都要处理。
- [x] **日期详情第二行仅传统历法描述（批次 K）**：去掉
  "· 节日名"后缀（节日命中只在节日信息板块展示）；build_detail_text
  拆出"纯历法描述"变体供其使用，tooltip 三行结构（含节日）不受影响。
- [x] **月历"今日"按钮（批次 K）**：点击切回当前月并选中
  当天。布局采纳用户方案：导航行 `< 年月 >` 靠左、"今日"靠右
  （备选：图标/圆点按钮，实施时看观感）。
- [ ] （占位）后续批次验收反馈继续追加于此。

### 阶段 4：世界时钟 + 实例配置生命周期（**编码+人工验收完成 2026-11-09**——批次 A–E 及修复批次 F–M，见下表与 docs/manual-test-checklist-stage4.md〔已冻结〕；B-5/C-5 及 xfconf-query 相关 2 项暂缓后期验证）

**任务清单**：
- [x] 4.1 **频道迁移（用户需求：移除实例→配置清除→重新添加即默认）**：store 从专属频道 `xfce4-calendar-plugin` 迁移到面板标准频道 `xfce4-panel` + property base（clock.c 同款；面板移除插件时原生递归 reset `/plugins/plugin-N`，零插件代码；存量专属频道配置不迁移，用户重新自定义一次）——**批次 A 完成（55fa691）**
- [x] 4.2 **节日数据用户目录迁移（用户指定）**：`~/.local/share/xfce4-calendar-plugin/festivals/` → `~/.config/xfce4-calendar-plugin/festivals/`（XDG 语义：手工编辑数据属配置；**末层与内置数据目录同名**；面板清理范围之外，多实例共享、移除不丢；首次运行一次性自动迁移旧目录）——**批次 A 完成（55fa691）**
- [x] 4.3 数据层：store `worldclock-entries`（字符串数组，元素 `名称|时区 id`、末 `|` 切分）+ `worldclock-per-row`（1|2，默认 1）+ 条目编解码 + 时区校验 / zone.tab 区域-城市候选表 / UTC 偏移量工具 + popup-layout **v2 编码**（`L:<order>:<id>:<0|1>`，含显示开关位、旧三段式兼容）+ **模块 id 更名 `special-days` → `festival-info`**（2026-11-08 用户要求，id 与标题"节日信息"对齐；未发布直接改，含代码/测试同步，存量布局串旧 id 忽略、新 id 默认位追加）——**批次 A 完成（55fa691，`features/worldclock/worldclock.{c,h}` + `cal_festival_data_migrate_user_dir`）**
- [x] 4.4 弹窗模块 `world-clock`（右 0）：本地行 `本地 yyyy-mm-dd HH:MM:SS`（秒级刷新）+ 城市行 `名称 mm-dd HH:mm`（分钟对齐）+ 每行 1/2 城市 + store 实时联动——**批次 B 完成（模块在 features/worldclock/worldclock-module.c，feature 已注册；date-detail 默认序移 R:1）**
- [x] 4.5 布局设置改造：每行显示复选框（未勾选 = 弹窗不构建不刷新，仅弹窗模块层语义）+ 上下左右移动 + 未实现模块占位置灰（weather，不可勾选、不入布局串）——**批次 C 完成（fa80a4b）**
- [x] 4.6 世界时间设置区块：三列列表（名称/IANA/UTC 偏移）+ 符号按钮（+ − ↑ ↓，首行禁上移末行禁下移，无编辑按钮）+ 添加对话框（名称自动填充 / 区域+城市双下拉：**区域未确定时城市下拉禁用**，手输仅筛选、只能点选候选 / UTC 只读行自动显示 UTC±HH:MM）——**批次 D 完成（2b51860，features/worldclock/worldclock-settings.c）**
- [x] 4.7 测试与收尾：`tests/test-worldclock.c`（编解码/校验/zone.tab/UTC 格式/离屏渲染 smoke）+ popup-layout v2 往返测试 + i18n（POTFILES/po）+ 文档回填 + `docs/manual-test-checklist-stage4.md`（含"移除实例→配置清除→重新添加恢复默认"与节日数据迁移人工验证项）——**批次 E 完成（pot 44 条全提取、zh_CN 全翻、清单建好；待用户验收后冻结）**
- [x] 4.8 **节日简称键 `sname`（2026-11-08 用户要求，§3.15）**：加载器解析（locale 支持 + 无键回退 name）→ 命中结构新增 sname 字段；**月历网格副行与网格 tooltip 节日行改用 sname**；festival-info 模块仍用 name；test-festival-data 增用例（sname 命中/回退/locale）——**批次 A 完成（55fa691；真实数据 3/22 水日副行 💧 断言）**

**实施批次**（每批通用流程同阶段 3：开工前确认上一批已提交 → 编码 → 编译零警告 → 自动验证 → 提交；推送按需）：

| 批次 | 内容（对应任务） | 验证方式 |
|------|------------------|---------|
| **A 存储迁移 + 数据层** | 频道迁移（4.1）+ 节日数据目录迁移（4.2）+ store 新属性/编解码/时区工具/v2 布局编码（4.3）+ 节日 sname 简称键（4.8） | meson test（编解码/校验/v2 往返/sname 全绿）+ 迁移路径单测——**完成 2026-11-08（55fa691）：meson test 5/5 零警告** |
| **B 弹窗模块** | world-clock 模块 + 默认布局右 0 接入（4.4） | 离屏渲染 + 截图自查——**完成 2026-11-08：meson test 5/5 零警告（真机验收并入批次 E 清单）** |
| **C 布局设置改造** | 复选框/占位/四按钮（4.5） | 离屏渲染 + 截图自查——**完成 2026-11-08（fa80a4b）：meson test 5/5 零警告** |
| **D 世界时间设置区块** | 三列列表 + 符号按钮 + 添加对话框（4.6） | 离屏渲染 + store 联动断言——**完成 2026-11-08（2b51860）：meson test 5/5 零警告** |
| **E 收尾** | 汇总测试 + i18n + 文档/验收清单（4.7） | 全量 meson test → 交用户人工验收（含移除清理与数据迁移验证）——**完成 2026-11-08：pot 44 条/zh_CN 全翻/清单就绪，待用户按 manual-test-checklist-stage4.md 验收** |

依赖：A 为地基（频道/目录均为一次性 schema 变更，阶段未发布直接改，同阶段 3 `traditional-enabled` 先例）；B/C/D 依赖 A（互不依赖，串行实施）；E 收尾。**阶段 4 批次 A–E 编码完成；验收修复批次 F（旧频道清空/迁移护栏/城市下拉）→ G（布局列表排序/中文化/选中/世界时钟定名/tooltip 去重）→ H（STRV bind 失败改手动同步修持久化 + 回显抑制/选中保持）→ I（弹窗模块重建行未 show——弹窗 hide 复用窗口，重修 show_all）→ J（**会话级稳定性**：worldclock-entries 字符串数组触发 xfconfd "Got G_TYPE_STRV" 缺陷致注销/卡死，改单字符串持久化与 popup-layout/day-text-priority 统一；修正：分隔符 \x1f 会被 xfconfd 序列化为非法 XML 字符引用致整个频道文件解析失败，改换行符）→ K（按钮敏感态/时间偏移即时显示）→ L（三列表交互逻辑完全统一，移除防御性监听）→ M（每行城市数设置项补齐、空白点击不选中、删除后无选中、新增自动选中）——待用户重验。**

**后期验证**：已并入**阶段 7 遗留完善项与后期计划**（2026-11-09 阶段重组）。

### 阶段 5：节气（**编码+人工验收完成 2026-11-09**——批次 A/B/N，见下表与 docs/manual-test-checklist-stage5.md〔已冻结〕；数据范围 2021–2028，全量 1900–2100 留后期计划）

**决策记录**：① 节日文件规范**新增可选时刻键 `hour`/`minute`/`second`**（key 存在即"带时刻"条目；节气/未来用户自定义带时刻日程通用）；② 节气**按节日文件规范保存**，数据源 = **香港天文台官方逐年 XML**（用户定稿"现成权威数据"：HM Nautical Almanac Office 天文年历数据，逐分钟，与紫金山台同源历书族；**范围 2021–2028 = 官方已发布边界**，2029+ 逐年增补，**全量 1900–2100 放后期计划**）；③ festival-info 带时刻显示 `节日类型·节日全名 (HH:MM[:SS])`（`节气·立春 (04:02)`——名称在前保持与普通条目同位、半角圆括号附注时刻；有 second 键 HH:MM:SS 否则 HH:MM，节气数据到分钟故显示 HH:MM）；④ 副行/tooltip/详情栏不变（详情栏节气标记保留阶段 6）；⑤ 算法路线验证证据：lunar-python（寿星）对官方表 **192/192 分钟级全量一致**（后期全量的备选生成方式）。

**任务清单**：
- [x] 5.1 时刻键：文件格式规范（§3.15）+ 加载器解析/校验/模型字段（`has_time/hour/minute/second`）+ 解析测试——**批次 A 完成**
- [x] 5.2 数据生成：`tools/gen-solar-terms.py`（拉取 HKO 官方逐年 XML + 可选寿星算法对照）→ `data/festivals/chinese-solar-term.conf`（192 条，2021–2028）入仓安装——**批次 A 完成**
- [x] 5.3 测试：`tests/test-solar-terms.c`（类别注册/官方锚点 4 组/2026 年内 24 计数/14–16 天间隔/副行解析）——**批次 A 完成**
- [x] 5.4 festival-info 显示：带时刻条目 `类型·全名 (HH:MM[:SS])`（`cal_festival_data_format_line` 统一格式化，fill_special_days 接入）——**批次 B 完成**
- [x] 5.5 收尾：i18n（无新增 msgid——格式为符号+数字）+ 文档回填 + `docs/manual-test-checklist-stage5.md`（S-1~S-7）——**批次 B 完成**

**实施批次**（通用流程同前：开工前确认上一批已提交 → 编码 → 编译零警告 → 自动验证 → 提交；推送按需）：

| 批次 | 内容（对应任务） | 验证方式 |
|------|------------------|---------|
| **A 时刻键 + 数据生成** | 5.1 + 5.2 + 5.3 | meson test——**完成 2026-11-09：6/6 全绿零警告（时刻键解析/锚点/计数/间隔/副行）** |
| **B 显示 + 收尾** | 5.4 + 5.5 | meson test（显示格式）+ 全量回归 → 交用户人工验收（清单 stage5）——**完成 2026-11-09：6/6 全绿零警告，待用户验收** |

依赖：A 为地基；B 依赖 A。festival-data 仅加时刻键解析（无注入 API——数据文件方案），源链/设置/模块框架零改动。**阶段 5 编码+人工验收全部完成（2026-11-09，批次 A/B + 修复批次 N：S-4 优先级列表按存储序渲染）。**

**后期计划**：已并入**阶段 7 遗留完善项与后期计划**（2026-11-09 阶段重组）。

### 阶段 6：UI 优化（2026-11-09 用户新设）

- **定位**：归集后续验收/使用反馈中的 **UI 优化类需求**（此前无独立
  UI 阶段，此类调整都在验收轮次即时处理）。
- 已知候选（暂不承诺）：弹窗内拖拽调整模块布局（design.md §3.19
  "后续增强"预留）、tooltip 内容增强、未来模块（天气等）的界面打磨。

**需求记录（2026-11-09 起，用户口述逐条记录；记录完毕后统一讨论方案再实施）**：

- [ ] **U-1 设置界面布局重组**（含传统历法启用方式调整 + 字体设置 + ICU 探测时机调整）：
  - **总体结构**：删除最上方"日历设置"文字与其后分割线；设置项分为
    **面板时间、月历面板、世界时钟、节日选择、窗口布局** 5 块，每块
    显示块名称（即上述五名），块间以分割线分隔，按此顺序从上到下排列。
  - **面板时间块**：
    - 时间格式：格式下拉框 + 格式文本框放**一行**（长度适当缩小）；
    - "悬浮提示"简化为"**提示**"：勾选框 + 标签"显示提示：" + 格式
      下拉框 + 格式文本框放一行；
    - 新增一行"**字体：**" + 字体选择下拉框（可自定义字体 + 大小，
      参考内置时钟插件）；该设置**只对面板文字和提示文字有效**。
  - **月历面板块**：
    - 第一行：周起始设置 + 年月格式设置；
    - 第二行：勾选框 + "传统历法：" + 传统历法下拉框；
    - **启用方式调整**：勾选框启用/禁用传统历法（取消勾选 = 原来选
      "无"的表现）；下拉框**去掉"无"选项**——传统历法拆为两个配置：
      **是否启用**（bool）+ **历法选择**（string）；
    - **保留选择信息**：原来选"无"会丢失已选历法；现在禁用仅关闭显示，
      保留历法选择，重新勾选自动恢复之前选择的历法；
    - **缺失备注**：若所选历法（如 ICU 历法）因包卸载不存在 → 下拉框
      该项名称后以小括号附缺失备注，弹窗也不显示该历法；重装 ICU 包
      后恢复正常。**探测时机**：每次打开设置界面探测一次（供设置界面
      历法下拉框渲染）；每次应用启动或首次打开弹窗探测一次（供弹窗
      渲染，按读取数据时机定）；
    - **持久化与缺失保留**：历法选择持久化到配置；缺失备注为临时显示；
      用户未重新选择历法前，**该缺失历法保留在下拉选中项里**（其他
      缺失历法不保留），用户选择了其他历法后该缺失历法才从下拉框中
      消失（需重新打开设置界面）。
  - **世界时钟块**：第一行为每行城市数设置，其下为时钟城市列表。
  - **节日选择块**：不变。
  - **窗口布局块**：不变。

### 阶段 7：遗留完善项与后期计划（**原阶段 6 更名**，2026-11-09；冻结的 stage3/stage4 验收清单中"阶段 6"字样即指本阶段）

- [ ] **年月选择器下拉缩短**：下拉可见约 9 行、当前值居中（上 4 + 当前 +
  下 4）。GTK3 GtkComboBox 无"可见行数"公开 API（下拉默认展开全部条目，
  年份 201 行过长）。**方案已定**：连接组合框 `popped-up` 信号，从本进程
  顶层窗口定位本次下拉的树视图，设高度请求 ≈ 9 行，并以
  `gtk_tree_view_scroll_to_cell(align 0.5)` 让当前值居中；约 40 行。
- [ ] **弹窗自动关闭改用激活状态**：现机制 = popup_window 设备抓取
  （键盘+指针，owner_events）+ 面板处理器检查光标下窗口；实测与设置
  界面/年月选择器交互后抓取可能失效（面板/GDK 内部，插件不可控）→
  自动关闭失灵。**方案（用户提议，放弃弹窗与设置界面共存）**：监听弹窗
  `notify::is-active`，"激活过且失去激活"即关闭（门控防 WM 不激活
  utility 窗口的误判）；组合框下拉为 menu 型窗口不抢激活（不会误关）；
  面板抓取保留（Esc 路由仍需要）。约 20 行。
- [ ] 详情栏追加节气标记
- [ ] **节气数据全量 1900–2100**（原阶段 5 后期计划）：官方逐年发布增补（2029 起每年重跑 tools/gen-solar-terms.py）或经已验证的寿星算法生成（192/192 官方对照背书），届时定
- [ ] **阶段 4 暂缓人工验证**（原"后期验证"，2026-11-09 用户决定合并至此集中执行）：B-5 弹窗时钟停转观测（powertop 或结构性认可）+ xfconf-query 手工操作项（C-5 布局串、D-7 配置显示、E-3 手工条目、J-1/L-1 相关检查）

**本轮交付 = 阶段 0–2（完整基础版）**；阶段 3/4 为后续里程碑。

## 5. 验证清单

> **人工验证清单命名约定（2026-11-07）**：每个阶段一份
> `docs/manual-test-checklist-stage<N>.md`（阶段 3 =
> manual-test-checklist-stage3.md），阶段验收完成后冻结归档；验证状态
> 跟踪规则（打勾/承接链接）见 stage3 文件头，后续阶段沿用。

- `meson setup --prefix=$HOME/.local build && meson install -C build`
- `xfce4-panel -r` 重载 → "添加插件"列表出现 Calendar
- 手测：时间显示 / 主格式切换 / tooltip 另一格式 / 点击弹窗开关与定位 / 设置重启面板后保留 / 多实例互不影响 / `LANG=zh_CN` 界面中文
- 当前会话非 Xfce 时，改用嵌套 X（Xephyr + xfwm4 + xfce4-panel）验证

## 6. 关键参考

- xfce4-panel 源码 `panel-plugins/clock/clock.c`（格式、tooltip、日历弹窗、设置模式范本）
- xfce4-datetime-plugin（GtkCalendar 弹窗参考）
- libxfce4panel / libxfce4ui / xfconf 头文件（以系统安装版本为准）
