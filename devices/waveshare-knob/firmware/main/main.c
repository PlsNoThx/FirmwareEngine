#include "knob_os.h"

extern const knob_app_t *const knob_apps[];
extern const size_t knob_app_count;

void app_main(void)
{
    knob_os_start(knob_apps, knob_app_count);
}
