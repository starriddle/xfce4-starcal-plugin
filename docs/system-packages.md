# 系统依赖包安装与回退记录

> 本文档由项目维护，**每次系统级安装/卸载都必须在此追加记录**，保证随时可回退。
> 状态标记：`已安装`（附日期）；卸载后标记 `已回退`（附日期），记录不删除。

## 记录政策

1. **三类分开记录**：① 开发依赖（仅构建时需要）；② 运行时依赖（正式运行所需，标注"系统已有/本次新增"）；③ 自动带入的依赖（安装事务中 apt 自动安装的传递依赖）。
2. **先查后装**：安装前先用 `dpkg-query` 逐包检查已装状态，**已安装的包从安装命令中剔除**（避免被 apt 翻转为手动安装），仅在本文档 ② 记为"系统已有"。
3. **标记管理**：显式出现在 `apt-get install` 命令行的包会被转为手动安装（manual）——这是我们要装的依赖，属预期；若操作意图只是调整某个已存在的包（如降级），装后用 `sudo apt-mark auto <包>` 还原其原标记。
4. **降级操作警示**：对库做降级时，严格绑定该库同版本的其他包（如 `bzip2` 绑定 `libbz2-1.0`）会被 apt **连带移除**而非降级——应把它们一并显式写入命令行（可降级的写 `包=版本`），否则将发生计划外的连带移除（本次已发生，见变更历史）。
5. **记录方法**：安装前 `apt-get install --simulate` 导出快照；安装后以 `/var/log/apt/history.log` 实际事务为准逐包核对修正。
6. **回退命令**：每节末尾给出可直接复制的卸载命令；③ 随 `apt autoremove` 清理。
7. 后续里程碑新增依赖（如阶段 3 的 ICU——注意 `libicu-dev` 本次已被自动带入）按同一格式追加。

---

## ① 开发依赖（构建时需要）

**状态：已安装（2026-11-04）**

| 包名 | 用途 | 安装版本 | 状态 |
|------|------|---------|------|
| meson | 构建系统 | 1.10.1-1ubuntu2 | 已安装（manual） |
| ninja-build | meson 后端构建执行器 | 1.13.2-1 | 已安装（manual） |
| libgtk-3-dev | GTK3 开发头文件 | 3.24.52-0ubuntu1 | 已安装（manual） |
| libxfce4panel-2.0-dev | Xfce 面板插件 API 头文件 | 4.20.8-1 | 已安装（manual） |
| libxfce4ui-2-dev | Xfce UI 库头文件（设置对话框等） | 4.20.2-2 | 已安装（manual） |
| libxfconf-0-dev | xfconf 设置存储头文件 | 4.20.0-2 | 已安装（manual） |
| libbz2-dev | bzip2 开发头文件（libgtk-3-dev 传递依赖链所需） | 1.0.8-6build2 | 已安装（manual） |
| gettext | i18n 工具链（xgettext/msgfmt） | 1.0-3 | **系统已有，未列入安装命令**（标记未改动） |

**回退命令**：

```bash
sudo apt purge -y meson ninja-build libgtk-3-dev libxfce4panel-2.0-dev libxfce4ui-2-dev libxfconf-0-dev libbz2-dev
sudo apt autoremove -y
```

## ② 运行时依赖（正式运行需要）

**状态：核对完毕（2026-11-04）——全部为系统已有，本次无新增运行库**（只装了开发包）。

| 运行库 | 对应开发包 | 系统已有 / 本次新增 | 安装版本 |
|--------|-----------|---------------------|---------|
| libgtk-3-0t64 | libgtk-3-dev | 系统已有 | 3.24.52-0ubuntu1 |
| libxfce4panel-2.0-4 | libxfce4panel-2.0-dev | 系统已有（随 xfce4-panel） | 4.20.8-1 |
| libxfce4ui-2-0 | libxfce4ui-2-dev | 系统已有 | 4.20.2-2 |
| libxfconf-0-3 | libxfconf-0-dev | 系统已有 | 4.20.0-2 |
| libbz2-1.0 | libbz2-dev | 系统已有（本次对齐降级，见变更历史） | 1.0.8-6build2（auto） |

## ③ 自动带入的依赖（安装事务中的传递依赖）

**状态：已记录（2026-11-04）**——共 **84** 包（事务2 带入 83 + 事务1 带入 bzip2-doc），均带 automatic 标记。来源与核对：安装前 simulate 快照（89 项 Inst，剔除 6 个显式命名包）+ `/var/log/apt/history.log` 实际事务核对。

<details><summary>完整包名列表（84 个，点开查看）</summary>

