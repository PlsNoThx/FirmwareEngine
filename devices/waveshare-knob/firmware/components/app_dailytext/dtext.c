/* dtext.c - see dtext.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dtext.h"

#define MAX_FILE (64 * 1024)   /* day files are ~15 KB; anything far bigger isn't one */

static uint16_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

/* Inflate one zip entry into a new 0-terminated buffer. */
static char *unpack(const dt_io_t *io, const dt_entry_t *e)
{
    uint8_t h[30];
    if (!e->usize || e->usize > MAX_FILE || e->csize > MAX_FILE) return NULL;
    if (!io->read(io->ctx, e->offset, h, sizeof h) || le32(h) != 0x04034b50) return NULL;
    int method = le16(h + 8);
    uint32_t data = e->offset + 30 + le16(h + 26) + le16(h + 28);
    uint8_t *in = io->alloc(e->csize + 1);
    char *out = io->alloc(e->usize + 1);
    bool ok = in && out && io->read(io->ctx, data, in, e->csize);
    if (ok && method == 8) ok = io->inflate(io->ctx, in, e->csize, (uint8_t *)out, e->usize);
    else if (ok && method == 0 && e->csize == e->usize) memcpy(out, in, e->usize);
    else ok = false;
    io->free(in);
    if (!ok) { io->free(out); return NULL; }
    out[e->usize] = 0;
    return out;
}

/* ---------------- markup to what the screen fonts can draw ---- */
static const char *screen_text(uint32_t c)
{
    static char one[4];
    if (c < 128) { one[0] = c < 32 ? ' ' : (char)c; one[1] = 0; return one; }
    switch (c) {
    case 0x02B9: return "'";
    case 0x00B6: return "par. ";
    case 0x00A0: case 0x202F: return " ";
    case 0x00B7: case 0x00AD: case 0x200B: return "";
    case 0x2014: return " \xe2\x80\x94 ";   /* room for the line to wrap */
    }
    /* Accented Latin letters and curly punctuation (knob_app's fonts). */
    if (c >= 0x00A1 && c <= 0x017F) {
        one[0] = (char)(0xC0 | c >> 6); one[1] = (char)(0x80 | (c & 0x3F)); one[2] = 0;
        return one;
    }
    if (c == 0x2013 || (c >= 0x2018 && c <= 0x201E) || c == 0x2022 || c == 0x2026) {
        one[0] = (char)0xE2; one[1] = (char)(0x80 | (c >> 6 & 0x3F)); one[2] = (char)(0x80 | (c & 0x3F)); one[3] = 0;
        return one;
    }
    return "";
}

static uint32_t next_char(const char **p, const char *end)
{
    const uint8_t *s = (const uint8_t *)*p;
    uint32_t c = *s++;
    if (c == '&') {
        const char *semi = memchr(s, ';', (const char *)end - (const char *)s);
        if (semi && semi - (const char *)s <= 8) {
            const char *n = (const char *)s;
            *p = semi + 1;
            if (*n == '#') return n[1] == 'x' ? strtoul(n + 2, NULL, 16) : strtoul(n + 1, NULL, 10);
            if (!strncmp(n, "amp;", 4)) return '&';
            if (!strncmp(n, "lt;", 3)) return '<';
            if (!strncmp(n, "gt;", 3)) return '>';
            if (!strncmp(n, "quot;", 5)) return '"';
            if (!strncmp(n, "apos;", 5)) return '\'';
            return ' ';
        }
    }
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more) c &= 0x3F >> more;
    while (more-- && (const char *)s < end) c = c << 6 | (*s++ & 0x3F);
    *p = (const char *)s;
    return c;
}

