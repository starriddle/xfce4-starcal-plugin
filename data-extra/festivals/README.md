# 扩展节日数据（data-extra/festivals）

本目录中的数据文件**不随插件内置安装**，作为扩展节日数据按需下载，
安装到用户目录后由加载器自动发现（design.md §3.15 两级加载）。

## 安装方法

将所需的 `.conf` 文件复制到用户节日数据目录：

```bash
cp <文件>.conf ~/.config/xfce4-starcal-plugin/festivals/
```

无需重载面板即可热生效（GFileMonitor）；重启面板后永久保持。

## 文件清单

| 文件 | 内容 |
|------|------|
| `chinese-traditional-festival.conf` | 中国传统节日（春节/中秋/除夕等，农历） |
| `chinese-modern-observance.conf` | 中国现代纪念日月日 |
| `chinese-statutory-holidays-2026.conf` | 2026 年法定假日与调休（年度文件） |
| `chinese-statutory-holidays-2027.conf` | 2027 年法定假日与调休（年度文件） |
| `chinese-solar-term-hko.conf` | 二十四节气（HKO 官方源，2019–2028，分钟级） |
| `chinese-solar-term-sx.conf` | 二十四节气（寿星算法源，1900–2100，秒级） |
| `chinese-solar-term-cas.conf` | 二十四节气（紫金山天文台官方日历源，1900–2025，分钟级） |

同 `id` 的用户目录文件覆盖系统级文件；`custom.conf` 中的自定义条目
不受影响；不需要的类型在设置"节日选择列表"中停用即可。
