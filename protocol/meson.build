# Generates server + client headers and private code for the protocols Augma uses.
# Owned by the `compositor` worker (consumed read-only by osd/).
wl_protocol_dir = wl_protocols_dep.get_variable('pkgdatadir')

augma_protocols = {
  'xdg-shell' : wl_protocol_dir / 'stable' / 'xdg-shell' / 'xdg-shell.xml',
  # Copied verbatim from wlroots 0.15.1 protocol/ (layer-shell v4).
  'wlr-layer-shell-unstable-v1' : meson.current_source_dir() / 'wlr-layer-shell-unstable-v1.xml',
}

# Names match what wlroots 0.15/0.16 public headers #include:
#   "xdg-shell-protocol.h", "wlr-layer-shell-unstable-v1-protocol.h"
protocol_server_h = {}
protocol_client_h = {}
protocol_code = {}
foreach name, xml : augma_protocols
  id = name.underscorify()
  protocol_server_h += { name : custom_target(id + '_server_h',
    input : xml, output : name + '-protocol.h',
    command : [wl_scanner, 'server-header', '@INPUT@', '@OUTPUT@']) }
  protocol_client_h += { name : custom_target(id + '_client_h',
    input : xml, output : name + '-client-protocol.h',
    command : [wl_scanner, 'client-header', '@INPUT@', '@OUTPUT@']) }
  protocol_code += { name : custom_target(id + '_code',
    input : xml, output : name + '-protocol.c',
    command : [wl_scanner, 'private-code', '@INPUT@', '@OUTPUT@']) }
endforeach

protocol_inc = include_directories('.')