/* Append the text between from and to, tags dropped and spaces collapsed. */
static void add_text(char *out, size_t cap, const char *from, const char *to)
{
    size_t n = strlen(out);
    bool tag = false;
    while (from < to) {
        if (*from == '<') { tag = true; from++; continue; }
        if (tag) { if (*from++ == '>') tag = false; continue; }
        const char *a = screen_text(next_char(&from, to));
        if (*a == ' ' && (!n || out[n - 1] == ' ' || out[n - 1] == '\n')) a++;
        size_t len = strlen(a);
        if (n + len < cap) { memcpy(out + n, a, len); n += len; }   /* whole letters only */
        else break;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

static const char *const MONTHS[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December",
};

/* Is this a day's page? Its <h2> reads "Friday, January 1". */
static bool page_date(const char *x, int *month, int *day)
{
    if (!strstr(x, "themeScrp")) return false;
    const char *h = strstr(x, "<h2");
    const char *end = h ? strstr(h, "</h2>") : NULL;
    if (!end) return false;
    char text[64] = "";
    add_text(text, sizeof text, h, end);
    const char *comma = strchr(text, ',');
    if (!comma) return false;
    char name[16];
    if (sscanf(comma + 1, " %15s %d", name, day) != 2 || *day < 1 || *day > 31) return false;
    for (int m = 0; m < 12; m++) {
        if (!strcmp(name, MONTHS[m])) { *month = m + 1; return true; }
    }
    return false;
}

int dt_build_index(const dt_io_t *io, uint32_t size, dt_index_t *ix)
{
    memset(ix, 0, sizeof *ix);
    /* End-of-directory record: at the very end unless there's a zip comment. */
    uint8_t tail[1024];
    uint32_t n = size < sizeof tail ? size : sizeof tail;
    if (n < 22 || !io->read(io->ctx, size - n, tail, n)) return 0;
    int at = (int)n - 22;
    while (at >= 0 && le32(tail + at) != 0x06054b50) at--;
    if (at < 0) return 0;
    uint32_t count = le16(tail + at + 10), pos = le32(tail + at + 16);

    int found = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t h[46];
        char name[128];
        if (!io->read(io->ctx, pos, h, sizeof h) || le32(h) != 0x02014b50) break;
        uint32_t len = le16(h + 28);
        uint32_t next = pos + 46 + len + le16(h + 30) + le16(h + 32);
        if (len < sizeof name && io->read(io->ctx, pos + 46, name, len)) {
            name[len] = 0;
            if (len > 6 && !strcmp(name + len - 6, ".xhtml") && !strstr(name, "extracted")) {
                dt_entry_t e = { le32(h + 42), le32(h + 20), le32(h + 24) };
                char *x = unpack(io, &e);
                int month, day;
                if (x && page_date(x, &month, &day) && !ix->day[month - 1][day - 1].usize) {
                    ix->day[month - 1][day - 1] = e;
                    found++;
                }
                io->free(x);
            }
        }
        pos = next;
    }
    return found;
}

#define DASH " \xe2\x80\x94 "
/* "...care for us. - Acts 20:28." -> the scripture gets a line of its own. A long
 * tail after a dash is just part of the sentence. */
static void split_cite(dt_day_t *d)
{
    char *dash = NULL;
    for (char *p = d->body; (p = strstr(p, DASH)); p += sizeof DASH - 1) dash = p;
    if (!dash) return;
    const char *tail = dash + sizeof DASH - 1;
    if (strlen(tail) >= 70 || strchr(tail, '\n') || !strpbrk(tail, "0123456789")) return;
    snprintf(d->cite, sizeof d->cite, "\xe2\x80\x94%s", tail);
    size_t n = strlen(d->cite);
    if (d->cite[n - 1] == '.') d->cite[n - 1] = 0;
    *dash = 0;
}

bool dt_load_day(const dt_io_t *io, const dt_index_t *ix, int month, int day, dt_day_t *out)
{
    memset(out, 0, sizeof *out);
    if (month < 1 || month > 12 || day < 1 || day > 31) return false;
    char *x = unpack(io, &ix->day[month - 1][day - 1]);
    if (!x) return false;

    const char *theme = strstr(x, "themeScrp");
    const char *theme_end = theme ? strstr(theme, "</p>") : NULL;
    if (theme_end) {
        theme = strchr(theme, '>');
        add_text(out->quote, sizeof out->quote, theme + 1, theme_end);
        /* "...of truth. \u2014 1 Tim. 2:3, 4." -> quote, reference */
        char *dash = NULL;
        for (char *p = out->quote; (p = strstr(p, DASH)); p += sizeof DASH - 1) dash = p;
        if (dash && strlen(dash + sizeof DASH - 1) + 3 < sizeof out->ref) {
            snprintf(out->ref, sizeof out->ref, "\xe2\x80\x94%s", dash + sizeof DASH - 1);
            *dash = 0;
            size_t r = strlen(out->ref);
            if (r && out->ref[r - 1] == '.') out->ref[r - 1] = 0;
        }
    }

    const char *body = strstr(x, "class=\"bodyTxt\"");
    const char *end = body ? strstr(body, "</div>") : NULL;
    for (const char *p = body; end && (p = strstr(p, "<p")) && p < end; ) {
        const char *open = strchr(p, '>'), *close = strstr(p, "</p>");
        if (!open || !close) break;
        size_t n = strlen(out->body);
        if (n && n + 3 < sizeof out->body) strcat(out->body, "\n\n");
        /* The publication reference that ends the comment starts at this span. */
        const char *src = strstr(open, "id=\"pcitationsource");
        const char *stop = close;
        if (src && src < close) {
            while (src > open && *src != '<') src--;
            stop = src;
            add_text(out->source, sizeof out->source, src, close);
        }
        add_text(out->body, sizeof out->body, open + 1, stop);
        p = close + 4;
    }
    split_cite(out);
    io->free(x);
    return out->quote[0] && out->body[0];
}
