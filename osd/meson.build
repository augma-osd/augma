cairo_dep = dependency('cairo', version : '>=1.16')
pangocairo_dep = dependency('pangocairo', version : '>=1.44')
jsonc_dep = dependency('json-c', version : '>=0.15')
threads_dep = dependency('threads')
intl_dep = dependency('intl')
math_dep = cc.find_library('m', required : false)

curl_dep = dependency('libcurl', version : '>=7.68', required : get_option('curl'))
pcsc_dep = dependency('libpcsclite', required : get_option('pcsc'))
fc_dep = dependency('fontconfig', required : false)
systemd_dep = dependency('libsystemd', required : false)
aribtlv_dep = dependency('libaribtlv', required : false)
aribcaption_dep = dependency('libaribcaption', required : false)
augma_proto_dep = dependency('augma-protocol', version : '>=1.1.0', required : false)

osd_c_args = []
if get_option('buildtype') != 'release'
  osd_c_args += ['-DAUGMA_HAVE_MOCK=1']
endif
osd_core_deps = [cairo_dep, pangocairo_dep, jsonc_dep, threads_dep, math_dep, intl_dep]

augma_proto_fallback_sources = []
if augma_proto_dep.found()
  osd_core_deps += augma_proto_dep
else
  proto_dir = meson.project_source_root() / '../augma-protocol'
  proto_inc = proto_dir / 'include'
  proto_ctl = proto_dir / 'src/ctl.c'
  if not fs.is_file(proto_ctl)
    error('augma-protocol not found via pkg-config and fallback ' + proto_ctl + ' does not exist')
  endif
  augma_proto_fallback_sources += custom_target(
    'augma-protocol-ctl-c',
    input : proto_ctl,
    output : 'augma_protocol_ctl.c',
    command : ['cp', '@INPUT@', '@OUTPUT@'],
  )
  osd_c_args += ['-I' + proto_inc]
endif

install_headers('src/plugin/overlay.h', subdir : 'augma/plugin')
install_headers('src/backend/tv/tv.h', subdir : 'augma/backend/tv')
install_headers('src/core/host.h', 'src/core/loop.h', 'src/core/worker.h',
                'src/core/types.h', 'src/core/settings.h', 'src/core/system.h',
                subdir : 'augma/core')
install_headers('src/presenter/presenter.h', subdir : 'augma/presenter')
install_headers('src/frontend/frontend.h', subdir : 'augma/frontend')
import('pkgconfig').generate(
  name : 'Augma Overlay SDK',
  filebase : 'augma-overlay',
  description : 'Augma in-process overlay plugin headers',
  version : meson.project_version(),
  subdirs : 'augma',
  requires : 'cairo',
)

osd_sources_system = files('src/backend/system/posix.c')
if systemd_dep.found()
  osd_core_deps += systemd_dep
  osd_c_args += ['-DAUGMA_HAVE_SYSTEMD=1']
  osd_sources_system += files('src/backend/system/systemd_clock.c')
endif
if aribtlv_dep.found()
  osd_core_deps += aribtlv_dep
  osd_c_args += ['-DAUGMA_HAVE_ARIBTLV=1']
endif
if aribtlv_dep.found() and aribcaption_dep.found()
  osd_core_deps += aribcaption_dep
  osd_c_args += ['-DAUGMA_HAVE_CAPTION=1']
  osd_sources_caption = files('src/caption/b24.c', 'src/caption/b62.c', 'src/caption/render.c', 'src/caption/session.c')
else
  osd_sources_caption = []
endif
if fc_dep.found()
  osd_core_deps += fc_dep
  osd_c_args += ['-DAUGMA_HAVE_FONTCONFIG=1']
endif

platforms_inc = configure_file(
  input : 'src/core/augma_platforms.inc.in',
  output : 'augma_platforms.inc',
  configuration : {
    'AUGMA_PLATFORM_REGISTRY' : '\n'.join(augma_platform_registry),
  },
)

