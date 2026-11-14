# xfce4-calendar-plugin

嵌入 xfce4-panel 的日历插件：面板显示时间（格式可自定义、悬浮 tooltip 可设另一格式），点击弹出模块化日历弹窗（月历网格 + 日期详情 + 中国农历 + 节日/节气 + 世界时钟）。

> 设计上参考了 xfce4-panel 内置 clock 插件的定时/悬浮提示思路（未移植其代码）。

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

## 许可证

本项目以 [GPL-2.0-or-later](COPYING)（GNU 通用公共许可证第 2 版或更新版本）发布。

数据来源说明：

- **内置农历年表 / 寿星节气数据**（`tools/gen-lunar-table.py` 生成）：基于 [lunar-python](https://github.com/6tail/lunar-python)（MIT 许可证）实现、算法源自"寿星万年历"，生成物随本项目同许可分发
- **HKO 节气数据**（2019–2028，`chinese-solar-term-hko`）：整理自香港天文台网站公开资料
- **法定假日数据**（2026/2027）：自行整理

构建依赖均为 LGPL 许可的 Xfce/GTK 库（libxfce4panel、libxfce4ui、gtk+-3.0、xfconf）。
