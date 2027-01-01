/*
 * knob_app.h - the contract between Knob OS (the launcher) and each app.
 *
 * An app is one `const knob_app_t` exported by its own component and listed
 * once in main/apps.c. The launcher owns the screen, the input devices and the
 * radios; the app owns what it draws inside the root object it is handed.
 *
 * Threading: enter(), input() and leave() run in the LVGL task with the LVGL
 * lock already held. Anything an app does from its own task that touches LVGL
 * must take knob_lvgl_lock() first. init() runs once at boot, before the
 * launcher is shown, without the lock and without any UI.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "knob_services.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    KNOB_IN_ROTATE,       /* knob turned; delta = detents, + is clockwise */
    KNOB_IN_TAP,          /* short touch anywhere; x, y = where */
    KNOB_IN_LONG_PRESS,   /* touch held ~0.7 s; unhandled = go home */
    KNOB_IN_SWIPE_LEFT,
    KNOB_IN_SWIPE_RIGHT,
    KNOB_IN_SWIPE_UP,
    KNOB_IN_SWIPE_DOWN,   /* unhandled = go home */
    KNOB_IN_DRAG,         /* only for apps with KNOB_NEEDS_DRAG; replaces swipes */
} knob_input_kind_t;

typedef enum {
    KNOB_DRAG_START,      /* finger moved past the tap slop; dx, dy = movement so far */
    KNOB_DRAG_MOVE,       /* dx, dy = movement since the previous drag event */
    KNOB_DRAG_END,        /* finger lifted; dx, dy = last movement (often 0) */
} knob_drag_phase_t;

typedef struct {
    knob_input_kind_t kind;
    int16_t delta;        /* KNOB_IN_ROTATE only */
    int16_t x, y;         /* touch events: where the touch started, 0..359;
                             KNOB_IN_DRAG: where the finger is now */
    knob_drag_phase_t phase;  /* KNOB_IN_DRAG only */
    int16_t dx, dy;           /* KNOB_IN_DRAG only */
} knob_input_t;

/* What an app needs switched on while it is in front. */
#define KNOB_NEEDS_WIFI (1u << 0)
#define KNOB_NEEDS_BLE  (1u << 1)
/* Touch movement arrives as KNOB_IN_DRAG start/move/end instead of swipes
 * (so swipe-down doesn't go home; long press still does). */
#define KNOB_NEEDS_DRAG (1u << 2)

typedef struct knob_app {
    const char *id;           /* short, stable, lowercase: "sonos"; also its NVS namespace by convention */
    const char *name;         /* shown under the icon: "Sonos" */
    const void *icon;         /* LV_SYMBOL_* string or an lv_image_dsc_t*, as for lv_image_set_src() */
    uint32_t needs;           /* KNOB_NEEDS_* */
    uint32_t accent_rgb;      /* 0xRRGGBB, tints the launcher ring and the app's chrome */

    void (*init)(void);                     /* optional: boot, no UI */
    void (*enter)(lv_obj_t *root);          /* required: build UI into root (360x360, black, round) */
    bool (*input)(const knob_input_t *in);  /* optional: return true if handled */
    void (*leave)(void);                    /* optional: stop timers/tasks; launcher deletes root after */
} knob_app_t;

/* Leave the current app and return to the launcher ring. Safe from input(). */
void knob_go_home(void);

/* Battery charge, 0..100, or -1 if unknown. */
int knob_battery_percent(void);

/* How long the finger now on the screen has been there; 0 if none is. If one
 * is and x isn't NULL, *x gets where it came down. */
uint32_t knob_touch_held_ms(int *x);

#ifdef __cplusplus
}
#endif
