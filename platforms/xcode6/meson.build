if not is_linux
  error('platform xcode6 is Linux-only')
endif

augma_platform_sources += files(
  'xcode6_state.c',
  'system_xcode6.c',
  'player_xcode6.c',
  'devmod_hdmi.c',
  'devmod_antenna.c',
  'devmod_led.c',
)
augma_platform_registry += '#include "platforms/xcode6/registry.inc"'
