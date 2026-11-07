# 翻译目标：ninja -C build xfce4-calendar-plugin-pot / -update-po
# 读同目录 LINGUAS / POTFILES.in / *.po
# --from-code=UTF-8：源码含中文注释（提取串邻接行会被 xgettext 解码），
# 不声明编码时 xgettext 按 ASCII 校验报错（阶段 4 批次 E 修正）
i18n = import('i18n')
i18n.gettext(meson.project_name(), args: ['--keyword=_', '--keyword=N_',
                                          '--from-code=UTF-8'])
