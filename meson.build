project('hyprbolic', 'cpp',
  version: '1.0',
  default_options: ['buildtype=release'],
)

cpp_compiler = meson.get_compiler('cpp')
if cpp_compiler.has_argument('-std=c++23')
  add_global_arguments('-std=c++23', language: 'cpp')
elif cpp_compiler.has_argument('-std=c++2b')
  add_global_arguments('-std=c++2b', language: 'cpp')
else
  error('Could not configure current C++ compiler (' + cpp_compiler.get_id() + ' ' + cpp_compiler.version() + ') with required C++ standard (C++23)')
endif

add_project_arguments(
  [
    '-Wno-narrowing',
  ],
  language: 'cpp')

src = files('main.cpp', 'overview.cpp', 'BolicGesture.cpp', 'OverviewPassElement.cpp', 'DiskRenderer.cpp')

shared_module(meson.project_name(), src,
  name_prefix: '',
  dependencies: [
    dependency('hyprland').partial_dependency(compile_args: true, includes: true),
    dependency('lua').partial_dependency(compile_args: true, includes: true),
    dependency('pixman-1'),
    dependency('libdrm'),
    dependency('pangocairo'),
    dependency('libinput'),
    dependency('libudev'),
    dependency('wayland-server'),
    dependency('xkbcommon'),
  ],
  install: true,
)
