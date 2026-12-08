if not want_compositor.allowed() or not have_protocols
  if want_compositor.enabled()
    error('augma-compositor: wayland-protocols / wayland-scanner missing')
  endif
  subdir_done()
endif

wlroots = dependency('wlroots-0.18', required : false)
if not wlroots.found()
  wlroots = dependency('wlroots', version : ['>=0.15.0', '<0.17.0'], required : want_compositor)
endif
if not wlroots.found()
  subdir_done()
endif

m_dep = cc.find_library('m', required : false)

executable('augma-compositor',
  files(
    'src/main.c',
    'src/config.c',
    'src/output.c',
    'src/layers.c',
    'src/xdg.c',
    'src/input.c',
  ),
  protocol_server_h['xdg-shell'],
  protocol_server_h['wlr-layer-shell-unstable-v1'],
  include_directories : [build_inc, protocol_inc],
  c_args : ['-DWLR_USE_UNSTABLE'],
  dependencies : [
    wlroots,
    dependency('wayland-server', version : '>=1.20'),
    dependency('xkbcommon'),
    dependency('pixman-1'),
    dependency('libdrm'),
    dependency('json-c', version : '>=0.15'),
    m_dep,
  ],
  install : true,
)

install_data('../dist/systemd/augma-compositor.service',
  install_dir : get_option('prefix') / 'lib/systemd/system')

# Optional lightweight layer-shell test client for compositor acceptance tests (not installed).
wl_client_dep = dependency('wayland-client', version : '>=1.20', required : false)
if wl_client_dep.found()
  rt_dep = cc.find_library('rt', required : false)
  executable('augma-test-layer',
    files('tests/test_layer_client.c'),
    protocol_client_h['wlr-layer-shell-unstable-v1'],
    protocol_code['wlr-layer-shell-unstable-v1'],
    protocol_code['xdg-shell'],
    include_directories : [protocol_inc],
    dependencies : [wl_client_dep, rt_dep],
    install : false,
  )
endif
