# xfce4-calendar-plugin 设计文档

> 版本 v1.0（2026-11-04）｜状态：待用户确认
> 配套文档：[requirements.md](requirements.md)（需求）、[plan.md](plan.md)（计划）

## 1. 总体架构

插件以共享库 `libcalendar.so` 形式被 xfce4-panel 加载进面板进程，遵循 libxfce4panel 插件 API。

```
xfce4-panel (GTK3 进程)
 └─ libcalendar.so
     └─ plugin.c  ——— 插件入口：注册 / 生命周期 / 多实例
         │
         ├── PanelButton      面板按钮视图（时间文本、tooltip）
         │     └─ core/clock  时间源（tick 定时器）
         │     └─ core/format 格式引擎（预设 + strftime）
         │
         ├── CalendarWindow   点击弹出的日历窗口
         │     └─ 阶段1 GtkCalendar → 阶段3 CalendarGridView（自绘）
         │     └─ features/*  provider 贡献的内容（传统历法、世界时钟）
         │
         ├── SettingsStore    xfconf 读写（channel + 每实例 property base）
         │     └─ SettingsDialog  设置对话框（XfceTitledDialog）
         │
         └─ features/         可插拔功能模块（阶段 3 起）
               └─ CalendarFeature 接口
```

**数据流**：`core/clock` 每 tick 发出信号 → PanelButton 与 CalendarWindow 各自用 `core/format` 渲染；设置改动 → SettingsStore 写 xfconf → store 发出 changed 信号 → 视图即时更新；面板重启 → construct 时从 xfconf 读回。

## 2. 目录结构与模块职责

```
xfce4-calendar-plugin/
├── meson.build                  # 构建（deps: gtk+-3.0, libxfce4panel-2.0, libxfce4ui-2, libxfconf-0）
├── data/
│   └── calendar.desktop.in      # 插件描述（X-XFCE-Module=calendar, X-XFCE-Unique=false）
├── panel-plugin/                # 面板侧：入口 + 视图 + 设置
│   ├── plugin.c                 #   注册与生命周期（construct / mode / size / free / save / configure）
│   ├── panel-button.{c,h}       #   面板按钮 widget
│   ├── calendar-window.{c,h}    #   弹窗日历窗口
│   ├── settings-store.{c,h}     #   设置模型（对象属性 ↔ xfconf 同步）
│   └── settings-dialog.c        #   设置对话框
├── core/                        # 与面板无关的核心工具
│   ├── clock.{c,h}              #   时间源：tick 定时器 + "tick" 信号
│   ├── format.{c,h}             #   格式引擎：预设定义、strftime 渲染
│   └── timezones.{c,h}          #   IANA 时区枚举（阶段 4 使用）
├── features/                    # 可插拔功能（阶段 3 起）
│   ├── feature-provider.h       #   统一接口定义 + 注册表
│   ├── traditional/             #   传统历法 provider（ICU 后端 + 内置农历）
│   └── worldclock/              #   世界时钟 provider
├── po/                          # gettext（LINGUAS / POTFILES.in / *.po）
├── docs/                        # 本目录
└── README.md
```

## 3. 关键设计

### 3.1 插件注册与生命周期
- 入口使用 libxfce4panel 宏：`XFCE_PANEL_PLUGIN_REGISTER_FUNCTION(calendar_construct)`。
- `calendar_construct(XfcePanelPlugin *)` 创建实例对象 `CalendarPlugin`，持有全部状态（设置模型、视图、弹窗），并连接面板回调：`size-changed`、`mode-changed`（横/竖排）、`orientation-changed`、`configure-plugin`（设置入口）、`save`（退出前落盘）、`free-data`（销毁）。
- 多实例：desktop 文件 `X-XFCE-Unique=false`；每个实例独立构造，互不共享状态。
- **移除实例（2026-11-08 用户需求，已核对面板源码）**：用户从面板移除插件 → 面板先发 `removed` 信号（插件自清机会）→ 随后对 `/plugins/plugin-N` **递归 reset**（`panel-application.c` `panel_application_plugin_delete_config`，含字符串数组）并删 rc 文件 → **实例配置自动清除、重新添加即默认设置**；前提 = 插件设置存于面板频道（§3.7 迁移后自动满足，插件零清理代码）。面板正常退出/重启不走此路径，设置照常保留。插件在 property base 之外的数据仅有用户节日数据目录 `~/.config/xfce4-calendar-plugin/festivals/`（§3.15，2026-11-08 用户指定）——跨实例共享、面板清理范围之外、插件亦不清理 → 不随移除丢失。
- 具体宏与回调签名以系统安装的 `libxfce4panel` 头文件为准（实现时对照）。

### 3.2 时间源（core/clock）
- `GDateTime` 取当前时间；`g_timeout_add` 定时，**每次触发后按墙钟重新计算延迟**：秒模式对齐整秒边界、分模式对齐整分边界（自校正，不受启动相位与系统挂起影响）。
- 间隔策略：格式串含秒字段 → 1000ms，否则 60000ms；设置强制覆盖优先。
- **毫秒算术注意**：分钟内毫秒数必须用整数秒 `g_date_time_get_second` × 1000 + 微秒/1000；`g_date_time_get_seconds` 含小数秒，重复叠加会下溢 guint（阶段 1 已踩坑，见提交历史）。
- 发出 `tick(GDateTime*)` 信号；PanelButton 订阅重绘（弹窗侧 2026-11-07 批次 I 起无时间行；阶段 4 世界时间模块自建 CalClock——本地行秒级、城市行分钟对齐，§3.20）。
- 弹窗未打开时不订阅 tick，避免无谓刷新。
- 实测（2026-11-04，两实例并行 5 分钟）：每实例 PSS ≈ 8MB（外部 wrapper 进程的 GTK 基线 + 极小插件本体），CPU 累计低于 ps 的 10ms 计量粒度（tick 成本为 µs 级）；为全系统最轻的面板插件进程（对比 whiskermenu 12.4MB、docklike 32.3MB）。外部 wrapper 进程换取崩溃隔离，符合 N6。

### 3.3 格式引擎（core/format）
- 预设定义表（id、显示名、格式串、本地化显示名）：

| 预设 | 格式串 | 示例 |
|------|--------|------|
| 24h | `%H:%M` | 09:41 |
| 12h | `%I:%M %p` | 09:41 AM |
| 带秒 | `%H:%M:%S` | 09:41:05 |
| 日期+时间 | `%Y-%m-%d %H:%M` | 2026-11-04 09:41 |
| 自定义 | 用户输入 | — |

- 渲染用 `g_date_time_format()`（支持 strftime 子集）；非法格式串显示原样并回退默认预设。
- 预留扩展点：阶段 3 可在渲染前替换 token（如 `%lunar` 占位），供自定义格式引用传统历法（本期不做）。

### 3.4 悬浮提示（tooltip）
- 纯文本 tooltip（`gtk_widget_set_tooltip_text`，避免格式串输出中的标记字符破坏 markup）；内容 = tooltip 格式串渲染结果（默认 `%Y-%m-%d %A %H:%M:%S`）。
- **悬浮期间独立时间源**（对照时钟插件 enter/leave notify）：鼠标进入按钮时启动 tooltip 专属 CalClock（间隔由 tooltip 格式是否含秒决定，含秒 1s），离开即销毁——不悬浮零开销；tooltip 秒数每秒跳动。
- 开关关闭时不设置 tooltip；开启与格式修改后立即渲染一次。

### 3.5 弹窗日历（calendar-window）——两栏模块化面板
- 窗口：`GtkWindow`（popup 式），内容为**左右两栏、栏内上下堆叠的模块面板**（用户要求，见 §3.19）：
  - **左栏默认**：月历模块（6×7 网格，§3.14）；
  - **右栏默认**（自上而下，2026-11-08 用户定稿）：世界时间（§3.20）→ 日期详情（公历+星期 / 传统历法，合并模块 date-detail）→ 节日信息 → （未实现占位：天气……）。
  - 弹窗定位（2026-11-07 批次 O 定稿）：手工计算——以面板
    `xfce_panel_plugin_position_widget` 结果为基线，水平中点对齐按钮中点
    并夹取屏幕边界；`popup_window()` 返回后同步定位（首次弹出无闪位），
    摘除面板排队的重定位 idle；configure-event 空闲自愈后续扰动（X11；
    Wayland 移动为 no-op，定位由面板规则接管，局限已记录）。
    注：`gdk_window_move_to_rect` 原生锚定在本插件窗口上实测无效
    （批次 N-2 用户验证仍左对齐），已弃用。
  - 栏容器用 `GtkPaned`（~~分隔条可拖调宽度，位置按实例持久化~~
    **2026-11-07 用户调整：分隔条禁拖、两栏恒等宽**，paned-position
    持久化随之废弃不再恢复；后期设计完善后如需恢复再开放）。
- 模块位置可自定义（设置对话框"日历布局"区块调整，见 §3.19）；弹窗内拖拽列为后续增强。
- 定位：对照面板内置时钟插件 `clock.c` 的弹窗做法——由 `XfcePanelPlugin` 的几何计算锚点，屏幕边缘自动翻转。
- 关闭：grab 失焦（点击外部）、`Esc` 键、再次点击部件。
- 多实例：每个插件实例持有自己的 CalendarWindow，按需创建、关闭即销毁。

