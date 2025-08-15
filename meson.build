project('traybuddy', 'c',
  version: '0.1.0',
  default_options : ['c_std=c11', 'warning_level=2'])

gtk = dependency('gtk+-3.0', version: '>=3.0')
gio = dependency('gio-2.0')

executable('traybuddy', 'main.c',
  dependencies: [gtk, gio],
  install: true)
