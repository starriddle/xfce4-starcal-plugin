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

plugin_deps = [gtk_dep, panel_dep, ui_dep, xfconf_dep]

prefix = get_option('prefix')
plugin_libdir = join_paths(prefix, get_option('libdir'), 'xfce4', 'panel', 'plugins')
plugin_datadir = join_paths(prefix, get_option('datadir'), 'xfce4', 'panel', 'plugins')

# config.h：gettext 包名与 locale 目录
i18n = import('i18n')
conf = configuration_data()
conf.set_quoted('GETTEXT_PACKAGE', meson.project_name())
conf.set_quoted('LOCALEDIR', join_paths(prefix, get_option('localedir')))
configure_file(
    input: 'config.h.in',
    output: 'config.h',
    configuration: conf,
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

plugin_sources = files(
    'panel-plugin/plugin.c',
    'panel-plugin/panel-button.c',
    'panel-plugin/calendar-window.c',
    'panel-plugin/settings-store.c',
    'panel-plugin/settings-dialog.c',
    'core/format.c',
    'core/clock.c',
    'features/features.c',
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

# 翻译定义见 po/meson.build
subdir('po')
