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
- 具体宏与回调签名以系统安装的 `libxfce4panel` 头文件为准（实现时对照）。

### 3.2 时间源（core/clock）
- `GDateTime` 取当前时间；`g_timeout_add` 定时，**每次触发后按墙钟重新计算延迟**：秒模式对齐整秒边界、分模式对齐整分边界（自校正，不受启动相位与系统挂起影响）。
- 间隔策略：格式串含秒字段 → 1000ms，否则 60000ms；设置强制覆盖优先。
- **毫秒算术注意**：分钟内毫秒数必须用整数秒 `g_date_time_get_second` × 1000 + 微秒/1000；`g_date_time_get_seconds` 含小数秒，重复叠加会下溢 guint（阶段 1 已踩坑，见提交历史）。
- 发出 `tick(GDateTime*)` 信号；PanelButton、CalendarWindow 各自订阅并重绘。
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

### 3.5 弹窗日历（calendar-window）
- 窗口：`GtkWindow`（popup 式），内容阶段 1 为 `GtkCalendar`；阶段 3 替换为 `CalendarGridView`（`GtkGrid` + 每日格双行标签，或 `GtkDrawingArea` 自绘，实现时按效果取舍），对外保持同一 `calendar-view` 接口（`get-selected` / `day-selected` 信号），弹窗与其余部分不感知视图实现。
- 定位：对照面板内置时钟插件 `clock.c` 的弹窗做法——由 `XfcePanelPlugin` 的几何计算锚点，屏幕边缘自动翻转（具体定位函数实现时以安装的 libxfce4panel 头文件为准，如 `xfce_panel_plugin_position_menu` 的适用性）。
- 关闭：grab 失焦（点击外部）、`Esc` 键、再次点击部件。
- 多实例：每个插件实例持有自己的 CalendarWindow，按需创建、关闭即销毁。

### 3.6 功能 provider 接口（阶段 3 起启用）
```c
typedef struct _CalendarFeature CalendarFeature;
struct _CalendarFeature
{
    const gchar *id;                    /* "traditional" / "worldclock" / ... */
    const gchar *display_name;          /* 本地化显示名 */
    GtkWidget *(*get_popup_widget)   (CalendarPlugin *plugin, CalendarFeature *feature); /* 弹窗贡献内容 */
    GtkWidget *(*get_settings_widget)(CalendarPlugin *plugin, CalendarFeature *feature); /* 设置页贡献内容 */
    void       (*save)               (CalendarFeature *feature);
};
```
- 核心维护注册表（静态数组起步，阶段 3 改 GList/插件式发现皆可）。
- 新功能 = 新增子目录实现接口 + 注册一行 + 设置页挂载，不修改核心。
- 传统历法 provider 内部再分"后端"（内置农历 / ICU），后端亦用同一小接口（输入公历日期 → 输出结构化年月日/闰月/干支），两后端并列注册为下拉选项。

### 3.7 设置存储（xfconf）
- Channel：`xfce4-calendar-plugin`。
- 每实例前缀：`xfce_panel_plugin_get_property_base(plugin)`（形如 `/plugins/plugin-3`），实例间互不影响。
- 属性表（阶段 0–2）：

| 属性 | 类型 | 默认值 |
|------|------|--------|
| `format` | string | `%H:%M` |
| `interval` | uint | 0 = 自动（含秒 1s / 否则 60s） |
| `tooltip-enabled` | bool | true |
| `tooltip-format` | string | `%Y-%m-%d %A %H:%M:%S` |

- 阶段 3/4 追加：`traditional-enabled`、`traditional-calendar`、`worldclock-entries`（字符串数组，`名称|时区` 编码或改用子树属性，实现时定）。
- SettingsStore 为 GObject，属性与 xfconf 双向同步；视图只连 store 信号，不直接碰 xfconf。

### 3.8 设置对话框
- `XfceTitledDialog`（libxfce4ui），入口：部件右键菜单"属性"→ `configure-plugin` 回调。
- 阶段 0–2 仅一页"外观"：格式预设下拉 + 自定义格式输入框、刷新间隔、tooltip 开关 + tooltip 格式。
- 所有控件改动立即写入 SettingsStore（即时生效），对话框无独立确定/取消回滚语义（与面板插件惯例一致）。
- **生命周期（方案 A：关闭即销毁，用户确认）**：所有者把指针槽位（`&plugin->dialog`）交给对话框对象；GTK 任意销毁路径（关闭按钮/标题栏 ×/所有者主动 destroy）统一汇入 destroy 回调——**先回置 `*owner = NULL` 再释放自身**，顺序与单次释放由单点回调保证。所有者侧 free_data 仅经 `cal_settings_dialog_free` → `gtk_widget_destroy` 触发同一回调。

### 3.9 多语言（i18n）
- gettext：`GETTEXT_PACKAGE=xfce4-calendar-plugin`；`po/LINGUAS`（首批 `zh_CN`）、`po/POTFILES.in`。
- meson `i18n` 模块：`i18n.gettext()` 合并 pot；desktop 文件用 `i18n.merge_file()` 本地化。
- 面板"添加插件"列表中的显示名/注释来自 desktop 文件，同样可翻译。

## 4. 构建与安装

- meson 顶层声明依赖（pkg-config）：`gtk+-3.0`、`libxfce4panel-2.0`、`libxfce4ui-2`、`libxfconf-0`（阶段 3 追加 `icu-i18n`）。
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