```
bzip2  dpkg-dev  build-essential  gir1.2-glib-2.0-dev  gir1.2-freedesktop-dev
gir1.2-gly-2  gir1.2-gtklayershell-0.1  gir1.2-libxfce4panel-2.0  native-architecture
girepository-tools  icu-devtools  libpkgconf7  pkgconf-bin  pkgconf  libffi-dev
libblkid-dev  libsepol-dev  libpcre2-dev  libselinux-dev  libmount-dev
libsysprof-capture-4-dev  zlib1g-dev  libgio-2.0-dev  libgio-2.0-dev-bin
libglib2.0-dev-bin  libglib2.0-dev  libatk1.0-dev  libsystemd-dev  libdbus-1-dev
libxext-dev  libxfixes-dev  libxi-dev  libxtst-dev  libxres-dev  libatspi2.0-dev
libatk-bridge2.0-dev  libbrotli-dev  libexpat1-dev  libpng-dev  libfreetype-dev
libfontconfig-dev  libpixman-1-dev  libxcb-render0-dev  libxcb-shm0-dev
libxrender-dev  libcairo2-dev  libdatrie-dev  libglx-dev  libgl-dev  libegl-dev
libglvnd-core-dev  libgles1  libgles-dev  libopengl-dev  libglvnd-dev
libegl1-mesa-dev  libepoxy-dev  libfribidi-dev  libgdk-pixbuf2.0-bin  liblcms2-dev
libseccomp-dev  libglycin-2-dev  libgdk-pixbuf-2.0-dev  libgraphite2-dev
libharfbuzz-cairo0  libicu-dev  libharfbuzz-dev  libthai-dev  libxft-dev
pango1.0-tools  libpango1.0-dev  libwayland-bin  libwayland-dev
libxcomposite-dev  libxcursor-dev  libxdamage-dev  libxinerama-dev
libxkbcommon-dev  libxrandr-dev  wayland-protocols  libgtk-layer-shell-dev
libpng-tools  libxfce4util-dev  bzip2-doc
```

</details>

**回退说明**：① 卸载后执行 `sudo apt autoremove -y`，③ 中包自动清理。⚠️ 注意：其中 `bzip2 / dpkg-dev / build-essential` 原为手动安装，本次被自动回装为 auto——建议先执行 `sudo apt-mark manual bzip2 dpkg-dev build-essential` 保住，再 autoremove。另有 4 个原系统包被连带移除（见变更历史），恢复命令亦见该节。

---

## 变更历史

### 2026-11-04 01:22 ｜ libbz2 版本对齐（降级 + libbz2-dev）
- **命令**：`sudo apt-get install -y --allow-downgrades libbz2-1.0=1.0.8-6build2 libbz2-dev`（随后 `sudo apt-mark auto libbz2-1.0` 还原标记 ✓）
- **结果**：`libbz2-1.0` 1.0.8-6ubuntu0.1 → 1.0.8-6build2（对齐 26.10 官方版本，标记保持 auto）；`libbz2-dev` 1.0.8-6build2 安装；`bzip2-doc` 自动带入
- **背景**：本机 libbz2-1.0 为 26.04→26.10 升级残留（26.04 安全更新版 6ubuntu0.1，修复 CVE-2026-42250——`bzip2recover` 工具越界写，libbz2 库本体不涉及；26.10 官方尚未发布对应更新）。该悬空版本导致 `libbz2-dev`（严格绑定 `= 6build2`）无法安装，阻塞整条 GTK 开发链
- **影响核实**：31 个已安装包对 libbz2-1.0 均为无版本号裸依赖；唯一严格绑定者即 libbz2-dev 自身；ABI 相同（同为上游 1.0.8）
- **副作用**：apt 连带移除了严格/传递依赖 bzip2 的 7 个包：`bzip2、dpkg-dev、build-essential、engrampa、file-roller、lintian、debhelper`。其中 `bzip2、dpkg-dev、build-essential` 在随后事务2自动回装（标记变为 auto，建议手动恢复）；**`engrampa、file-roller、lintian、debhelper` 至今未回装**（待恢复）

### 2026-11-04 01:23 ｜ 主安装（6 项显式 + 83 项自动带入）
- **命令**：`sudo apt-get install -y meson ninja-build libgtk-3-dev libxfce4panel-2.0-dev libxfce4ui-2-dev libxfconf-0-dev`
- **结果**：见 ①②③ 表；gettext 已在系统中故剔除（先查后装政策首次执行）
- **附带发现**：`libicu-dev 78.3-2ubuntu1`、`icu-devtools` 已随本事务自动带入——阶段 3（传统历法 ICU 后端）的 ICU 开发依赖**已就位**，届时无需重复安装

### 2026-11-04 ｜ 连带移除恢复（已完成 ✓）
- **命令**：`sudo apt-get install -y engrampa file-roller lintian debhelper && sudo apt-mark manual bzip2 dpkg-dev build-essential`
- **结果**：4 包恢复（ii）、3 包标记恢复 manual、`apt autoremove --simulate` 可移除清单归零，系统回到干净自洽状态

## 2026-11-14 批次 G：ICU 依赖移除记录

- **变更**：传统历法不再使用 ICU——icu-backend（运行时 dlopen 探测后端）、
  ICU 年表生成器（tools/gen-lunar-table.c）、相关测试与 meson
  partial_dependency 全部移除；农历年表改由 tools/gen-lunar-table.py
  （寿星算法，tyme4py）离线生成；批次 F3（2026-11-30）新增中国农历
  （CAS 官方数据）后端与单年日历解析器（tools/parse-cas-single-year.py，
  仅依赖 poppler-utils 的 pdftotext，无第三方 Python 库）。
- **开发依赖**：`icu-dev` 不再被构建引用（此前为 ICU 头文件/链接所需）。
  已安装的 icu-dev/libicu 系统包**保留不动**（不主动卸载；其他系统组件
  可能依赖），仅构建不再引用。
- **运行时依赖**：无变化（原 ICU 后端本就是运行时可选 dlopen，插件
  二进制从未直链 ICU——批次 G 后 ldd 复核零 ICU 引用）。
- **回退**：如需恢复 ICU 历法支持，回退批次 G 提交即可（git revert）。
