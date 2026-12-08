#pragma once
#include "core/types.h"

void augma_error_set_locale(const char *locale);
void augma_error_info(AugmaError *e, const char *code, const char *what,
                      const char *why, const char *next);
