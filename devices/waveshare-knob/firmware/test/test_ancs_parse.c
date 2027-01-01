/*
 * cc -Wall -Wextra -fsanitize=address,undefined -Icomponents/knob_app \
 *    test/test_ancs_parse.c components/knob_app/ancs_parse.c -o /tmp/t && /tmp/t
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ancs_parse.h"

static size_t attr(uint8_t *p, size_t at, int id, const char *s)
{
    size_t n = strlen(s);
    p[at] = id;
    p[at + 1] = n;
    p[at + 2] = n >> 8;
    memcpy(p + at + 3, s, n);
    return at + 3 + n;
}

int main(void)
{
    const uint8_t ev[8] = { 1, 0, 0, 1, 0x78, 0x56, 0x34, 0x12 };
    ancs_event_t e;
    assert(ancs_parse_event(ev, 8, &e) && e.event == ANCS_MODIFIED && e.uid == 0x12345678);
    assert(!ancs_parse_event(ev, 7, &e));

    uint8_t req[ANCS_REQUEST_LEN];
    ancs_build_request(0x12345678, req);
    assert(req[1] == 0x78 && req[4] == 0x12 && req[7] == ANCS_TITLE_MAX - 1);

    uint8_t p[600] = { 0, 0x78, 0x56, 0x34, 0x12 };
    size_t n = attr(p, 5, 0, "com.google.Maps");
    n = attr(p, n, 1, "200 ft");
    n = attr(p, n, 2, "");
    n = attr(p, n, 3, "Turn right onto Main St");
    ancs_attrs_t a;
    for (size_t i = 0; i < n; i++) assert(ancs_parse_attrs(p, i, 0x12345678, &a) == ANCS_MORE);
    assert(ancs_parse_attrs(p, n, 0x12345678, &a) == ANCS_DONE);
    assert(!strcmp(a.app, "com.google.Maps") && !strcmp(a.title, "200 ft"));
    assert(!a.subtitle[0] && !strcmp(a.message, "Turn right onto Main St"));
    assert(ancs_parse_attrs(p, n, 1, &a) == ANCS_BAD);
    assert(ancs_is_directions_app(a.app) && !ancs_is_directions_app("net.whatsapp.WhatsApp"));

    char t[] = "0.2\xe2\x80\xafmi \xc2\xb7 Caf\xc3\xa9 O\xe2\x80\x99Neil \xf0\x9f\x9a\x97\xe2";
    ancs_plain_text(t);
    assert(!strcmp(t, "0.2 mi \xc2\xb7 Caf\xc3\xa9 O\xe2\x80\x99Neil "));

    puts("ok");
    return 0;
}