### 3.6 功能 provider 与弹窗模块框架（阶段 3 启用）
```c
/* 弹窗模块：provider（或核心）向两栏面板注册的可摆放单元 */
typedef struct
{
    const gchar *module_id;       /* "month-grid" / "gregorian-detail" / "traditional-detail" / "festival-info" / "world-clock" / ... */
    const gchar *title;           /* 模块标题（本地化，NULL=无标题，如月历） */
    const gchar *default_column;  /* "left" / "right"：未出现在用户布局时的默认栏 */
    gint         default_order;   /* 同列默认顺序（未出现在用户布局时追加到同序模块之后） */
    GtkWidget *(*create) (CalSettingsStore *store);
    void       (*update) (CalSettingsStore *store, GtkWidget *widget, GDateTime *selected);
} CalPopupModule;

typedef struct _CalFeature CalFeature;
struct _CalFeature
{
    const gchar *id;              /* "traditional" / "worldclock" / ... */
    const gchar *display_name;    /* 本地化显示名（设置区块标题） */
    const CalPopupModule *(*get_popup_modules) (gsize *n);        /* 该功能贡献的模块集 */
    gchar     *(*get_day_text)          (CalSettingsStore *store, GDateTime *day); /* 网格每日格副行文本 */
    GtkWidget *(*create_settings_block) (CalSettingsStore *store);   /* 设置对话框内容块 */
};
```
- **模块来源**：核心贡献 2 个（`month-grid` 左 0、`date-detail` 右 1——2026-11-07 批次 I 由 gregorian-detail+traditional-detail 合并）；阶段 4 worldclock 贡献 `world-clock`（右 0，§3.20）；traditional 原贡献 `festival-info`（右 2）——**阶段 7 批次 E（2026-11-14）撤销并并入 date-detail**（节日命中行），框架保留多模块扩展位。
- 注册表：`features/features.c`（阶段 3 注册 traditional，阶段 4 追加 worldclock）。
- 核心只认接口：弹窗按布局把各模块 widget 装入左右两栏；网格选中日/翻月变化 → 依次调用各模块 `update`。
- 新功能 = 新增子目录实现接口（含模块表）+ 注册一行，不修改核心；**未来天气/日程等即新 provider + 新 module_id**。

### 3.7 设置存储（xfconf）
- **Channel（2026-11-08 起迁移，用户确认）**：面板标准频道 `xfce4-panel`（内置插件同款，clock.c 经 `panel_properties_bind` 亦写此频道）——store 以 `xfconf_channel_new_with_property_base ("xfce4-panel", xfce_panel_plugin_get_property_base (plugin))` 绑定 `/plugins/plugin-N/` 子树。**迁移动机 = 用户需求"从面板移除日历后清除对应实例配置，重新添加使用默认设置"**：面板移除插件时对自身频道 `/plugins/plugin-N` 递归 reset（`panel-application.c` `panel_application_plugin_delete_config`，含字符串数组）并删 rc 文件——专属频道 `xfce4-calendar-plugin` 不在面板清理范围（弃用；存量配置不迁移，用户重新自定义一次，与新增实例行为一致）。面板正常退出/重启不走此路径，设置照常保留（阶段 1–3 手测已实证）。
- 每实例前缀：`xfce_panel_plugin_get_property_base(plugin)`（形如 `/plugins/plugin-3`），实例间互不影响。
- 属性表（阶段 0–2）：

| 属性 | 类型 | 默认值 |
|------|------|--------|
| `format` | string | `%H:%M` |
| `interval` | uint | 0 = 自动（含秒 1s / 否则 60s） |
| `tooltip-enabled` | bool | true |
| `tooltip-format` | string | `%Y-%m-%d %A %H:%M:%S` |

- 阶段 3 追加：`traditional-calendar`、`week-start`、`day-text-priority`、`popup-layout`（**阶段 4 升级 v2 编码**，见 §3.19）、`paned-position`（见 §3.12；原 `traditional-enabled` 已合并入下拉取消）；阶段 4 追加：`worldclock-entries`（**单字符串**，元素 `名称|时区 id` 以换行符分隔——批次 J 由字符串数组改定，见 §3.20）、`worldclock-per-row`（int，1|2，默认 1）。
- SettingsStore 为 GObject，属性与 xfconf 双向同步；视图只连 store 信号，不直接碰 xfconf。

### 3.8 设置对话框
- `XfceTitledDialog`（libxfce4ui），入口：部件右键菜单"属性"→ `configure-plugin` 回调。
- 阶段 2"外观"页：格式预设下拉 + 自定义格式输入框、刷新间隔、tooltip 开关 + tooltip 格式。
- 阶段 3 追加：
  - **"传统历法"区块（provider 贡献）**：**单个下拉合并开关与选择**（用户要求）——第一项"无"=关闭，其余项=农历（内置）/农历（ICU）/佛历（ICU），ICU 项仅探测可用时显示；
  - **"副行优先级"列表**：类别顺序上移/下移，实时写 xfconf（农历日名兜底项不进列表）；
  - **"周起始"**：周一/周日下拉。
- 阶段 4 追加：**"世界时间"区块（provider 贡献，§3.20）**——三列列表（名称/IANA 时区/UTC 偏移量）+ 符号按钮（添加 +、删除 −、上移 ↑、下移 ↓）+ 添加对话框（名称 / 区域+城市双下拉：手输仅筛选、点选候选确定 / UTC 只读行）；**"日历布局"区块改造（§3.19 v2）**——每行加显示复选框（未勾选 = 弹窗不构建该模块、不刷新），未实现模块（天气）占位置灰不可勾选。
- 所有控件改动立即写入 SettingsStore（即时生效），对话框无独立确定/取消回滚语义（与面板插件惯例一致）。
- **生命周期（方案 A：关闭即销毁，用户确认）**：所有者把指针槽位（`&plugin->dialog`）交给对话框对象；GTK 任意销毁路径（关闭按钮/标题栏 ×/所有者主动 destroy）统一汇入 destroy 回调——**先回置 `*owner = NULL` 再释放自身**，顺序与单次释放由单点回调保证。所有者侧 free_data 仅经 `cal_settings_dialog_free` → `gtk_widget_destroy` 触发同一回调。

### 3.10 传统历法：双后端 + 日文本源链（阶段 3；节气为预留扩展点）

**后端接口**（`features/traditional/trad-backend.h`，并列注册）：
```c
typedef struct { gint year, month, day; gboolean leap_month; gint month_days; } CalTradDate;
typedef struct
{
    const gchar *id;           /* "lunar-zh" / "icu:islamic-umalqura" / ... */
    const gchar *display_name; /* 本地化，含来源标注：农历（内置）/ 伊斯兰历（ICU） */
    gboolean (*convert)      (const struct _CalTradBackend *, GDateTime *day, CalTradDate *out);
    gchar    *(*format_day)    (const struct _CalTradBackend *, const CalTradDate *);
    gchar    *(*format_detail) (const struct _CalTradBackend *, const CalTradDate *);
} CalTradBackend;
```
- **内置农历**（`chinese-lunar.c`）：**运行时纯自算、零依赖**（独立源码模块的本意）——自己的压缩年表（每 guint32：闰月 4b + 各月大小位 + 闰月大小 1b）+ 换算代码（查表累加 + 干支生肖数学推算），基准 1900-01-31=正月初一，覆盖 1900–2100。**年表数据由 `tools/gen-lunar-table.py` 离线一次性从寿星算法（lunar-python）生成**（阶段 7 批次 F 换源，2026-11-14 用户定稿：ICU 新月近似与紫金山官方编算在 12 个农历年份分歧——实测 417/73384 天，置闰与月首漂移，含 2027 春节 ICU=02-07 vs 官方 02-06；寿星与官方对齐，节气对照 240/240、2026/2027 春节与法定假日数据互证；原 ICU 来源与生成器 `gen-lunar-table.c` 待批次 G 移除）：开发期数据来源更换，运行时仍与 ICU 无关；数据可信度由生成来源背书 + meson test 逐日比对寿星 oracle 样本（tests/lunar-oracle-sx.txt，每月初一/十五/月末 7458 行）。
- **ICU 后端**（`icu-backend.c`）：**运行时可选依赖（用户要求的能力探测）**：
  - 编译期只用 ICU 头文件（meson `partial_dependency`，仅 include 不链接）；运行期 `g_module_open` 动态加载 `libicui18n`（候选 soname 列表逐一探测：.78/.77/…/无版本号），`g_module_symbol` 解析所需函数指针（ucal_open/ucal_setDate/ucal_get/ucal_close/udat_* 等少数几个）。
  - 探测时机：插件 construct 时一次，缓存结果。
  - **不可用时的降级**（用户要求）：设置下拉中不显示任何 ICU 历法项；若 xfconf 中已存的 `traditional-calendar` 是 ICU 历法 → 自动回写为 `none`（即关闭）；日历界面不显示该历法信息。内置农历不受影响（纯静态数据表）。
  - 首批 ICU 历法（用户确认缩减）：**chinese（ICU 农历，与内置农历并列可选）、buddhist（佛历）**；islamic-umalqura/hebrew/persian 接口已支持，后续按需加注册行即可。