osd_lib_sources = files(
  'src/broadcast_clock.c',
  'src/broadcast_clock_service.c',
  'src/core/types.c',
  'src/core/log.c',
  'src/core/errors.c',
  'src/core/loop.c',
  'src/core/worker.c',
  'src/core/config.c',
  'src/core/settings_registry.c',
  'src/core/core_settings.c',
  'src/core/endpoints.c',
  'src/core/model.c',
  'src/core/ui.c',
  'src/core/app.c',
  'src/core/tuner_hotplug.c',
  'src/core/registry.c',
  'src/plugin/process.c',
  'src/presenter/presenter.c',
  'src/util/json_util.c',
  'src/util/strbuf.c',
  'src/util/logo_cache.c',
  'src/util/qr.c',
  'src/input/keymap.c',
  'src/input/evdev_names.c',
  'src/theme/theme_registry.c',
  'src/theme/draw_util.c',
  'src/themes/sao/sao_theme.c',
  'src/themes/sao/sao_primitives.c',
  'src/themes/sao/sao_splash.c',
  'src/themes/sao/sao_ota.c',
  'src/themes/sao/sao_about.c',
  'src/themes/sao/sao_conflict.c',
  'src/themes/sao/sao_scan_wizard.c',
  'src/themes/sao/sao_banner.c',
  'src/themes/sao/sao_drawer.c',
  'src/themes/sao/sao_settings.c',
  'src/themes/sao/sao_zap.c',
  'src/themes/sao/sao_alert.c',
  'src/themes/sao/sao_volume.c',
  'src/themes/normal/normal_theme.c',
  'src/themes/normal/normal_primitives.c',
  'src/themes/normal/normal_banner.c',
  'src/themes/normal/normal_drawer.c',
  'src/themes/normal/normal_settings.c',
  'src/themes/normal/normal_overlays.c',
  'src/themes/normal/normal_scan_wizard.c',
  'src/backend/player/noop.c',
  'src/backend/player/router.c',
  'src/plugin/input.c',
  'src/plugin/session.c',
  'src/backend/device/device.c',
)
if get_option('buildtype') != 'release'
  osd_lib_sources += files('src/backend/tv/mock.c', 'src/backend/tv/mock_data.c',
                           'src/backend/device/mock.c')
endif
osd_lib_sources += osd_sources_system
osd_lib_sources += osd_sources_caption
osd_lib_sources += augma_proto_fallback_sources

if fs.is_file('src/backend/device/procinfo.c')
  osd_lib_sources += files('src/backend/device/procinfo.c')
  osd_c_args += ['-DAUGMA_HAVE_PROCINFO=1']
endif

if fs.is_file('src/backend/device/ota.c')
  osd_lib_sources += files('src/backend/device/ota.c')
  osd_c_args += ['-DAUGMA_HAVE_OTA=1']
endif

if fs.is_file('src/backend/player/exec.c')
  osd_lib_sources += files('src/backend/player/exec.c')
  osd_c_args += ['-DAUGMA_HAVE_EXEC_PLAYER=1']
endif

if curl_dep.found() and fs.is_file('src/util/http.c')
  osd_core_deps += curl_dep
  osd_c_args += ['-DAUGMA_HAVE_CURL=1']
  osd_lib_sources += files(
    'src/util/http.c',
    'src/util/stream_pump.c',
    'src/backend/tv/mirakurun.c',
    'src/backend/tv/mirakurun_parse.c',
  )
endif

if pcsc_dep.found() and fs.is_file('src/backend/device/pcsc.c')
  osd_core_deps += pcsc_dep
  osd_c_args += ['-DAUGMA_HAVE_PCSC=1']
  osd_lib_sources += files('src/backend/device/pcsc.c')
endif

osd_core_inc = [build_inc, include_directories('src', '.')]

libaugma_osd = static_library('augma-osd',
  osd_lib_sources,
  include_directories : osd_core_inc,
  c_args : osd_c_args,
  dependencies : osd_core_deps,
)

osd_exe_sources = files(
  'src/main.c',
  'src/preview/preview.c',
)
osd_exe_inc = osd_core_inc
osd_exe_c_args = osd_c_args
osd_exe_deps = osd_core_deps + augma_platform_deps
osd_exe_sources += augma_platform_sources

if want_wayland_client.allowed() and have_protocols and fs.is_file('src/frontend/wayland/wl_frontend.c')
  wl_client_dep = dependency('wayland-client', version : '>=1.20', required : want_wayland_client)
  if wl_client_dep.found()
    osd_exe_deps += wl_client_dep
    osd_exe_c_args += ['-DAUGMA_HAVE_WAYLAND=1']
    osd_exe_inc += [protocol_inc]
    osd_exe_sources += files(
      'src/frontend/wayland/wl_frontend.c',
      'src/wl/shm.c',
    )
    osd_exe_sources += [
      protocol_client_h['xdg-shell'],
      protocol_client_h['wlr-layer-shell-unstable-v1'],
      protocol_code['xdg-shell'],
      protocol_code['wlr-layer-shell-unstable-v1'],
    ]
  endif
endif

executable('augma-osd',
  osd_exe_sources,
  link_with : libaugma_osd,
  include_directories : osd_exe_inc,
  c_args : osd_exe_c_args,
  dependencies : osd_exe_deps,
  install : true,
)

install_data('../config/config.example.json', '../config/config.schema.json',
  install_dir : augma_datadir)
install_data('../dist/systemd/augma-osd.service',
  install_dir : get_option('prefix') / 'lib/systemd/system')
