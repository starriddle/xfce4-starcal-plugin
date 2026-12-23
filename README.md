# xfce4-starcal-plugin

嵌入 xfce4-panel 的日历插件：面板显示时间（格式可自定义、悬浮 tooltip 可设另一格式），点击弹出模块化日历弹窗（月历网格 + 日期详情 + 中国农历 + 节日/节气 + 世界时钟）。

> 设计上参考了 xfce4-panel 内置 clock 插件的定时/悬浮提示思路（未移植其代码）。

- 文档：[使用手册](docs/user-manual.md)｜[docs/plan.md](docs/plan.md)（实施计划）｜[docs/requirements.md](docs/requirements.md)（需求）｜[docs/design.md](docs/design.md)（设计）｜[docs/system-packages.md](docs/system-packages.md)（依赖记录）
- 平台：Xfce 4.20+（GTK3），依赖版本严格 pin `>= 4.20.0`

## 构建（开发期安装到用户目录，免 root）

```bash
meson setup --prefix=$HOME/.local build
meson install -C build
xfce4-panel -r   # 重载面板后在"添加插件"中查找 StarCal（中文界面显示"星历"）
```

## 卸载（开发期）

```bash
rm -f ~/.local/lib/xfce4/panel/plugins/libstarcal.so \
      ~/.local/share/xfce4/panel/plugins/starcal.desktop
xfce4-panel -r
```

## 扩展节日数据

中文节日、节气与法定假日数据**不随插件内置**，作为扩展数据按需安装到
用户目录即可生效（热加载，无需重启面板）：

```bash
cp data-extra/festivals/chinese-*.conf ~/.config/xfce4-starcal-plugin/festivals/
```

文件清单与说明见 [data-extra/festivals/README.md](data-extra/festivals/README.md)。

> 2026-11-20 插件改名（xfce4-calendar-plugin → xfce4-starcal-plugin）：
> 用户目录随名更替且**不自动迁移**，旧目录的手工 conf 请自行拷贝：
> `cp -n ~/.config/xfce4-calendar-plugin/festivals/*.conf ~/.config/xfce4-starcal-plugin/festivals/`
内置数据仅保留国际纪念日（international-days）与用户目录初始化模板；
用户目录同名文件覆盖系统级，`custom.conf` 自定义条目不受影响。

## 日志

插件运行日志持久化到 `~/.cache/xfce4-starcal-plugin.log`（设置了
`XDG_CACHE_HOME` 时为 `$XDG_CACHE_HOME/xfce4-starcal-plugin.log`），每行
格式为 `YYYY-MM-DD HH:MM:SS [LEVEL] message`，级别包括 `DEBUG`、`INFO`、
`WARNING`、`ERROR`。

- 默认记录 `INFO` 及以上级别；设置环境变量 `starcal_debug=1`（非空且非
  `0` / `false` / `off` / `no` 的任意值）后额外记录 `DEBUG`。
- `starcal_debug` 只在插件启动时读取一次；修改后需重启面板（或重新加载
  插件）才生效。
- 每次天气城市检索与天气拉取都会按“实际请求对象”写一行：成功记 `INFO`；
  失败记 `ERROR`，包含请求地址、错误域、错误码与错误信息，HTTP 非 2xx 还会
  附带返回响应体摘要。乡镇页面解析为空时记 `WARNING` 并注明将回退上级区县，
  回退后的上级请求单独记一行，不会把上级的错误归到原乡镇请求上。

## 许可证

本项目以 [GPL-2.0-or-later](COPYING)（GNU 通用公共许可证第 2 版或更新版本）发布。

数据来源说明：

- **内置传统历法后端 ×2**（范围按**农历完整年**计）：**中国农历**（chinese-lunar，出厂默认）= CAS 官方数据（紫金山《1821—2026年日历》+ 单年《2027日历》逐日提取，`tools/check-lunar-table-cas.py --emit-table`；农历 1821–2027，公历 1821-02-03..2028-01-25）；**寿星农历**（shouxing-lunar）= [tyme4py](https://github.com/6tail/tyme4py)（MIT，寿星天文历法内核）生成的锚点年表（`tools/gen-lunar-table.py`；农历 763–2056，公历 763-01-23..2057-02-03，三库共识窗口）。同一转换内核双实例，生成物随本项目同许可分发
- **节气数据 ×2**（内置编译表）：寿星节气（tyme4py，763–2056 秒级，`tools/gen-solar-terms.py`）/ 中国节气（CAS 官方，1821–2027 分钟级，`tools/check-lunar-table-cas.py --emit-terms-c`，单年 PDF 经 `tools/parse-cas-single-year.py` 解析并入）——按类别优先级选择
- **法定假日数据**（2026/2027）：自行整理

构建依赖均为 LGPL 许可的 Xfce/GTK 库（libxfce4panel、libxfce4ui、gtk+-3.0、xfconf）。