**日文本源链（分类化 + 多国家 + 用户可调优先级，阶段 3）**：
```
分类源注册表（每源带类别 id + 本地化显示名 + 可选 region 提示，可随时新增）：
  类别 id 约定 <region>-<type> 形式，示例（仅示例，具体类别与名称实现时随数据模块注册确定）：
    chinese-traditional-festival（中国传统节日）
    chinese-modern-observance（中国现代节日）
    chinese-statutory-holidays（中国法定假日）
    chinese-solar-term-hko（中国节气，HKO 官方数据，阶段 5）
    chinese-solar-term-sx（中国节气，寿星算法全量，阶段 7 批次 C——
      双源并存由用户在优先级列表自行选择；文件名字典序使寿星默认紧随
      HKO 之后）
  + lunar-day（农历日名，固定兜底，不进排序）
        ↓
优先级解析：按设置项 day-text-priority（类别 id 有序列表）排序逐源询问，
第一个命中者决定副行文本；未列出的类别按注册默认排序排在列表之后
        ↓
默认优先级：由已注册类别声明的默认排序生成（不硬编码于文档/代码常量之外）；
用户在设置中调整后以用户为准
```
- 每个源实现 `gchar *(*get_text) (GDateTime *day)`；命中返回文本（= 命中条目简称 sname，缺省回退 name，§3.15），未命中返回 NULL。
- **多国家框架**（用户要求）：节日数据按 国家/类别 组织为独立可注册单元；新增一个国家的节日类型 = 新数据模块 + 注册类别；类别可携带 region 提示，为将来"按用户区域默认收录对应国家节日"预留（策略实现时定）。
- **新节日类型 = 新数据表 + 注册一个源（带新类别 id 与默认位置）**，优先级列表自动出现该项；阶段 5 节气落地时零迁移。
- **同日多命中**：副行显示优先级最高者的**简称**（sname，缺省回退 name）；详情栏节日行（批次 E 并入 date-detail）显示全部命中（每节日一行）。
- **节日源与"用户选中的传统历法后端"解耦**：农历类节日始终用内置农历换算判定（即使用户副行选了其他历法）。
- **节气**（阶段 5）：新增 `solar-terms.c` 实现 `solar_term_for_day()` 注册即可；数据选型（天文算法 vs 年度数据表）届时定。

**详情与节日信息模块**（traditional 贡献两个弹窗模块，右栏）：
- `traditional-detail`：选中日的 `format_detail`（如"丙午年（马）十月初九"）+ 命中节日时追加"· 节日名"。
- `festival-info`（标题"节日信息"；2026-11-08 由 `special-days` 更名；**阶段 7 批次 E（2026-11-14）撤销——板块并入核心 date-detail 的节日命中行**，存量布局串旧 id 被忽略）：选中日命中的**所有类型**条目逐行列出（类别标注：`传统节日 · 中秋`、`法定假日 · 休` 等），无命中显示"—"（用户要求"所有类型节日信息"；中文"节日信息"自然涵盖节气）。**带时刻条目显示格式（2026-11-09 用户定稿，符号经讨论选定）**：`节日类型·节日全名 (HH:MM[:SS])`（如 `节气·立春 (04:27:36)`）——名称紧跟类别保持与普通条目同位对齐，时刻以**半角圆括号**附注行尾（补充信息标准标点、纯 ASCII 数字用半角最紧凑；名称在前时刻在后保证混排列表扫读一致，且名称+时刻为完整语义单元）；有 `second` 键显示 `HH:MM:SS`、否则 `HH:MM`；普通条目仍为 `节日类型·节日全名`。副行/tooltip 不变（时刻不进副行）。

### 3.11 自绘日历网格（`calendar-grid.{c,h}`，替换 GtkCalendar）
- 结构：星期表头（周起始由设置决定，周一/周日）+ 6×7 格（GtkGrid，每格双行小部件：日号 + 副行文本）；邻月日期灰显补齐。
- 顶部导航：`‹ 年月 ›`；今日高亮、选中日高亮、周末红字。
- 选中日变化 → 通知各 provider `update_popup_content`。
- `week-start` 设置变化 → 关闭中的弹窗下次打开生效；打开中则重建网格（廉价）。

### 3.12 设置项追加（阶段 3）

| 属性 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `traditional-calendar` | string | `none` | **开关与选择合一（用户要求）**：`none`=第一项"无"（关闭）；选其他历法即开启。ICU 不可用时下拉不显示 ICU 项，已存的 ICU 值自动回写 `none` |
| `week-start` | int | 0（周日，**国际通用默认**，下拉框第一位） | 日历网格周起始：0–6 任意一天（0=周日…6=周六，与节日条目 `weekday` 键同一刻度）；设置 UI 为 7 项下拉，顺序=周日、周一…周六 |
| `day-text-priority` | string | 空（空 = 全部类别启用、按注册默认排序） | **类别筛选 + 排序**（用户要求）：逗号分隔的类别 id 有序列表——列表中=启用（位置即优先级），不在列表中=停用；类别清单启动时从数据文件动态发现（含用户自建类型）。**UI**：启用/停用双列表（带滚动条），中间一列四按钮：上/下移=启用列表内排序，左/右移=启用/停用切换（用户确认） |
| `popup-layout` | string | ""（空=内置默认布局） | 弹窗两栏模块布局编码（§3.19） |
| `paned-position` | int | -1（自动） | 弹窗左右栏分隔条位置（**已废弃**：分隔条禁拖，存量值不再恢复） |

- 注：原 `traditional-enabled` 独立开关取消（合并进下拉），阶段 3 未发布故直接改 schema。

### 3.13 多语言（i18n）
- gettext：`GETTEXT_PACKAGE=xfce4-calendar-plugin`；`po/LINGUAS`（首批 `zh_CN`）、`po/POTFILES.in`。
- meson `i18n` 模块：`i18n.gettext()` 合并 pot；desktop 文件用 `i18n.merge_file()` 本地化。
- 面板"添加插件"列表中的显示名/注释来自 desktop 文件，同样可翻译。
- 阶段 3 新增翻译串：节日名、历法显示名、设置区块标题（"传统历法"、"周起始"）、星期表头（取自 locale 的 %a 生成，不硬编码）。

### 3.14 日历网格交互细节
- 鼠标：单击格=选中该日（含邻月灰显日，选中后跳转该月）；滚轮上/下=上/下一月；顶部 `< 年月 >` 导航——`◀`/`▶` 翻上月/下月（2026-11-07 由 ‹› 更换为常规字号实心三角），导航行右侧**"今日"按钮**（点击切回当前月并选中当天）；**点击年月字符串弹出年月选择器**（用户确认）：并排两个 GtkSpinButton（2026-11-14 改版定稿，替代原双下拉——手动输入 + 滚轮/右侧内嵌上下箭头步进 ±1、键盘 ↑/↓ ±1、PageUp/PageDown ±10；月份显示 1–12，输入前置零合法并自动规范化；边界钳制无联动进位；年份 1900–2100 = 农历表范围；非法输入（非数字/非整数/越界）实时 error 红框 + 悬停范围 tooltip（非数字字符键入/粘贴被控件 numeric 过滤，红框实际覆盖空/越界）；应用仅回车/确定（且两框输入均合法），非法时无效（红框保留）；失焦/键盘/箭头步进遇非法文本（空/越界）原生钳制到有效范围最近边界（默认 ALWAYS 策略），滚轮经 scroll-event 接管先提交再步进（批次 A2，与其他步进源一致）；取消/Esc/点击选择器外 = 收起不应用），打开时重置为当前显示年月并聚焦年份框，下方"确定/取消"按钮——确定在两框输入均合法时切换到所选年月并关闭、取消保持原样，两者点击后均关闭选择器回到月历（`Esc` 亦可关闭）。
- 每格 tooltip（2026-11-07 结构定稿）：每项一行——①完整公历（YYYY-MM-DD 星期）
  ②完整传统历法描述（如适用）③命中节日（合并一行，", "分隔）；无则省略。
- 键盘导航（方向键/PageUp-Down）：列为后续小增强，v1 不做。
- 双击：v1 无特殊动作。
- 性能：翻月一次性批量换算当月 42 格（农历表查表+累加，µs 级），不做跨月缓存；弹窗打开期间时钟 tick 不触发网格重绘（仅选中变化/翻月重绘）。
- **颜色模型（预留，用户要求）**：每格先推导**日期类别**——普通工作日 / 双休日 / 法定休息日（rest=true 命中，含正日）/ 调休上班日（rest=false 命中）——再按"类别→颜色"映射渲染；v1 映射=主题默认（周末红，调休上班日不做周末红处理避免红字"班"）。后期设置项（备选方案）：各类别自定义颜色或整套法定假日配色方案——届时只扩设置 UI 与颜色映射表，渲染逻辑零改动。

### 3.15 节日数据组织（**外部数据文件 + 动态加载**，用户确认；类别 id 与名称实现时随模块注册确定）

**存储形态**：节日/假日数据外置为 KeyFile 格式数据文件（GLib 原生，零新依赖），**编译不入插件**；内置农历年表仍为代码内静态数据（算法数据，非节日数据，不外置）。
**格式选型理由**：数据量几十 KB、用户手工编辑是第一需求、覆盖合并与热重载——KeyFile 全部最优（用户可任意文本编辑器直改、零新依赖、XDG 分层天然）；SQLite 的事务/大查询/并发优势在本负载用不上，且二进制不可手编；JSON 需新依赖且对用户编辑不友好。存储形态由 `get_text(day)` 接口隔离，将来数据量或需求升级（如在线订阅）可加 SQLite 等其他数据源后端，链与 UI 不动。

