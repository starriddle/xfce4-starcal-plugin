project(
    'xfce4-calendar-plugin', 'c',
    version: '0.1.0',
    meson_version: '>= 0.56.0',
    default_options: [
        'c_std=c11',
        'warning_level=2',
    ],
)

# 版本策略（docs/design.md §4）：Xfce 各库严格 pin >= 4.20.0
gtk_dep = dependency('gtk+-3.0', version: '>= 3.24.0')
panel_dep = dependency('libxfce4panel-2.0', version: '>= 4.20.0')
ui_dep = dependency('libxfce4ui-2', version: '>= 4.20.0')
xfconf_dep = dependency('libxfconf-0', version: '>= 4.20.0')

# 开发期依赖：GLib（工具/测试可直接链接）与 ICU（农历年表生成器、一致性测试、
# 批次 C 起 icu-backend 仅头文件编译——运行时 dlopen，插件不链接 ICU）
glib_dep = dependency('glib-2.0')
gmodule_dep = dependency('gmodule-2.0')    # icu-backend 运行时 dlopen
icu_dep = dependency('icu-i18n')
icu_headers_dep = icu_dep.partial_dependency(compile_args: true, includes: true)

plugin_deps = [gtk_dep, panel_dep, ui_dep, xfconf_dep]
plugin_deps += icu_headers_dep    # 批次 C：仅头文件（partial_dependency，不链接）

prefix = get_option('prefix')
plugin_libdir = join_paths(prefix, get_option('libdir'), 'xfce4', 'panel', 'plugins')
plugin_datadir = join_paths(prefix, get_option('datadir'), 'xfce4', 'panel', 'plugins')

# config.h：gettext 包名与 locale 目录
i18n = import('i18n')
conf = configuration_data()
conf.set_quoted('GETTEXT_PACKAGE', meson.project_name())
conf.set_quoted('LOCALEDIR', join_paths(prefix, get_option('localedir')))
conf.set_quoted('FESTIVAL_DATADIR', join_paths(prefix, get_option('datadir'), 'xfce4-calendar-plugin', 'festivals'))
configure_file(
    input: 'config.h.in',
    output: 'config.h',
    configuration: conf,
)

# 开发期依赖：GLib（工具/测试可直接链接）与 ICU（农历年表生成器、一致性测试、
# 批次 C 起 icu-backend 仅头文件编译——运行时 dlopen，插件不链接 ICU）
# （定义已上移至 plugin_deps 之前）

inc = include_directories('.')

# 农历压缩年表离线生成器（design.md §3.10）：一次性开发期工具，不入安装。
# 用法：./build/tools/gen-lunar-table > features/traditional/lunar-table.h
executable(
    'gen-lunar-table',
    'tools/gen-lunar-table.c',
    include_directories: inc,
    dependencies: [glib_dep, icu_dep],
    install: false,
)

# 插件描述文件（msgfmt --desktop 由 po 合并本地化）
i18n.merge_file(
    input: 'data/calendar.desktop.in',
    output: 'calendar.desktop',
    type: 'desktop',
    po_dir: 'po',
    install: true,
    install_dir: plugin_datadir,
)

# 节日数据文件（design.md §3.15）：系统级 festivals 目录；模板文件仅作
# 加载器首次运行复制到用户目录的源，加载器只读 *.conf，.template 永不解析
install_data(
    files(
        'data/festivals/chinese-traditional-festival.conf',
        'data/festivals/chinese-modern-observance.conf',
        'data/festivals/chinese-statutory-holidays-2026.conf',
        'data/festivals/chinese-statutory-holidays-2027.conf',
        'data/festivals/international-days.conf',
        'data/festivals/chinese-solar-term-hko.conf',
        'data/festivals/chinese-solar-term-sx.conf',
        'data/festivals/custom.conf.template',
        'data/festivals/new-festivals.conf.template',
    ),
    install_dir: join_paths(prefix, get_option('datadir'), 'xfce4-calendar-plugin', 'festivals'),
)

plugin_sources = files(
    'panel-plugin/plugin.c',
    'panel-plugin/panel-button.c',
    'panel-plugin/calendar-window.c',
    'panel-plugin/calendar-grid.c',
    'panel-plugin/popup-modules.c',
    'panel-plugin/settings-store.c',
    'panel-plugin/settings-dialog.c',
    'core/format.c',
    'core/clock.c',
    'features/features.c',
    'features/traditional/chinese-lunar.c',
    'features/traditional/festival-data.c',
    'features/traditional/traditional.c',
    'features/traditional/icu-backend.c',
    'features/worldclock/worldclock.c',
    'features/worldclock/worldclock-module.c',
    'features/worldclock/worldclock-settings.c',
)

