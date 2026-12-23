project(
    'xfce4-starcal-plugin', 'c',
    version: '0.1.0',
    license: 'GPL-2.0-or-later',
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

# 开发期依赖：GLib（工具/测试可直接链接）
# （批次 G：ICU 全面移除——年表改由 tools/gen-lunar-table.py 从寿星算法生成，
# 运行时与传统历法不再有任何 ICU 依赖）
glib_dep = dependency('glib-2.0')
gio_dep = dependency('gio-2.0')

plugin_deps = [gtk_dep, panel_dep, ui_dep, xfconf_dep, gio_dep]

prefix = get_option('prefix')
plugin_libdir = join_paths(prefix, get_option('libdir'), 'xfce4', 'panel', 'plugins')
plugin_datadir = join_paths(prefix, get_option('datadir'), 'xfce4', 'panel', 'plugins')

# config.h：gettext 包名与 locale 目录
i18n = import('i18n')
conf = configuration_data()
conf.set_quoted('GETTEXT_PACKAGE', meson.project_name())
# 语言切换 UI 开关（meson_options.txt：发布构建 -Dlanguage-switcher=false）
conf.set10('CAL_LANGUAGE_SWITCHER', get_option('language-switcher'))
conf.set_quoted('LOCALEDIR', join_paths(prefix, get_option('localedir')))
conf.set_quoted('FESTIVAL_DATADIR', join_paths(prefix, get_option('datadir'), 'xfce4-starcal-plugin', 'festivals'))
conf.set_quoted('PLUGIN_VERSION', meson.project_version())
configure_file(
    input: 'config.h.in',
    output: 'config.h',
    configuration: conf,
)


inc = include_directories('.')

# 农历压缩年表生成器已改由 tools/gen-lunar-table.py（寿星，批次 F/G）承担。

# 插件描述文件（msgfmt --desktop 由 po 合并本地化）
i18n.merge_file(
    input: 'data/starcal.desktop.in',
    output: 'starcal.desktop',
    type: 'desktop',
    po_dir: 'po',
    install: true,
    install_dir: plugin_datadir,
)

# 节日数据文件（design.md §3.15）：系统级 festivals 目录只装国际日 +
# 模板（阶段 9 用户定夺：中文节日/节气/法定假日为扩展数据，不再内置
# 安装，源码 data-extra/festivals/ 供用户下载后放入用户目录）；模板
# 文件仅作加载器首次运行复制到用户目录的源，加载器只读 *.conf，
# .template 永不解析
install_data(
    files(
        'data/festivals/international-days.conf',
        'data/festivals/custom.conf.template',
        'data/festivals/new-festivals.conf.template',
    ),
    install_dir: join_paths(prefix, get_option('datadir'), 'xfce4-starcal-plugin', 'festivals'),
)

plugin_sources = files(
    'panel-plugin/plugin.c',
    'panel-plugin/panel-button.c',
    'panel-plugin/calendar-window.c',
    'panel-plugin/calendar-grid.c',
    'panel-plugin/popup-modules.c',
    'panel-plugin/settings-store.c',
    'panel-plugin/settings-dialog.c',
    'panel-plugin/format-row.c',
    'core/format.c',
    'core/clock.c',
    'core/i18n.c',
    'core/log.c',
    'features/features.c',
    'features/traditional/chinese-lunar.c',
    'features/traditional/festival-data.c',
    'features/traditional/traditional.c',
    'features/worldclock/worldclock.c',
    'features/worldclock/worldclock-module.c',
    'features/worldclock/worldclock-settings.c',
    'features/weather/weather.c',
    'features/weather/weather-http.c',
    'features/weather/weather-module.c',
)

shared_module(
    'starcal',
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
    ],
    include_directories: inc,
    dependencies: [glib_dep, dependency('gio-2.0')],
    install: false,
)
test('festival-data', test_festival_data,
     env: ['FESTIVAL_EXTRA_DIR=' + join_paths(meson.project_source_root(),
                                              'data-extra', 'festivals')])

# （ICU 运行时后端测试随批次 G ICU 移除删除）

# 弹窗框架与网格结构测试（widget 阶段需显示环境；--show 进入截图模式）
test_popup_ui = executable(
    'test-popup-ui',
    [
        'tests/test-popup-ui.c',
        'panel-plugin/calendar-grid.c',
        'panel-plugin/popup-modules.c',
        'panel-plugin/calendar-window.c',
        'panel-plugin/settings-store.c',
        'panel-plugin/format-row.c',
        'core/clock.c',
        'core/format.c',
        'features/features.c',
        'features/traditional/chinese-lunar.c',
        'features/traditional/festival-data.c',
        'features/traditional/traditional.c',
        'features/worldclock/worldclock.c',
        'features/worldclock/worldclock-module.c',
        'features/worldclock/worldclock-settings.c',
        'features/weather/weather.c',
        'features/weather/weather-http.c',
        'features/weather/weather-module.c',
    ],
    include_directories: inc,
    dependencies: plugin_deps + [glib_dep],
    install: false,
)
test('popup-ui', test_popup_ui,
     env: ['LANGUAGE=zh_CN', 'LC_ALL=zh_CN.UTF-8',           # 历法显示名等 _() 断言确定性
           'FESTIVAL_EXTRA_DIR=' + join_paths(meson.project_source_root(),
                                              'data-extra', 'festivals')])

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

# 天气数据层与 HTTP 解析离线单测（weather.com.cn；不联网）
test_weather = executable(
    'test-weather',
    [
        'tests/test-weather.c',
        'features/weather/weather.c',
        'features/weather/weather-http.c',
    ],
    include_directories: inc,
    dependencies: [glib_dep, gio_dep],
    install: false,
)
test('weather', test_weather)

# 节气数据测试（阶段 5 批次 A）：官方数据文件锚点/计数/间隔/副行
test_solar_terms = executable(
    'test-solar-terms',
    [
        'tests/test-solar-terms.c',
        'features/traditional/festival-data.c',
        'features/traditional/chinese-lunar.c',
    ],
    include_directories: inc,
    dependencies: [glib_dep, dependency('gio-2.0')],
    install: false,
)
test('solar-terms', test_solar_terms,
     env: ['FESTIVAL_EXTRA_DIR=' + join_paths(meson.project_source_root(),
                                              'data-extra', 'festivals')])

# 持久日志：默认 info 以上 / starcal_debug 开启 debug（各起独立进程，
# 因为环境变量只在首次 cal_log_init 时读取一次）
test_log = executable(
    'test-log',
    ['tests/test-log.c', 'core/log.c'],
    include_directories: inc,
    dependencies: [glib_dep],
    install: false,
)
test('log-default', test_log)
test('log-debug', test_log, args: ['debug'],
     env: ['starcal_debug=1'])

# 翻译定义见 po/meson.build
subdir('po')