**文件格式**（KeyFile，三类节名——`[general]` 类型定义、`[item/<节日id>]` 条目、隐藏节；用户与 AI 共同设计定稿）：
```ini
# ── 文件一：节日库（系统内置随插件安装；用户可仿照创建——[general] 即定义新节日类型，与内置类型同等地位）
#    文件名推荐 = 类型 id（chinese-traditional-festival.conf），加载以 [general].id 为准、不依赖文件名
#    注意：注释仅 '#' 且须独占一行，键值行严禁尾随注释（见下方"目录与加载"）
[general]
id = chinese-traditional-festival
# 类型 id：约定 <region>-<type> 形式，不含 "/"（用户创建的类型同样适用）
name = Chinese Traditional Festivals
# 本地化键：g_key_file_get_locale_string 原生支持
name[zh_CN] = 中国传统节日

# item/<节日id>：单文件内唯一（GKeyFile 同名组合并的硬约束）
# 命名约定：命名日 = <base>-N（N=序号，见下方"条目命名约定"）
[item/chunjie-1]
name = 春节
name[zh_CN] = 春节
# 历法 id：gregorian / lunar / 运行时注册的 icu:* 等
type = lunar
month = 1
# 有 day → 按日期匹配
day = 1

[item/chuxi-1]
name = 除夕
type = lunar
month = 1
# 相对基准日的天数偏移（缺省 0=当天；正=向后 N 天，负=向前 N 天；跨年自动正确）→ 除夕
day = 1
count = -1

# 简称键 sname（可选，支持 locale，如 sname[zh_CN]）：月历网格副行与网格 tooltip
# 节日行显示，缺省回退 name。适合名称较长的节日（如国际性节日数据文件中的
# sname = 🌿、sname[zh_CN] = 湿地日）；date-detail 节日行仍显示全名 name

# ── 文件二：年度安排（年度文件命名 = <类型id>-<年份>.conf，同类型多文件自动合并；year 为条目缺省继承）
[general]
id = chinese-statutory-holidays
# 类型 id 不带年份（避免类型列表逐年膨胀）；年份体现在文件名与条目 year
name = Chinese Statutory Holidays
name[zh_CN] = 中国法定假日
year = 2026

[item/2026-05-rest]
name = 休
type = gregorian
month = 5
day = 2
# 可选：闭区间结束（一条表达多天，如连休）
end-month = 5
end-day = 5
# true=休 / false=调休上班（班）；两种写法解析等价，推荐 true/false
rest = true

[item/mother-day]
# 有 weekday → 按星期匹配（用户可自行添加母亲节/父亲节/感恩节等）
name = 母亲节
type = gregorian
month = 5
# 0=周日 … 6=周六
weekday = 0
# 星期模式：第 2 个出现；缺省 0 = 每次出现；负数 = 倒数第 N 个
count = 2

# ── 文件三：custom.conf（用户专用，固定最高优先级，不进设置的类型列表）
# 条目格式同上，但无 enabled 键（要删就删条目）；永不被隐藏（见隐藏机制）
[item/my-birthday]
name = 我的生日
type = gregorian
month = 7
day = 15

# ── 隐藏条目（可写在任何用户数据文件中；enable 必填——缺省视为无效节并警告，强制显式防误用）
# 含 "/"：隐藏指定类型中的指定节日（含启用的用户自建类型；custom.conf 条目免疫）
[chinese-traditional-festival/chuxi]
# false=隐藏；true=恢复显示（撤销隐藏）
enable = false

# 不含 "/"：隐藏所有启用类型中的同名节日
[christmas]
enable = false

# 年度条目：不带 year = 隐藏所有年份的同 id 条目
[chinese-statutory-holidays/yuandan-rest]
enable = false

# 带可选 year（列表）= 只隐藏指定年份的匹配条目
[chinese-statutory-holidays/yuandan-rest]
enable = false
year = 2023, 2025, 2026

# 尾部通配 = 隐藏该类型下所有前缀命中条目（如各年调休日）
[chinese-statutory-holidays/labor-work-*]
enable = false
```
- **键速查**：通用 `name(+locale)`、`sname(+locale，可选——仅月历副行，缺省回退 name)`｜按日期（有 day）：`type` `year`(继承) `month` `day` `end-month/end-day` `count`(缺省0=当天，正=向后N天，负=向前N天) `leap` `rest`｜**带时刻（可选，2026-11-09 用户要求新增）**：`hour` `minute` `second`（key 存在即"带时刻"条目，date 匹配仍按整天；`minute`/`second` 须与 `hour` 同现，缺省补 0；非法组合/越界 → 该条目警告+剔除。用例：节气交节时刻、未来用户自定义带时刻日程）｜按星期（有 weekday）：`type` `year` `month` `weekday` `count`(缺省0=每次，正=第N个，负=倒数第N个)｜**匹配模式与 count 语义由键组合隐含**（day→日期、weekday→星期）｜**未知键忽略**（前向兼容）。
- **简称 sname（2026-11-08 用户要求新增）**：可选键，与 name 同样支持 locale（`g_key_file_get_locale_string`，本地化解析时机同 name）；用于**月历网格副行与网格 tooltip 节日行**（2026-11-08 用户调整：tooltip 中节日也优先 sname）——date-detail 节日行仍显示全名 name；条目无 sname 键时**加载期即回退 name**（命中结构两字段均保证非空）。所有条目来源可用（内置类型/用户自建类型/custom.conf/年度法定条目）。**允许使用表情字符**（用户同日授权；渲染依赖系统 emoji 字体如 Noto Color Emoji，缺失时降级显示，数据自决）。动机：国际日等全名较长、副行空间有限；UN 无官方缩写（2026-11-08 已核实），简称由数据自行定义。
- **id 规则**：类型 id、节日 id 均不含 "/"；节日 id 单文件内唯一（GKeyFile 同名组合并覆盖的格式硬约束——冲突仅存在于这一层）。跨文件同类型 id 自动合并为一个类别；同 `<类型id>/<节日id>` 复合键的条目共存不冲突（各按日期生效）——id 不是内存数据集的主键，仅作为隐藏匹配的标签；隐藏键同名 = "全部命中"（设计语义）。**年度条目编写约定（随年份粒度机制更新）**：同一条目跨年使用相同 id（配合隐藏节 year 键实现单年/全部年份两种粒度，见"隐藏与覆盖机制"）；id 含年份的写法亦合法（等于唯一 id 的普通条目），但不推荐。
- **custom.conf**：仅用户目录下识别该固定文件名；其条目默认最高优先级、无 enabled 键、**免疫隐藏条目**，date-detail 节日行中标注"自定义"。

**目录与加载（XDG 两级，扩展名统一 `.conf`；注释：仅 `#` 且须独占一行——GLib 2.84+ 已移除 `;` 注释与行尾注释支持，键值行尾文字会被并入值，数据文件编写时严禁）**：
- 系统级：`$datadir/xfce4-calendar-plugin/festivals/`（随插件安装的首批数据：`chinese-traditional-festival.conf`、`chinese-modern-observance.conf`、`chinese-statutory-holidays-2026.conf` 等）
- 用户级：`~/.config/xfce4-calendar-plugin/festivals/`（**2026-11-08 用户指定迁移**：手工编辑的节日数据属配置而非程序数据，按 XDG 语义归配置目录；**末层目录名与内置数据目录 `$datadir/xfce4-calendar-plugin/festivals/` 同名**（用户要求一致）；该目录在面板移除插件的清理范围之外——面板只清自身频道 property base 与 rc 文件——插件亦不做清理，**多实例共享、移除不丢**。原 `~/.local/share/xfce4-calendar-plugin/festivals/` 弃用，**首次运行一次性自动迁移**：旧目录存在且新目录不存在 → 整体移动（含模板与用户文件）。**首次运行创建模板文件**：`custom.conf.template`——隐藏写法与自定义条目示例；`new-festivals.conf.template`——新建节日类型的完整范例（**2026-11-08 由 new-special-days.conf.template 更名**）；用户复制为 `.conf` 或去掉 `.template` 后缀即生效；插件升级不覆盖已有用户文件）
- **加载器仅读 `*.conf`**，`.template` 模板文件完全不被解析（用户确认，彻底避免误读）
- **空类型不入列表**：解析后既无节日条目也无隐藏条目的类型，不进入设置的类型列表（用户自建与应用预设同等适用——类型文件被删空后列表不留空壳）；custom.conf 为特殊源，不适用此规则
- `GFileMonitor` 监视目录，`*.conf` 文件变更热重载，副行/详情即时刷新
- 容错：格式错误文件警告+跳过；引用未知历法/类别跳过条目+警告；绝不影响运行

**隐藏与覆盖机制（用户确认的模型）**：
- **隐藏是唯一原语**：`[<类型id>/<节日id>]`（精确到类型）或 `[<节日id>]`（所有启用类型中的同名节日）节即把匹配条目从数据集剔除（副行与 date-detail 节日行都不再显示）；`enable` 键**必填**（`false`=隐藏 / `true`=恢复显示），缺省视为无效节并警告——强制显式、防误用。
- **年份粒度（用户要求：单年、多年与所有年份都要支持）**：隐藏节支持可选 `year` 键，**值为逗号分隔的年份列表**——不带 year = 隐藏该复合键下**所有年份**的匹配条目；`year = 2026` = 仅隐藏 2026 年的匹配条目；`year = 2023, 2025, 2026` = 隐藏列表中各年（KeyFile 同名节会合并，多年必须用列表表达，不能写多个同名隐藏节）。配套约定：**年度条目跨年使用相同 id**（跨文件同复合键共存已定稿），年度文件编写只改 general.year 与日期。
- **尾部通配（用户要求：跨年隐藏 id 集不一致的条目组，如各年调休日 labor-work-1/2）**：隐藏节值允许**末尾 `*`**（前缀匹配）——`[chinese-statutory-holidays/labor-*]` 隐藏该类型下劳动节全部条目（正日+休息+调休，所有年份），`[labor-*]` 跨类型隐藏；个人节日统一 `my-*` 前缀可一条全隐。精确 id 写法不受影响；通配仅支持末尾。
- **条目命名约定（用户确认）**：命名日（节日正日，一个假期可有多个——如春节的除夕与春节）= `<base>-1/-2/…`（如 spring-1=除夕、spring-2=春节）；休息段 = `<base>-rest-N`；调休上班日 = `<base>-work-N`；通配 = `<base>-*`（**带分隔符 `-`**：防 base 名互含——`lab-*` 不会误匹配 `labor-1`）。
- **作用域**：系统内置类型与**启用的用户自建类型**均可被隐藏；`custom.conf` 条目免疫（防"隐藏春节+custom 替代条目同名"的死锁）。
- **覆盖 = 隐藏 + 重新添加**：想修改系统节日 → 隐藏它 + 在 custom.conf 正常写一条替代（custom 固定最高优先）。不设独立的"覆盖"机制。
- **用户自建节日类型与内置类型同等地位**：用户数据文件的 `[general]` 即定义新类型，自动出现在设置的类型列表中参与启用/停用/排序（custom.conf 除外——它不进列表、固定最高优先）。
- **解析顺序**：隐藏过滤 → custom 条目（固定最高；**custom.conf 无生效条目时不参与解析**，如刚生成的全注释模板）→ 启用类别按用户排序 → 农历日名兜底（未启用传统历法时无兜底）。

