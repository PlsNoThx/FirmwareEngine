/*
 * ancs_parse.h - the byte formats of Apple Notification Center Service.
 * Plain C with no ESP-IDF, so test/test_ancs_parse.c runs on a computer.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ANCS_APP_MAX      48
#define ANCS_TITLE_MAX    96
#define ANCS_SUBTITLE_MAX 96
#define ANCS_MESSAGE_MAX  160
#define ANCS_REQUEST_LEN  15

enum { ANCS_ADDED = 0, ANCS_MODIFIED = 1, ANCS_REMOVED = 2 };

typedef struct {
    uint8_t event;
    uint32_t uid;
} ancs_event_t;

typedef struct {
    char app[ANCS_APP_MAX];
    char title[ANCS_TITLE_MAX];
    char subtitle[ANCS_SUBTITLE_MAX];
    char message[ANCS_MESSAGE_MAX];
} ancs_attrs_t;

typedef enum { ANCS_MORE, ANCS_DONE, ANCS_BAD } ancs_result_t;

/* A Notification Source packet. */
bool ancs_parse_event(const uint8_t *p, size_t n, ancs_event_t *out);
/* Control Point request for app id, title, subtitle and message of one notification. */
void ancs_build_request(uint32_t uid, uint8_t out[ANCS_REQUEST_LEN]);
/* The Data Source reply so far (it arrives in pieces; pass all of it each time). */
ancs_result_t ancs_parse_attrs(const uint8_t *p, size_t n, uint32_t uid, ancs_attrs_t *out);
/* Rewrite UTF-8 in place to what the screen's ASCII font can draw. */
void ancs_plain_text(char *s);
/* True for the navigation apps the knob shows. */
bool ancs_is_directions_app(const char *app);
