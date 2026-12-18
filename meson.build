# Augma — transparent Wayland TV OSD framework.
project('augma', 'c',
  version : '0.1.0',
  license : 'MIT',
  meson_version : '>=0.63.0',
  default_options : [
    'prefix=/usr',
    'sysconfdir=/etc',
    'localstatedir=/var',
    'c_std=gnu11',
    'warning_level=2',
    'buildtype=debugoptimized',
  ],
)

cc = meson.get_compiler('c')
add_project_arguments(cc.get_supported_arguments([
  '-Wno-unused-parameter',
  '-Wno-missing-field-initializers',
  '-Wundef',
  '-Wvla',
  '-Werror=implicit-function-declaration',
  '-Werror=return-type',
  '-Werror=incompatible-pointer-types',
]), language : 'c')

is_linux = host_machine.system() == 'linux'
if is_linux
  add_project_arguments('-D_GNU_SOURCE', language : 'c')
endif

augma_datadir = get_option('prefix') / get_option('datadir') / 'augma'
augma_sysconfdir = get_option('prefix') / get_option('sysconfdir') / 'augma'

build_conf = configuration_data()
build_conf.set_quoted('AUGMA_VERSION', meson.project_version())
build_conf.set_quoted('AUGMA_DATADIR', augma_datadir)
build_conf.set_quoted('AUGMA_LOCALEDIR', get_option('prefix') / get_option('localedir'))
build_conf.set_quoted('AUGMA_BUILD_LOCALEDIR', meson.project_build_root() / 'po')
build_conf.set_quoted('AUGMA_DEFAULT_CONFIG', augma_sysconfdir / 'config.json')
build_conf.set_quoted('AUGMA_DEFAULT_PROFILE', get_option('default_profile'))
build_conf.set_quoted('AUGMA_DEFAULT_STATE_DIR', get_option('default_state_dir'))
build_conf.set_quoted('AUGMA_SOURCE_ROOT', meson.project_source_root())
configure_file(output : 'augma-build-config.h', configuration : build_conf)
build_inc = include_directories('.')
subdir('po')

want_compositor = get_option('compositor').require(is_linux,
  error_message : 'augma-compositor requires Linux (wlroots)')
want_wayland_client = get_option('wayland').require(is_linux,
  error_message : 'the augma-osd Wayland front-end requires Linux')

# Wayland protocol code generation (Linux only).
wl_protocols_dep = dependency('wayland-protocols', version : '>=1.24',
  required : false, disabler : false)
wl_scanner = find_program('wayland-scanner', native : true, required : false)
have_protocols = is_linux and wl_protocols_dep.found() and wl_scanner.found()
if have_protocols
  subdir('protocol')
endif

fs = import('fs')
if fs.is_dir('compositor')
  subdir('compositor')
endif

# Platform adapter modules (OSD side). Each platforms/<p>/meson.build appends to
# these three lists; osd/meson.build consumes them.
augma_platform_sources = []
augma_platform_deps = []
augma_platform_registry = []   # lines like '#include "platforms/xcode6/registry.inc"'
foreach p : get_option('platforms')
  subdir('platforms' / p)
endforeach

if fs.is_dir('osd')
  subdir('osd')
endif

foreach d : ['profiles', 'keymaps']
  if fs.is_dir(d)
    if d == 'profiles' and get_option('buildtype') == 'release'
      install_subdir(d, install_dir : augma_datadir,
                     exclude_files : ['preview.json', 'desktop-dev.json'])
    else
      install_subdir(d, install_dir : augma_datadir)
    endif
  endif
endforeach