**限制（v1）**：数据文件中的名称显示原文不走 gettext；数据文件只引用已注册的历法与类别（用户自建类型经其数据文件注册）；内置农历年表为代码内静态数据（不外置）。

**首批数据内容**（随插件安装的内置数据文件，内容即原定清单）：
- **传统节日**（示例 id：chinese-traditional-festival）：春节(正月初一)、元宵节(正月十五)、龙抬头(二月初二)、端午节(五月初五)、七夕(七月初七)、中元节(七月十五)、中秋节(八月十五)、重阳节(九月初九)、腊八节(腊月初八)、北方小年(腊月廿三)、南方小年(腊月廿四)、**除夕(数据条目：type=lunar 基准正月初一 count=-1——对闰腊月、大小月均天然正确，属传统节日；可被用户隐藏)**。
- **现代节日**（示例 id：chinese-modern-observance）：元旦(1/1)、妇女节(3/8)、植树节(3/12)、劳动节(5/1)、青年节(5/4)、儿童节(6/1)、建党节(7/1)、建军节(8/1)、教师节(9/10)、国庆节(10/1)。
- **西方节日**（示例 id：western-observance）：情人节(2/14)、愚人节(4/1)、万圣夜(10/31)、平安夜(12/24)、圣诞节(12/25)。
- **法定假日**（示例 id：chinese-statutory-holidays）：年度安排数据文件（2026 年起逐年增补）：
  - **条目按"正日/休息段/调休日"拆分**（用户要求，节日可能落在休息段中间）：正日 = `<base>-N` 条目（name=节日名；**一个假期可有多个正日**——2026 春节假期含两个命名日：spring-1=除夕(2/16)、spring-2=春节(2/17)，休息段 spring-rest-1=2/15、spring-rest-2=2/18–23）；休息段 = `<base>-rest-N` 条目（name=Rest/休息，连续天用 end 键）；调休上班日 = `<base>-work-N` 条目（name=Work/上班）。通配 `<base>-*` 一次隐藏该假期全部条目；跨年同 id（符合年度条目约定）。
  - 副行文本：正日显示**节日名**（如 5/1 显示"劳动节"）、休息段显示"休息"、调休日显示"上班"——由数据直接表达，**无需"正日让位"的源内特判逻辑**（已从早期设计移除）。
  - 未录入安排的年份 → 该源静默返回 NULL，不视为错误。
  - 渲染细节：`rest=false` 的调休日若落在周末，网格不做红色周末处理（避免红字"班"）。
  - **数据已就位**：2026/2027 两年安排由用户提供（2026-11-06，星期自洽已校验），落盘为 `data/festivals/chinese-statutory-holidays-2026.conf`、`chinese-statutory-holidays-2027.conf`（task 3.5 直接安装）；2027 清明正日暂按 4/4（**待用户确认 4/4 或 4/5**）；后续年份按同格式增补新文件即可。
- **国际性节日**（id：international-days，**2026-11-08 用户新增内置类别**）：联合国国际日/世界日中的 **8 项**（用户自选：国际妇女节、国际劳动节、国际儿童节、世界卫生日、世界环境日、世界粮食日、世界水日、世界湿地日），全部公历固定条目（`data/festivals/international-days.conf`，英文名 = 官方名称）；**每项均配 sname 简称**（英文 locale = emoji、zh_CN = 纯文字短名，2026-11-08 用户定）；其余 UN 国际日不收录（含国际科学与和平周——每年准确时段浮动，用户决定）。
- 其他国家/地区的节日类别（如 us-holiday、korean-…）将来以同样方式注册，框架不变。

通用规则：
- **数据形态**（按日期重复语义）：① 公历固定条目（现代/西方节日，逐年重复）；② 农历固定条目（传统节日，查询经内置农历换算）；③ 规则条目（如除夕）；④ 年度安排表（法定假日，逐年显式增补）。优先级链只认 `get_text(day)` 接口，不感知数据形态与存储位置（系统文件/用户文件）。
- **名称 i18n**（用户确认）：数据文件 `name` **默认英文**（msgid 惯例）+ `name[zh_CN]` 中文；代码内字符串仍走 po。
- **除夕特殊判定**：以数据条目的 `count = -1`（基准：正月初一）表达（"次日为正月初一"——腊月可能仅廿九天、且存在闰腊月的可能，"腊月最后一天"的字面说法在闰腊月年份有歧义）。
- 小年南北并存（用户确认）：腊月廿三显示"北方小年"、腊月廿四显示"南方小年"，两天都标记（**2026-11-08 由"小年·北/小年·南"更名**）。
- 清明/端午/中秋等同时属于传统节日与法定假日——按类别优先级解析显示（同名不受影响）。
- 节日源与传统历法后端解耦：农历类节日始终用内置农历换算判定，即使用户副行选择了其他历法。

### 3.21 节气（阶段 5）

**定位（用户定稿 2026-11-09，二次修订同日）**：节气作为一种**节日类别**归入现有节日框架——**按节日文件规范保存**（用户要求）：生成器直接输出标准节日数据文件（含新增的 `hour/minute/second` 时刻键，§3.15），随插件安装到系统 festivals 目录。类别发现/设置启停排序/festival-info 逐行/隐藏覆盖/热重载**全部零改动复用**——无需任何注入 API，加载器/源链/核心零改动（§3.10 预留位以数据形式落地）。用户可在 custom/用户文件中隐藏指定节气条目或添加自己的带时刻日程（同一规范）。

**数据来源（2026-11-09 用户定稿：现成权威数据，范围先小后全）**
- `tools/gen-solar-terms.py`：开发期脚本，直接拉取**香港天文台《二十四節氣的日期及時間資料》逐年 XML**（`data/files/24SolarTerms_<Year>.xml`，HM Nautical Almanac Office 天文年历数据——与紫金山天文台《中国天文年历》同源历书族；UTC+8，逐分钟），输出 `data/festivals/chinese-solar-term-hko.conf`（标准节日数据文件：`name`/`name[zh_CN]`/`type = gregorian`/`year/month/day`/`hour`/`minute`；HKO 数据到分钟、**无 second 键** → festival-info 显示 `HH:MM`）。**类别 id = `chinese-solar-term-hko`、显示名"HKO 节气"（2026-11-14 用户定稿）**。
- **范围 2019–2028**（2026-11-14 实测探测 1900–2100：官方仅此十年可获取，无断档；2029+ 官方逐年发布后重跑脚本增补）；**全量 1900–2100 放后期计划**。当前 240 条 / 约 65KB。
- **无算法**：日期与时刻直接取自官方表，零误差零风险；范围外日期自然未命中。
- **算法路线验证证据（后期全量用）**：lunar-python（寿星算法）对 2019–2028 十年官方表 **240/240 一致（±31s 舍入容差）**；严格逐分钟（四舍五入 \|Δ\|≤30s）为 **237/240**——3 条寿星恰算到 :31 边界（寿星与 HKO 历书真值存在 0–31s 固有微差，寿星整体偏早；**官方分钟为四舍五入**——舍弃秒数截断比对 105/240 失配）。即两源关系 = "偏离永不超过 31 秒"，无任何确定性变换可逐分钟严格全等；是否以 ±31s 容差接受算法全量路线待用户决策。
- **逐年增补模式**：与法定假日同型的"官方逐年发布"数据（每年官方提前约 7 年发布），重跑脚本即增补；单文件不变。
- **双源并存（2026-11-14 用户定稿）**：HKO 官方源（`chinese-solar-term-hko`，分钟级，2019–2028，逐年增补）+ 寿星算法源（`chinese-solar-term-sx`，**秒级 second 键** → festival-info 显示 `HH:MM:SS`，**1900–2100 全量 4824 条**，脚本 `--shouxing` 生成）。加载器自动注册新类别，插件运行时零改动；两源与 HKO 历书真值偏离恒不超过 31 秒（重叠段 ±31s 对照 240/240），同一节气日双源同时启用时副行按优先级取其一、节日信息板块两行并列（含秒级差异），用户可停用其一。
- **条目 id = `<slug>-<year>-<MMDD>`（2026-11-09 定，如 `qingming-2026-0405`）**：同一节气可在同一公历年出现两次（回归年 365.2422 天 > 闰年 365 天间隔——节气落闰年 1/1 时同年 12/31 再现，"双立春"年），`<slug>-<year>` 会重名撞 GKeyFile 同名组合并覆盖的硬约束；加 `-<MMDD>` 后唯一性恒成立（同节气同年两次必不同日；同日重复不可能——相邻节气间隔 ≥14.7 天），且自描述、无需无语义的序号。通配隐藏不受影响：`[chinese-solar-term-hko/qingming-*]` 前缀匹配隐藏所有年份的清明。

