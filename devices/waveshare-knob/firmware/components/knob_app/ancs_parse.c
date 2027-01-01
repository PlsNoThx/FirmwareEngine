#include <string.h>
#include "ancs_parse.h"

bool ancs_parse_event(const uint8_t *p, size_t n, ancs_event_t *out)
{
    if (n < 8 || p[0] > ANCS_REMOVED) return false;
    out->event = p[0];
    out->uid = (uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
    return true;
}

void ancs_build_request(uint32_t uid, uint8_t out[ANCS_REQUEST_LEN])
{
    const uint8_t req[ANCS_REQUEST_LEN] = {
        0, /* get notification attributes */
        uid, uid >> 8, uid >> 16, uid >> 24,
        0,                                   /* app id */
        1, ANCS_TITLE_MAX - 1, 0,            /* title, max length */
        2, ANCS_SUBTITLE_MAX - 1, 0,         /* subtitle */
        3, ANCS_MESSAGE_MAX - 1, 0,          /* message */
    };
    memcpy(out, req, sizeof req);
}

ancs_result_t ancs_parse_attrs(const uint8_t *p, size_t n, uint32_t uid, ancs_attrs_t *out)
{
    if (n < 5) return ANCS_MORE;
    uint32_t got = (uint32_t)p[1] | (uint32_t)p[2] << 8 | (uint32_t)p[3] << 16 | (uint32_t)p[4] << 24;
    if (p[0] != 0 || got != uid) return ANCS_BAD;

    char *dst[4] = { out->app, out->title, out->subtitle, out->message };
    const size_t cap[4] = { sizeof out->app, sizeof out->title, sizeof out->subtitle, sizeof out->message };
    size_t at = 5;
    for (int i = 0; i < 4; i++) {
        if (n - at < 3) return ANCS_MORE;
        if (p[at] != i) return ANCS_BAD;
        size_t len = (size_t)p[at + 1] | (size_t)p[at + 2] << 8;
        at += 3;
        if (n - at < len) return ANCS_MORE;
        size_t copy = len < cap[i] - 1 ? len : cap[i] - 1;
        memcpy(dst[i], p + at, copy);
        dst[i][copy] = 0;
        at += len;
    }
    return ANCS_DONE;
}

/* What the screen fonts can draw beyond ASCII (see tools/gen_fonts.sh). */
static bool drawable(uint32_t c)
{
    return (c >= 0x00A1 && c <= 0x017F && c != 0x00AD) || (c >= 0x0218 && c <= 0x021B) || c == 0x1E9E ||
           c == 0x2013 || c == 0x2014 || (c >= 0x2018 && c <= 0x201E) || c == 0x2022 || c == 0x2026 ||
           c == 0x2032 || c == 0x2033 || c == 0x20AC || c == 0x2122;
}

void ancs_plain_text(char *s)
{
    const unsigned char *r = (const unsigned char *)s;
    char *w = s;
    while (*r) {
        const unsigned char *start = r;
        uint32_t c = *r++;
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (extra) c &= 0x3F >> extra;
        else if (c >= 0x80) continue;
        for (; extra && (*r & 0xC0) == 0x80; extra--) c = c << 6 | (*r++ & 0x3F);
        if (extra) continue;   /* cut off by the length limit */

        if (c < 0x80) *w++ = (char)c;
        else if (c == 0x00A0 || c == 0x202F || (c >= 0x2000 && c <= 0x200A)) *w++ = ' ';
        else if (drawable(c)) while (start < r) *w++ = (char)*start++;
        else if (c == 0x2010 || c == 0x2011 || c == 0x2012 || c == 0x2015) *w++ = '-';
        /* anything else (emoji, arrows, direction marks) is dropped */
    }
    *w = 0;
}

bool ancs_is_directions_app(const char *app)
{
    return !strcmp(app, "com.google.Maps") || !strcmp(app, "com.apple.Maps") ||
           !strcmp(app, "com.waze.iphone");
}