shared_module(
    'calendar',
    plugin_sources,
    include_directories: include_directories('.'),
    c_args: [
        '-DG_LOG_DOMAIN="@0@"'.format(meson.project_name()),
    ],
    dependencies: plugin_deps,
    install: true,
    install_dir: plugin_libdir,
)

# 农历运行时换算验证（design.md §3.18，批次 F）：C 查表换算 vs 寿星
# 生成数据的期望样本（tests/lunar-oracle-sx.txt，gen-lunar-table.py
# --oracle 生成；数据层即权威，验证对象为实现），仅 meson test，
# 不安装、不进插件 .so。
test_lunar_sx = executable(
    'test-lunar-sx',
    ['tests/test-lunar-sx.c', 'features/traditional/chinese-lunar.c'],
    include_directories: inc,
    dependencies: [glib_dep],
    install: false,
)
test('lunar-runtime', test_lunar_sx,
     env: ['ORACLE_FILE=' + join_paths(meson.current_source_dir(),
                                       'tests', 'lunar-oracle-sx.txt')])

# 节日数据加载器无头单测（design.md §3.15）：夹具两级目录 + 真实安装数据冒烟
test_festival_data = executable(
    'test-festival-data',
    [
        'tests/test-festival-data.c',
        'features/traditional/festival-data.c',
        'features/traditional/chinese-lunar.c',
        'features/traditional/icu-backend.c',
    ],
    include_directories: inc,
    dependencies: [glib_dep, gmodule_dep, icu_dep, dependency('gio-2.0')],
    install: false,
)
test('festival-data', test_festival_data)

# ICU 运行时后端测试（批次 C）：可用路径 + 降级注入（全链接 icu-i18n 与 gmodule）
test_icu_backend = executable(
    'test-icu-backend',
    [
        'tests/test-icu-backend.c',
        'features/traditional/icu-backend.c',
        'features/traditional/festival-data.c',
        'features/traditional/chinese-lunar.c',
    ],
    include_directories: inc,
    dependencies: [glib_dep, icu_dep, dependency('gio-2.0'), dependency('gmodule-2.0')],
    install: false,
)
test('icu-backend', test_icu_backend)

# 弹窗框架与网格结构测试（widget 阶段需显示环境；--show 进入截图模式）
test_popup_ui = executable(
    'test-popup-ui',
    [
        'tests/test-popup-ui.c',
        'panel-plugin/calendar-grid.c',
        'panel-plugin/popup-modules.c',
        'panel-plugin/calendar-window.c',
        'panel-plugin/settings-store.c',
        'core/clock.c',
        'features/features.c',
        'features/traditional/chinese-lunar.c',
        'features/traditional/festival-data.c',
        'features/traditional/traditional.c',
        'features/traditional/icu-backend.c',
        'features/worldclock/worldclock.c',
        'features/worldclock/worldclock-module.c',
        'features/worldclock/worldclock-settings.c',
    ],
    include_directories: inc,
    dependencies: plugin_deps + [glib_dep, gmodule_dep],
    install: false,
)
test('popup-ui', test_popup_ui)

# 世界时钟数据层单测（阶段 4 批次 A，design.md §3.20）：条目编解码/时区校验/
# UTC 偏移量/zone.tab 候选表
test_worldclock = executable(
    'test-worldclock',
    [
        'tests/test-worldclock.c',
        'features/worldclock/worldclock.c',
    ],
    include_directories: inc,
    dependencies: [glib_dep, dependency('gio-2.0')],
    install: false,
)
test('worldclock', test_worldclock)

# 节气数据测试（阶段 5 批次 A）：官方数据文件锚点/计数/间隔/副行
test_solar_terms = executable(
    'test-solar-terms',
    [
        'tests/test-solar-terms.c',
        'features/traditional/festival-data.c',
        'features/traditional/chinese-lunar.c',
        'features/traditional/icu-backend.c',
    ],
    include_directories: inc,
    dependencies: [glib_dep, gmodule_dep, icu_headers_dep,
                   dependency('gio-2.0')],
    install: false,
)
test('solar-terms', test_solar_terms)

# 翻译定义见 po/meson.build
subdir('po')