**显示（用户定稿格式）**
- **festival-info**：带时刻条目 = `节气 · 立春 (04:02)`（名称在前、半角圆括号附注时刻；有 `second` 键 `HH:MM:SS`、否则 `HH:MM`——HKO 数据到分钟故节气显示 HH:MM；§3.15 已更新）；普通条目不变。副行/tooltip/详情栏均不变（详情栏节气标记需求取消，2026-11-14 定稿：节气展示由 festival-info 承担，详情栏不重复；原阶段 7 占位项关闭）。
- **设置**：类别"节气"出现在"副行优先级"双列表，可启用/停用/排序（默认序：源链最前——custom 之后第一个，§3.10 预留"首位"）。

**测试**（`tests/test-solar-terms.c` + 既有 test-festival-data 扩充）：时刻键解析（合法/缺省补 0/非法组合剔除）；锚点抽查（2026/2027 清明 4/5 与法定假日数据互证、立春/冬至常识锚点）；完整性（201×24 条、无缺失无重复）；合理性（相邻节气间隔 14.7–15.7 天）；显示格式（festival-info 带时刻行）。

**i18n**：节气名按数据文件 locale 键机制（`name`/`name[zh_CN]`，与法定假日同语义）；类别显示名"节气"走数据文件 name 键。

### 3.16 详情格式与 ICU 历法清单
- 内置农历详情：`<干支>年（<生肖>）[闰]<月名><日名>`，如"丙午年（马）十月初九"、"乙巳年（蛇）闰六月十五"；干支=（年-4）mod 60 取天干地支，生肖=地支对应。
- 月名/日名用中文数字：正、二…冬、腊月；初一~三十（三十仅大月存在，小月廿九后直接次日初一）。
- ICU 首批清单：islamic-umalqura（伊斯兰历-乌姆库拉）、hebrew（希伯来历）、buddhist（佛历）、persian（波斯历）；显示名带来源标注（如"伊斯兰历（ICU）"）。
- **副行/详情按历法定制（2026-11-07 用户定稿：每个历法绑定自己的显示规则，应用内直连、无设置）**：
  - 农历类（内置 lunar-zh 与 icu:chinese 同规则，共用 chinese-lunar.c 名称表）：
    副行 = 中文日名（初二…三十），**初一显示中文月名**（正月…腊月，闰月为"闰月"）；
    详情 = `<干支>年（<生肖>）[闰]<月名><日名>`。
  - icu:buddhist（太阳历，月/日与公历一致、仅年份体系不同）：副行仅在**换年前后
    2 天（12/31、1/1）显示"佛历 <BE年>"**，其余日期留空；详情 = 固定格式
    `佛历 <BE年>年<月><日>`（如"佛历 2569年11月07日"）。
  - 后续新增历法 = 实现其 format_day/format_detail 即绑定显示规则。
- 范围：内置农历 1900-01-31 ~ 2100 年末之外换算失败 → 副行空、详情栏提示"超出支持范围（1900–2100）"；ICU 历法无此限制。

### 3.17 边界与异常
- `traditional-enabled=false`：网格无副行、无详情栏（弹窗布局收缩）， behaves as 阶段 1。
- `traditional-calendar` 指向的 id 未注册（配置残留）：回退 `lunar-zh` 并以 warning 记录。
- 换算失败（超范围）不视为错误，静默降级（UI 有提示）。
- `week-start` 变更：弹窗关闭中→下次打开生效；打开中→重建网格。

### 3.18 农历运行时换算验证（`tests/test-lunar-sx.c`，meson test；批次 F）
- **分层语义**：数据层（寿星生成的年表）即新的内置数据、本身为权威
  （外部背书：节气对照 HKO 240/240、春节 2026/2027 与法定假日数据
  互证），无需一致性比对；实现层（C 查表换算）为验证对象。
- **期望样本**（`tests/lunar-oracle-sx.txt`，由
  `tools/gen-lunar-table.py --oracle` 生成入仓，7458 行）：每个农历月的
  初一日、十五日、月末——以真实公历日期为采样基准，字段 = 公历日期 +
  期望农历年/月号/闰/日序。测试逐公历日换算，与样本两指针同步比对
  year/month/day/leap_month。
- 已知日期锚点：2025-01-29、2026-02-17 与 2027-02-06 春节正月初一、
  2026-02-16 与 2027-02-05 除夕（2027 两岸分歧修正后）、2023 闰二月、
  2025 闰六月；文本锚点（干支生肖/副行月名）；范围外静默失败。
- 测试不安装、不进插件 .so，仅 `meson test` 运行（ORACLE_FILE 由
  meson env 指向源码树内 oracle 文件）。

### 3.19 弹窗两栏布局框架（阶段 3；用户要求）
- **布局模型（阶段 4 升级 v2，2026-11-08）**：每个模块一项布局记录 `{module_id, column, order, enabled}`；持久化为 xfconf 字符串 `popup-layout`，编码 `L:<order>:<module_id>:<0|1>,...`（末位 = 显示开关；**旧三段式 `L:<order>:<module_id>` 按 enabled=1 解析**），按 order 排序渲染（同 order 冲突时布局串内已列模块优先）；**未勾选模块保留原位置**（`:0`），重新勾选恢复原位。
- **复选框语义（用户确认 2026-11-08：仅弹窗模块层）**：未勾选 = 弹窗不构建该模块、不刷新（world-clock 不建时钟）；对应设置区块保留可编辑；网格副行、节日数据加载等由各自设置控制，不受布局复选框影响。
- **占位模块（未实现）**：布局列表静态追加未实现模块（当前仅 `weather`/天气信息）——**置灰、复选框不可勾选、不可移动、不写入布局串**；将来该模块注册后自动转为正常行（追加到 default 位置）。
- **前向兼容双向成立**：布局串中不存在的 module_id 被忽略（模块未注册时）；未出现在布局串中的已注册模块追加到其 `default_column/default_order` 位置——用户不调整也能看到新模块。
- **弹窗构建**：左右两个 GtkBox 装入 GtkPaned；按布局解析结果把**已勾选**模块 `create()` 的 widget 依序装箱；网格选中日/翻月 → 广播各模块 `update()`。
- **调整 UI（v2）**（设置对话框"日历布局"区块）：左/右两个模块列表，每行 = **显示复选框 + 模块显示名**；四按钮 上移/下移/左移/右移（换栏），实时写 xfconf；**弹窗内直接拖拽**列为后续增强。
- ~~分隔条位置按实例持久化~~（2026-11-07 起禁拖废弃，两栏恒等宽；
  `paned-position` 设置键保留但不再读取）。
- 默认布局（批次 E 更新，2026-11-14）：`L:0:month-grid`；`R:0:world-clock, R:1:date-detail`（festival-info 板块并入 date-detail 后撤销；占位 weather 置灰显示在右栏列表末尾）。
- **date-detail 模块**（核心，右栏第 2 块）：公历行 + 农历行 + **节日命中行（批次 E 并入，原 festival-info 板块撤销）**——公历行固定格式 `公历·xxxx年xx月xx日，星期x`、农历行 `农历·干支年（生肖）年，月名（大/小），建X，日名（日干支）`（§3.22 U-4/批次 E）、节日行 = 当天命中的所有类型条目逐行列出（副行优先级同样生效，无命中留白）；**不含当下时间**（2026-11-07 批次 I 合并而来，时间展示移交 §3.20 世界时间模块）。
- **festival-info 模块**（traditional，右栏，原 `special-days`）：选中日命中的所有类别条目逐行列出（带类别标注），无命中显示"—"。

### 3.20 世界时间（`features/worldclock/`，阶段 4；2026-11-08 用户定稿）

**范围**：弹窗右栏"世界时间"模块（多城市当前时间）+ 设置对话框"世界时间"区块（城市列表管理）。面板按钮与 tooltip 仍只显示本机时间（阶段 1 行为不变）。模块 id 沿用 `world-clock`（未发布，无迁移负担），界面用语 2026-11-08 二轮验收定名**"世界时钟"**（msgid 仍为 "World Time"，zh_CN 翻译改）。

**弹窗模块 `world-clock`**（默认右栏第 1 位，标题"世界时间"）
- **第 1 行固定本地时间**：显示 `本地 yyyy-mm-dd HH:MM:SS`（本机时区），**复用 CalClock 秒对齐逻辑每秒刷新**——只要模块显示就至少有这一行（城市列表为空亦然）。
- **第 2 行起为用户城市**：按设置列表顺序显示 `名称 mm-dd HH:mm`（城市当地月-日 + 时分，**不带年份**；跨日城市由 mm-dd 直接表达，无需另做标注），**分钟与本地对齐刷新**。
- **每行城市数可设 1 或 2**（store `worldclock-per-row`，默认 1）：2 = 同一行并排两个城市（紧凑模式）；设置即时生效。
- **刷新实现**：模块自建单个 1s CalClock（行 1 每秒重绘；城市行比对分钟变化后才重绘）；模块 widget 随弹窗创建/销毁 → 时钟随之生灭，"弹窗未打开不订阅 tick"自动成立，模块框架零改动。
- **设置联动**：监听 store `notify::worldclock-entries` / `notify::worldclock-per-row`（connect_object 到模块 widget——GObject user_data 销毁自动断开，批次 J 教训），弹窗开着时立即重建行。
- 行样式：名称左对齐（ellipsize）、时间右对齐等宽数字防跳宽；跟随主题 fg/bg 零硬编码色（批次 G 教训）；行数多时模块随内容增高，不设滚动上限（弹窗高度自适应，两栏等宽不变）。

