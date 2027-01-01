/* Private to the knob_app component. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "knob_app.h"

void knob_board_init(void);
void knob_board_backlight_raw(uint8_t percent);
void knob_board_backlight_dim(bool dim, uint8_t dim_percent);
int  knob_board_encoder_take_detents(void);

/* Touch gestures are queued from the LVGL indev callback and dispatched from
 * the launcher's timer, both in the LVGL task, so no locking is needed. */
void knob_input_push(const knob_input_t *in);
bool knob_input_pop(knob_input_t *out);
bool knob_launcher_wants_drag(void);   /* the app in front set KNOB_NEEDS_DRAG */

void knob_wifi_init(void);

/* Lock (lock.c), driven from the launcher's timer */
void knob_lock_boot(void);
bool knob_lock_active(void);
void knob_lock_input(const knob_input_t *in);
void knob_lock_tick(void);
void knob_lock_idle(uint32_t idle_s, bool screen_off);

/* ble.c: the shared NimBLE host */
bool knob_ble_host_start(void);
bool knob_ble_running(void);
uint8_t knob_ble_own_addr_type(void);

/* crash.c: call once NVS is up */
void knob_crash_init(void);
