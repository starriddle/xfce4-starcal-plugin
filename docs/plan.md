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

### 阶段 3：传统历法（下一里程碑，开工前细化并确认）
- [ ] `features/feature-provider.h` 统一接口（id/名称/弹窗贡献/设置页/xfconf 前缀）
- [ ] ICU 后端（新增依赖届时记录）+ 内置农历源码模块（数据表算法）
- [ ] 自绘日历网格（每日格副行显示传统历法文本）；设置页开关 + 历法下拉

### 阶段 4：世界时钟
- [ ] `features/worldclock/`：{自定义名称, IANA 时区} 列表管理；弹窗显示各城市时间；设置页增删改排序

**本轮交付 = 阶段 0–2（完整基础版）**；阶段 3/4 为后续里程碑。

## 5. 验证清单

- `meson setup --prefix=$HOME/.local build && meson install -C build`
- `xfce4-panel -r` 重载 → "添加插件"列表出现 Calendar
- 手测：时间显示 / 主格式切换 / tooltip 另一格式 / 点击弹窗开关与定位 / 设置重启面板后保留 / 多实例互不影响 / `LANG=zh_CN` 界面中文
- 当前会话非 Xfce 时，改用嵌套 X（Xephyr + xfwm4 + xfce4-panel）验证

## 6. 关键参考

- xfce4-panel 源码 `panel-plugins/clock/clock.c`（格式、tooltip、日历弹窗、设置模式范本）
- xfce4-datetime-plugin（GtkCalendar 弹窗参考）
- libxfce4panel / libxfce4ui / xfconf 头文件（以系统安装版本为准）