**数据模型与持久化**
- 条目 = `{自定义名称, IANA 时区 id}`；列表按显示顺序**整体持久化**为 xfconf **单个字符串** `worldclock-entries`（**2026-11-08 批次 J 由字符串数组改定**：数组路径在 xfconfd 侧触发 "Got G_TYPE_STRV. Shouldn't happen anymore, right?"——官方明示不支持的遗留类型，实测反复写入拖垮会话[自动注销/卡死]；单字符串与 popup-layout/day-text-priority 同模式、走久经考验的 bind 路径）。
- 元素编码 `名称|时区 id`，**元素间以换行符 `\n` 分隔**（批次 J 定稿：先选 `\x1f` 后发现 xfconfd 会将其序列化为 XML 1.0 非法的 `&#x1f;`，实测致整个 xfce4-panel.xml 解析失败——换行符为 XML 合法字符 #xA，且名称为 GtkEntry 单行输入天然不含换行、IANA id 亦不含）；解析按**最后一个 `|`** 切分——IANA 时区 id 不含 `|`，名称可含 `|`，无需转义。空串 = 仅本地行。
- 不采用 xfconf 子树属性：每条目 2 键、重排/删除需额外键清理；单串整体读写即所见即所得，加载容错简单（非法元素跳过 + warning）。
- Store `worldclock-entries` 为普通 string 属性（标准 `xfconf_g_property_bind` 双向绑定）；`worldclock-per-row`（int 1|2，默认 1）。
- **时区校验**：`g_time_zone_new_identifier(id)`（GLib 2.68+，未知 id 返回 NULL、不回退不告警）非 NULL 即有效。加载旧配置遇无效 id → 跳过该条 + warning。

**时区候选数据**（添加对话框用）
- 解析 `/usr/share/zoneinfo/zone.tab` 的 canonical zone 列（缺失则 `zone1970.tab`；tzdata 为 GTimeZone 既有运行时依赖，**无新增系统包**）；两者皆缺 → 内置常用表（本地/UTC/主要城市十余项）。
- 候选表 = `{显示名, IANA id}`：显示名取 id 去区域前缀后 `_`→空格（`Asia/Shanghai` → `Shanghai`；三级 id 保留子路径：`America/Argentina/Buenos_Aires` → 显示 `Argentina/Buenos Aires`）。
- **UTC 偏移量**：按**当下时刻**从 GTimeZone 计算（DST 生效中显示当前偏移），格式 `UTC±HH:MM`；设置列表第三列与添加对话框 UTC 行同源。列表（重）建时刷新，对话框打开期间不主动轮播（备注为已知局限）。

**设置区块"世界时间"**（provider `create_settings_block` 贡献，位置与阶段 3 的 provider 区块同列）
- **统一交互契约（2026-11-08 批次 K 后，适用于全部三个可排序列表——世界时钟城市 / 节日类型优先级 / 弹窗布局）**：
  ① 移动（上移/下移/换栏）后被移动行**保持选中**；
  ② 按钮敏感态**即时**重算（端点禁用：首行禁 ↑、末行禁 ↓；无选中仅"添加/左移右移类"规则各自适用）；
  ③ **均不做 store 反向同步**（批次 L 统一：列表 = 本区块唯一写入者的编辑视图，自身操作直接改模型；外部 xfconf 编辑的兜底 = 重开对话框/重载面板。世界时钟批次 D 曾加防御性监听——持久化路径两度出问题的伤疤，J 改单字符串根治后批次 L 移除，回显抑制随之不需要；弹窗模块的 store 监听保留，它是常驻实时视图，性质不同）；
  ④ 全部改动即时写 store 并实时反映到弹窗。
  实现载体差异（合理）：世界时钟为 GtkTreeView（需三列：名称/IANA/偏移），另两者为 GtkListBox（单列）； ListBox 移动经 remove/insert + 行 mapped 后 30ms idle 重选（`selected-rows-changed` 信号驱动敏感态），TreeView 的 swap 选中随行引用自动跟随、**不发 changed 信号**——敏感态须显式刷新（批次 K 修复点）。
- **列表框三列**：名称 | IANA 时区名 | UTC 偏移量（如 `UTC+05:45`）。
- **右侧一列符号按钮**：添加（+）/ 删除（−）/ 上移（↑）/ 下移（↓）——**无编辑按钮**（改 = 删 + 加）。敏感态随选中：无选中仅"添加"可用；**第一行禁上移、最后一行禁下移**。
- **添加对话框**（底部 确定/取消）三行：
  - **名称**：文本框（弹窗模块显示用）；用户未动过时随所选城市自动填充城市显示名（选 `Asia/Kathmandu` 填 `Kathmandu`，可改为"尼泊尔"等自定义）。
  - **IANA**：两个下拉框——区域（固定列表：zone.tab 顶层区域排序）+ 城市（可编辑下拉，**手动输入仅用于筛选**，下拉实时显示匹配区域+筛选条件的候选，**只能点选候选确定城市**；未选中候选时"确定"不可用并附行内提示）。**区域未确定时城市下拉整体禁用**（不加载候选），选定区域后启用并载入该区域候选。
  - **UTC**：只读行；IANA 确定（点选候选完成）后自动显示 `UTC±HH:MM`（如 `Asia/Kathmandu` → `UTC+05:45`）。
  - **确定** = 校验通过后追加到列表**最底下一行**并写 store、退出对话框；**取消** = 直接退出不添加。
- 上移/下移/删除/添加即时写 store，弹窗开着立即反映（即时生效惯例，§3.8）。

**i18n**：模块标题/本地行"本地"/按钮 tooltip/提示走 gettext，新增源文件入 `po/POTFILES.in`（批次 H 教训）；城市名称为用户自填文本、IANA id 原样显示，均不走翻译。

**测试**（`tests/test-worldclock.c`，meson test）：条目编解码往返（普通/名称含 `|`/空数组/非法元素跳过）、时区校验（有效/无效/UTC）、zone.tab 解析与缺失回退、UTC 偏移量格式化（+05:45/负偏移/半小时区）、popup-layout v2 编解码往返、模块离屏渲染 smoke（broadwayd + `gtk_widget_draw`：本地行/城市行/双列模式）。

**边界**：tzdata 异常 → GTimeZone 回退 UTC 照常显示（GLib 既有行为，不算错）；多实例经每实例前缀隔离（§3.7）。

### 3.22 阶段 6 UI 优化设计（2026-11-09；需求记录见 plan.md 阶段 6 U-1~U-5）

**U-1 设置界面布局重组**
- **结构**：删除内容区顶部"日历设置"标题与其后分割线（窗口标题栏
  不变）；设置项分 **5 块**，自上而下：面板时间、月历面板、世界时钟、
  节日选择、窗口布局——每块 = 加粗块名 GtkLabel + 内容；块间
  GtkSeparator。原"日历布局"块显示名改"窗口布局"，"副行优先级"块
  即"节日选择"（内容不变）。
- **面板时间块**（三行）：
  - 行 1：格式下拉 + 格式文本框同行（文本框 hexpand，下拉收窄）；
  - 行 2：勾选框（原 tooltip-enabled）+ "显示提示：" + 提示格式下拉 +
    提示格式文本框同行（勾选即原"悬浮提示"开关）；
  - 行 3："字体：" + **GtkFontButton**（用户确认；内置时钟同款）——
    新 store 属性 `font`（string，缺省 "" = 主题默认），应用于面板
    按钮文字与 tooltip 文字（Pango font description；弹窗不受影响）。
- **月历面板块**（两行）：
  - 行 1：周起始下拉 + 年月格式文本框；
  - 行 2：勾选框 + "传统历法：" + 传统历法下拉（**无"无"选项**）。
- **传统历法 schema 拆分**（未发布直接改，同 `traditional-enabled`
  先例）：`traditional-calendar` 语义变更——仅历法 id（无 "none"），
  缺省 `lunar-zh`；新增 `traditional-enabled`（bool，缺省 FALSE）。
  存量迁移：旧值 `none` → enabled=FALSE + calendar=lunar-zh；其他值 →
  enabled=TRUE + calendar=原值。
- **ICU 可用性探测改造**：icu-backend 新增 `cal_trad_icu_refresh()`
  （重探并更新缓存）；探测点 = 插件 construct（启动）、每次设置界面
  打开（渲染历法下拉前）、启动后首次打开弹窗（弹窗首次构建时）。
  原"ICU 值回写 none"逻辑随 schema 拆分**废除**。
- **缺失备注（用户定稿语义）**：设置下拉渲染时，若当前所选历法缺失
  （如 icu:* 而探测不可用）→ 该项显示名后附小括号备注（`（缺失）`，
  msgid `Missing`）且**保留在下拉中**（仅此一项；其他缺失历法照旧不
  列出）；用户改选其他历法后，缺失项在下一次设置界面打开时消失。
  弹窗侧：禁用或历法缺失 → 传统历法行不渲染（现状逻辑复用）。
- **世界时钟块**：每行城市数下拉移到列表**上方**（现批次 M 在下方）。

**U-2 弹窗分割线统一 + 去除拖拽光标**
- 根治方案：**弃用 GtkPaned**——弹窗改 `GtkBox(horizontal)`：
  左栏 + GtkSeparator + 右栏，两栏各 hexpand 均分（保留现有
  natural 垫片机制等宽）。分割线两处同为 GtkSeparator 细线，风格
  天然统一；无 handle 即无箭头光标（拖拽本已禁用，组件级移除）。
  `paned-position` 键随之彻底废弃。

**U-3 模块高度自适应 + 空节日信息留白**
- 模块行（及内容）改 pack FALSE（自然高度），窗口高度随内容自适应；
- festival-info 无命中 → **不渲染"—"行**（板块留白）。

