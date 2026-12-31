/*
 * crash.c - remember why the knob last crashed, so it can be read on an iPad
 * (the update page shows it) without plugging in a cable.
 *
 * The panic handler is wrapped to note the reason, task and backtrace in RTC
 * memory, which survives the restart; the next boot saves it to NVS. Turn the
 * addresses into file and line with the matching knob_os.elf:
 *   xtensa-esp32s3-elf-addr2line -pfiaC -e knob_os.elf <addresses>
 */
#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_private/panic_internal.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "xtensa_context.h"
#include "knob_internal.h"

#define MAGIC 0x4b4e4f43u   /* "CONK" */

static RTC_NOINIT_ATTR struct {
    uint32_t magic;
    char text[320];
} s_rtc;

static char s_last[440];

/* No printf in a panic: append by hand. */
static void add(const char *s)
{
    size_t n = strnlen(s_rtc.text, sizeof s_rtc.text - 1);
    while (s && *s && n < sizeof s_rtc.text - 1) s_rtc.text[n++] = *s++;
    s_rtc.text[n] = 0;
}

static void add_hex(uint32_t v)
{
    char b[12] = " 0x";
    for (int i = 0; i < 8; i++) b[3 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 0xF];
    b[11] = 0;
    add(b);
}

void __real_esp_panic_handler(panic_info_t *info);

void __wrap_esp_panic_handler(panic_info_t *info)
{
    s_rtc.magic = MAGIC;
    s_rtc.text[0] = 0;
    add(g_panic_abort && g_panic_abort_details ? g_panic_abort_details : info->reason);
    add(" | task ");
    TaskHandle_t task = xTaskGetCurrentTaskHandle();
    add(task ? pcTaskGetName(task) : "?");
    add(" |");
    const XtExcFrame *x = info->frame;
    if (x) {
        esp_backtrace_frame_t f = {.pc = x->pc, .sp = x->a1, .next_pc = x->a0, .exc_frame = x};
        add_hex(esp_cpu_process_stack_pc(f.pc));
        for (int i = 0; i < 16 && f.next_pc; i++) {
            if (!esp_backtrace_get_next_frame(&f)) break;
            add_hex(esp_cpu_process_stack_pc(f.pc));
        }
    }
    __real_esp_panic_handler(info);
}

void knob_crash_init(void)
{
    const char *kind = NULL;
    switch (esp_reset_reason()) {
    case ESP_RST_PANIC: kind = "crash"; break;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: kind = "watchdog"; break;
    case ESP_RST_BROWNOUT: kind = "brownout (power dipped)"; break;
    default: break;
    }
    nvs_handle_t h;
    if (nvs_open("crash", NVS_READWRITE, &h) != ESP_OK) return;
    if (kind) {
        s_rtc.text[sizeof s_rtc.text - 1] = 0;
        snprintf(s_last, sizeof s_last, "%s on %s: %s", kind, esp_app_get_description()->version,
                 s_rtc.magic == MAGIC ? s_rtc.text : "");
        nvs_set_str(h, "last", s_last);
        nvs_commit(h);
    } else {
        size_t n = sizeof s_last;
        if (nvs_get_str(h, "last", s_last, &n) != ESP_OK) s_last[0] = 0;
    }
    nvs_close(h);
    s_rtc.magic = 0;
}

const char *knob_crash_last(void) { return s_last; }

static char s_note[96];

void knob_note_set(const char *note) { strlcpy(s_note, note ? note : "", sizeof s_note); }
const char *knob_note(void) { return s_note; }
