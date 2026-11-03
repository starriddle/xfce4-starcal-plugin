# xfce4-calendar-plugin

嵌入 xfce4-panel 的日历插件：面板显示时间（格式可自定义、悬浮 tooltip 可设另一格式），点击弹出日历；模块化架构，规划中的扩展能力包括传统历法（ICU + 内置农历双后端）与世界时钟。

- 文档：[docs/plan.md](docs/plan.md)（实施计划）｜[docs/requirements.md](docs/requirements.md)（需求）｜[docs/design.md](docs/design.md)（设计）｜[docs/system-packages.md](docs/system-packages.md)（依赖记录）
- 平台：Xfce 4.20+（GTK3），依赖版本严格 pin `>= 4.20.0`

## 构建（开发期安装到用户目录，免 root）

```bash
meson setup --prefix=$HOME/.local build
meson install -C build
xfce4-panel -r   # 重载面板后在"添加插件"中查找 Calendar
```

## 卸载（开发期）

```bash
rm -f ~/.local/lib/xfce4/panel/plugins/libcalendar.so \
      ~/.local/share/xfce4/panel/plugins/calendar.desktop
xfce4-panel -r
```
