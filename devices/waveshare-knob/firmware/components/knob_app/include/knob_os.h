/* knob_os.h - start Knob OS with a list of apps (called once from app_main). */
#pragma once
#include <stddef.h>
#include "knob_app.h"

#ifdef __cplusplus
extern "C" {
#endif

void knob_os_start(const knob_app_t *const *apps, size_t count);

#ifdef __cplusplus
}
#endif
