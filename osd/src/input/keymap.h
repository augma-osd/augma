#pragma once
#include "core/types.h"

typedef struct AugmaKeymap AugmaKeymap;

AugmaKeymap *augma_keymap_load(const char *name_or_path);
void         augma_keymap_free(AugmaKeymap *km);
AugmaAction  augma_keymap_lookup(const AugmaKeymap *km, uint32_t evdev_code);
bool         augma_keymap_has_action(const AugmaKeymap *km, AugmaAction a);
bool         augma_keymap_should_repeat(const AugmaKeymap *km, AugmaAction a);
uint32_t     augma_keymap_repeat_delay_ms(const AugmaKeymap *km);
uint32_t     augma_keymap_repeat_rate_hz(const AugmaKeymap *km);

int32_t      augma_evdev_code_from_name(const char *name);