**农历纪法总纲（2026-11-14 用户定稿）**
- **农历年**：干支纪年 + 生肖纪年双命名——干支锚 1984 甲子
  （(年−4) mod 60，正月初一界），生肖由干支地支直接确定；
- **农历月**：数序纪月 + 地支纪月双命名——数序以**冬至所在月为冬月
  （十一月）**推定（与 GB/T 33661-2017 月序同源）；地支按**夏正建寅**
  （正月建寅顺推），闰月地支同前面的非闰月；**不以命理典籍为准，
  没有月柱，只有月建**；
- **农历日**：数序纪日（朔日为农历月首逐日计数）+ 干支纪日
  （1949-10-01 甲子锚，(JDN+49) mod 60 连续环）双命名；
- **唯有农历日的两种纪法毫无关联**（干支纪日是连续环，与月序/年序
  脱钩）。

**U-4 日期详情格式（批次 E 改版，2026-11-14 用户定稿；内置 lunar-zh
与 icu:chinese 同规则——批次 G 移除 ICU 后仅内置农历）**
- **农历行**：`农历·{干支年}（{生肖}）年，{月名}（大/小），建{地支}，
  {日名}（{日干支}）`——例：2026-11-14 →
  `农历·丙午（马）年，十月（大），建亥，初六（壬辰）`；闰月 =
  `{闰}{月名}（大/小）`，建月沿用所闰月；月大小来自
  CalTradDate.month_days（内置年表各月大小位 / ICU 相邻月初差填充）。
- **公历行**（date-detail 首行，取代原区域格式 %x %A）：
  `公历·xxxx年xx月xx日，星期x`（固定中文格式，%02d 补零，
  星期由 day_of_week 映射一~日）。
- 原格式（"农历 马年十月十一 · 丙午年己亥月丁亥日"与"丙午年（马）
  十月初九"式）废止；佛历等其他历法不变。
- 干支年：既有推算（(年-4) mod 60）；生肖：既有；月名日名：既有。
- **干支日（新增）**：儒略日 mod 60 纯算术，全范围可用。
- **干支月（批次 D 改定，2026-11-14）**：**地支建月**——月支按农历
  月序固定对应（正月建寅、二月建卯……十一月建子、十二月建丑），
  闰月沿用所闰月（同柱重复）；月干原按五虎遁自农历年干推出（批次 E
  起月干不入显示，五虎遁计算废止——月段仅地支建月）。零节气
  数据依赖，**1900–2100 全范围可用**（原节气月框架——12 节定月支、
  立春界年段、"范围外省略月干支段"——废止，考据与决策见下）。
- **锚点与规则来源（2026-11-14 用户确认补记）**：
  - **年柱锚点 = 1984 年农历年为甲子年**。干支纪年自东汉起依六十环
    连续沿用，通行回推约定"公元 4 年为甲子年"与 1984 甲子相隔整
    30 环、模 60 等价——实现取 `(年份−4) % 60`；年柱按**农历年**取
    （正月初一界），与生肖年同源。
  - **日柱锚点 = 1949-10-01 为甲子日**（近代最常用锚点：开国大典日
    恰逢甲子日，易考易记）。干支纪日为**连续六十环**、不随农历月/
    闰月中断——天文史学界通行考证自春秋鲁隐公三年二月己巳
    （公元前 722 年）至今连续无误，故锚定任一已知甲子日皆等价；
    实现取 `(JDN + 49) % 60`，并经 lunar-python（寿星）多锚点校准。
  - **历史连续性（2026-11-14 补记：锚点非另起）**：年、日两环均是
    从历史连续计数上取的校准位置，**从未因改朝换代或改历而中断**——
    改岁首（秦建亥、武周建子）、改历法推步皆不触及干支环（干支纪年/
    纪日本不在朝廷颁历制度内，正因"无人管"而两千余年无人打断）。
    公式输出与史载逐点吻合：年柱共和元年（前 841，《史记》年表起点）
    庚申、1911 辛亥、1984 甲子；日柱《春秋》隐公三年"己巳，日有食之"
    （前 720-02-22，现代日食回推独立证实）、利簋铭文甲子
    （前 1046-01-20，断代工程定年部分依赖此约束，属环与铭文互证）；
    己巳 → 1949-10-01 甲子相隔 974,695 天 ≡ 55（mod 60）环序严丝
    合缝。**换用任何已证实的甲子锚点结果完全相同——锚点选择只为便于
    记忆和考证，环本身即历史本身**。
  - **月柱考据与方案定稿（2026-11-14，批次 D）**：
    - **正史正文纪月只用月序**（正月、二月、闰X月），不用干支；干支
      在史书中用于纪日（"某月己巳，日有食之"）与偶见的岁星/太岁纪年
    - **夏商周等月序不同**，跨朝代对照月份只能靠地支月名——月建
      （斗柄定辰）与地支月名是历史必需工具
    - **月序不同于夏正建寅的朝代（逐一）**：商（殷正，正月建丑）；
      周（周正，建子）；秦与汉初（颛顼历，岁首建亥/十月，正月名号
      仍在寅位、秦避讳称"端月"）；汉武帝太初元年（前 104）《太初历》
      复建寅——此后历代主流；改易插曲：三国魏明帝景初元年（237）
      短暂建丑（239 复）、武周载初元年（690）短暂建子（700 复）。
      岁首变动只改"哪个月称正月"，不动干支年环与月序-月支的建寅对应
    - **历书有"月建"注传统**：敦煌具注历日每页"正月小，建寅"（地支），
      **五代起月名注全干支、5 种/5 年一周期**（五虎遁特征）——历书
      页注即"整农历月一柱"的形态；官历主流（清顺治二年时宪历实件）
      则只注朔日干支与逐日干支，无月柱
    - **律历志与经学注疏**在涉三正/月令主题时以地支月名议论月建
      （郑玄注《月令》、《诗经·七月》"一之日"=周正正月=夏十一月=子月），
      非体例必有栏目；中原唐宋官历实物不存，有无月建注不可考
      （存世样本偏差）
    - **国标月序本身即夏正建寅月序的产物**：GB/T 33661-2017"冬至
      所在月为十一月"，而夏正月序中**十一月建子**——国标把地支建月
      的对应关系写进了月序定义，这是本方案最有力的现代支持
    - **定稿：地支建月**（老黄历/民间通书月建方式）——与干支纪年、
      干支纪日同为贯穿各代、不因改朝换代而中断的连续传统；闰月沿用
      所闰月为其唯一需人为约定的边界（节气月框架无此问题，但月内
      两柱、立春界年段与"农历"前缀的观感冲突，且月柱在任何史书/
      官历中均无出处——节气月柱仅见于命理文献）
- icu:chinese 同规则：月日字段取 ICU 换算，生肖/干支同源推算
  （数据来源规则不受影响，§3.15 惯例延续）。

**U-5 世界时钟"本地"→"本地时间"**：zh_CN 翻译更新（msgid `Local`
不变），其余语言不受影响。

**批次**（通用流程同前）：

| 批次 | 内容 | 验证 |
|------|------|------|
| **A 设置界面重组** | U-1（结构/schema 拆分/字体/探测改造/世界时钟重排） | meson test + 离屏渲染 + 截图自查 |
| **B 弹窗调整** | U-2 + U-3 + U-5 | meson test + 离屏渲染 |
| **C 详情格式** | U-4（含干支月/日推算与测试） | meson test（干支锚点）+ 手测样例 |
| **D 收尾** | i18n + 文档 + checklist stage6 + 回归 | 全量 meson test → 交用户验收 |

## 4. 构建与安装

- meson 顶层声明依赖（pkg-config）：`gtk+-3.0`、`libxfce4panel-2.0`、`libxfce4ui-2`、`libxfconf-0`；阶段 3 追加 `icu-i18n`（libicu-dev 已在阶段 0 随传递依赖装好，无需新装）。
- **版本策略（已确认）：Xfce 各库依赖严格 pin `>= 4.20.0`**，与运行环境要求 Xfce 4.20+ 完全对齐；4.18 及更早系统从构建阶段即不允许。注：本项目只使用 4.14+ 稳定插件 API，二进制在 4.18 上"预期可运行"，但不承诺、不测试、不支持。
- 目标：`shared_module('calendar', ...)` → `libcalendar.so`；desktop 经 merge_file 安装。
- **开发期安装**：`meson setup --prefix=$HOME/.local build`。产物落位：
  - `$HOME/.local/lib/xfce4/panel/plugins/libcalendar.so`
  - `$HOME/.local/share/xfce4/panel/plugins/calendar.desktop`
- 面板会同时搜索用户级与系统级插件目录，用户级安装可免 sudo 且删除即回退；`X-XFCE-Module-Path` 由 meson 按前缀生成。

## 5. 依赖政策

见 [system-packages.md](system-packages.md)。要点：开发依赖与运行时依赖分列；安装事务中自动带入的传递依赖以 `apt-get --simulate` 快照 + `/var/log/apt/history.log` 双重核实记录；每类附回退命令；后续里程碑新增依赖按同一格式追加。

## 6. 里程碑与验证

里程碑划分与状态见 [plan.md](plan.md) 第 4 节；每个里程碑的验证方式见 plan.md 第 5 节（构建 → `xfce4-panel -r` → 手测清单）。

## 7. 参考

- xfce4-panel 源码 `panel-plugins/clock/clock.c`：格式解析、tooltip、日历弹窗定位与关闭行为、设置组织方式的最大范本
- xfce4-datetime-plugin：GtkCalendar 弹窗参考
- libxfce4panel 文档：插件注册宏与 `XfcePanelPlugin` 回调；实现时以系统安装头文件为准
