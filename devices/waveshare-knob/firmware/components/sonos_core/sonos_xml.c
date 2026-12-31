#include "sonos_xml.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void copy_trunc(char *out, size_t out_len, const char *src, size_t n)
{
    if (!out || out_len == 0) return;
    if (n >= out_len) {
        n = out_len - 1;
        // don't cut a UTF-8 sequence in half
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, src, n);
    out[n] = '\0';
}

static size_t utf8_encode(uint32_t cp, char *o)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        o[2] = (char)(0x80 | (cp & 0x3F)); return 3;
    }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F)); return 4;
}

size_t sx_unescape(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (*r != '&') { *w++ = *r++; continue; }
        const char *semi = strchr(r, ';');
        size_t len = semi ? (size_t)(semi - r) : 0;
        if (!semi || len > 10) { *w++ = *r++; continue; }
        if (!strncmp(r, "&lt;", 4)) { *w++ = '<'; }
        else if (!strncmp(r, "&gt;", 4)) { *w++ = '>'; }
        else if (!strncmp(r, "&amp;", 5)) { *w++ = '&'; }
        else if (!strncmp(r, "&quot;", 6)) { *w++ = '"'; }
        else if (!strncmp(r, "&apos;", 6)) { *w++ = '\''; }
        else if (r[1] == '#') {
            uint32_t cp = (r[2] == 'x' || r[2] == 'X') ? (uint32_t)strtoul(r + 3, NULL, 16)
                                                       : (uint32_t)strtoul(r + 2, NULL, 10);
            if (cp == 0 || cp > 0x10FFFF) { *w++ = *r++; continue; }
            // the encoded form is always at least as long as the UTF-8 bytes
            w += utf8_encode(cp, w);
        } else { *w++ = *r++; continue; }
        r = (char *)semi + 1;
    }
    *w = '\0';
    return (size_t)(w - s);
}

// Find "<tag" followed by '>' , ' ' or '/' (so "dc:title" doesn't match "dc:titles").
static const char *find_open(const char *xml, const char *end, const char *tag)
{
    size_t tl = strlen(tag);
    const char *p = xml;
    while ((p = strchr(p, '<')) != NULL) {
        if (end && p >= end) return NULL;
        if (!strncmp(p + 1, tag, tl)) {
            char c = p[1 + tl];
            if (c == '>' || c == ' ' || c == '/' || c == '\t' || c == '\n' || c == '\r') return p;
        }
        p++;
    }
    return NULL;
}

bool sx_tag_text(const char *xml, const char *end, const char *tag, char *out, size_t out_len)
{
    if (out && out_len) out[0] = '\0';
    const char *open = find_open(xml, end, tag);
    if (!open) return false;
    const char *gt = strchr(open, '>');
    if (!gt) return false;
    if (gt[-1] == '/') return true;  // <tag/>
    const char *body = gt + 1;
    char close[64];
    if (strlen(tag) + 4 > sizeof(close)) return false;
    close[0] = '<'; close[1] = '/';
    strcpy(close + 2, tag);
    strcat(close, ">");
    const char *c = strstr(body, close);
    if (!c || (end && c > end)) return false;
    copy_trunc(out, out_len, body, (size_t)(c - body));
    return true;
}

bool sx_attr(const char *tag_start, const char *name, char *out, size_t out_len)
{
    if (out && out_len) out[0] = '\0';
    const char *gt = strchr(tag_start, '>');
    size_t nl = strlen(name);
    const char *p = tag_start;
    while ((p = strstr(p, name)) != NULL && (!gt || p < gt)) {
        char before = p[-1];
        if ((before == ' ' || before == '\t' || before == '\n') && p[nl] == '=' && p[nl + 1] == '"') {
            const char *v = p + nl + 2;
            const char *q = strchr(v, '"');
            if (!q) return false;
            copy_trunc(out, out_len, v, (size_t)(q - v));
            return true;
        }
        p += nl;
    }
    return false;
}

uint32_t sx_parse_hms(const char *s)
{
    if (!s || !isdigit((unsigned char)s[0])) return 0;
    unsigned h = 0, m = 0, sec = 0;
    int n = 0;
    const char *p = s;
    unsigned parts[3] = {0};
    while (*p && n < 3) {
        if (!isdigit((unsigned char)*p)) return 0;
        parts[n++] = (unsigned)strtoul(p, (char **)&p, 10);
        if (*p == ':') p++;
        else break;
    }
    if (n == 3) { h = parts[0]; m = parts[1]; sec = parts[2]; }
    else if (n == 2) { m = parts[0]; sec = parts[1]; }
    else sec = parts[0];
    return h * 3600 + m * 60 + sec;
}

bool sx_ip_from_url(const char *url, char *out, size_t out_len)
{
    if (out && out_len) out[0] = '\0';
    const char *p = strstr(url, "://");
    if (!p) return false;
    p += 3;
    size_t n = strcspn(p, ":/");
    if (n == 0 || n >= out_len) return false;
    copy_trunc(out, out_len, p, n);
    return true;
}

// ---- topology ----------------------------------------------------------

static int cmp_group(const void *a, const void *b)
{
    const sx_group_t *ga = a, *gb = b;
    return strcasecmp(ga->members[ga->coordinator_index].name, gb->members[gb->coordinator_index].name);
}

int sx_parse_zone_groups(const char *xml, sx_group_t *out, int max)
{
    int count = 0;
    const char *p = xml;
    while (count < max && (p = find_open(p, NULL, "ZoneGroup")) != NULL) {
        const char *gend = strstr(p, "</ZoneGroup>");
        const char *selfclose = strchr(p, '>');
        if (selfclose && selfclose[-1] == '/') { p = selfclose; continue; }  // <ZoneGroup .../>
        if (!gend) break;

        sx_group_t *g = &out[count];
        memset(g, 0, sizeof(*g));
        g->coordinator_index = -1;
        sx_attr(p, "Coordinator", g->coordinator_uuid, sizeof(g->coordinator_uuid));
        sx_attr(p, "ID", g->id, sizeof(g->id));

        const char *m = p + 1;
        while ((m = find_open(m, gend, "ZoneGroupMember")) != NULL && g->member_count < SX_MAX_MEMBERS) {
            char buf[64];
            bool skip = false;
            if (sx_attr(m, "Invisible", buf, sizeof(buf)) && !strcmp(buf, "1")) skip = true;
            if (sx_attr(m, "IsZoneBridge", buf, sizeof(buf)) && !strcmp(buf, "1")) skip = true;
            if (!skip) {
                sx_member_t *mem = &g->members[g->member_count];
                char loc[128];
                sx_attr(m, "UUID", mem->uuid, sizeof(mem->uuid));
                sx_attr(m, "ZoneName", mem->name, sizeof(mem->name));
                sx_unescape(mem->name);
                sx_attr(m, "Location", loc, sizeof(loc));
                sx_ip_from_url(loc, mem->ip, sizeof(mem->ip));
                if (mem->uuid[0] && mem->ip[0]) {
                    if (!strcmp(mem->uuid, g->coordinator_uuid)) g->coordinator_index = g->member_count;
                    g->member_count++;
                }
            }
            m++;
        }
        if (g->coordinator_index >= 0) count++;
        p = gend + 1;
    }
    qsort(out, (size_t)count, sizeof(sx_group_t), cmp_group);
    return count;
}

void sx_group_display_name(const sx_group_t *g, char *out, size_t out_len)
{
    const char *base = g->members[g->coordinator_index].name;
    // A stereo pair or a home theatre shows up as one member, but two rooms
    // with the same name (rare) would look odd; we don't try to be clever.
    if (g->member_count > 1) {
        char tmp[64];
        copy_trunc(tmp, sizeof(tmp), base, strlen(base));
        size_t n = strlen(tmp);
        if (n + 6 < out_len) {
            memcpy(out, tmp, n);
            out[n] = '\0';
            char suffix[8];
            int extra = g->member_count - 1;
            suffix[0] = ' '; suffix[1] = '+'; suffix[2] = ' ';
            suffix[3] = (char)('0' + (extra % 10));
            suffix[4] = '\0';
            strcat(out, suffix);
            return;
        }
    }
    copy_trunc(out, out_len, base, strlen(base));
}

// ---- now playing ------------------------------------------------------

static bool starts_with(const char *s, const char *pfx) { return !strncmp(s, pfx, strlen(pfx)); }

static void tag_unescaped(const char *xml, const char *end, const char *tag, char *out, size_t n)
{
    if (sx_tag_text(xml, end, tag, out, n)) sx_unescape(out);
}

void sx_parse_position_info(char *resp, sx_track_t *out)
{
    memset(out, 0, sizeof(*out));
    char tmp[64];
    sx_tag_text(resp, NULL, "RelTime", tmp, sizeof(tmp));
    out->position_s = sx_parse_hms(tmp);
    sx_tag_text(resp, NULL, "TrackDuration", tmp, sizeof(tmp));
    out->duration_s = sx_parse_hms(tmp);

    tag_unescaped(resp, NULL, "TrackURI", out->track_uri, sizeof(out->track_uri));
    const char *uri = out->track_uri;

    if (!uri[0]) out->source = SX_SOURCE_NONE;
    else if (starts_with(uri, "x-rincon:")) out->source = SX_SOURCE_GROUPED;
    else if (starts_with(uri, "x-rincon-stream:")) out->source = SX_SOURCE_LINE_IN;
    else if (starts_with(uri, "x-sonos-htastream:")) out->source = SX_SOURCE_TV;
    else if (starts_with(uri, "x-sonosapi-stream:") || starts_with(uri, "x-rincon-mp3radio:") ||
             starts_with(uri, "aac:") || starts_with(uri, "hls-radio:") ||
             starts_with(uri, "x-sonosapi-hls:"))
        out->source = SX_SOURCE_RADIO;
    else out->source = SX_SOURCE_TRACK;

    // TrackMetaData holds an escaped DIDL-Lite document.
    char *md = strstr(resp, "<TrackMetaData>");
    if (md) {
        md += strlen("<TrackMetaData>");
        char *mend = strstr(md, "</TrackMetaData>");
        if (mend) {
            *mend = '\0';
            if (strcmp(md, "NOT_IMPLEMENTED") != 0) {
                sx_unescape(md);
                tag_unescaped(md, NULL, "dc:title", out->title, sizeof(out->title));
                tag_unescaped(md, NULL, "dc:creator", out->artist, sizeof(out->artist));
                tag_unescaped(md, NULL, "upnp:album", out->album, sizeof(out->album));
                tag_unescaped(md, NULL, "upnp:albumArtURI", out->art_uri, sizeof(out->art_uri));

                char sc[192];
                tag_unescaped(md, NULL, "r:streamContent", sc, sizeof(sc));
                if (sc[0] && !starts_with(sc, "ZPSTR_")) {
                    // Most stations send "Artist - Title".
                    char *dash = strstr(sc, " - ");
                    if (dash) {
                        *dash = '\0';
                        copy_trunc(out->artist, sizeof(out->artist), sc, strlen(sc));
                        copy_trunc(out->title, sizeof(out->title), dash + 3, strlen(dash + 3));
                    } else {
                        copy_trunc(out->title, sizeof(out->title), sc, strlen(sc));
                        out->artist[0] = '\0';
                    }
                } else if (out->source == SX_SOURCE_RADIO) {
                    // dc:title is often the stream URL or file name; drop it
                    if (strstr(out->title, "://") || strstr(out->title, ".m3u") || strstr(out->title, "?"))
                        out->title[0] = '\0';
                }
            }
        }
    }
    if (out->source == SX_SOURCE_LINE_IN && !out->title[0]) strcpy(out->title, "Line-In");
    if (out->source == SX_SOURCE_TV) { strcpy(out->title, "TV"); out->artist[0] = '\0'; }
}

bool sx_didl_title(char *resp, const char *element, char *out, size_t out_len)
{
    if (out_len) out[0] = '\0';
    char open[48], close[48];
    if (strlen(element) + 4 > sizeof(open)) return false;
    strcpy(open, "<"); strcat(open, element); strcat(open, ">");
    strcpy(close, "</"); strcat(close, element); strcat(close, ">");
    char *md = strstr(resp, open);
    if (!md) return false;
    md += strlen(open);
    char *mend = strstr(md, close);
    if (!mend) return false;
    *mend = '\0';
    sx_unescape(md);
    tag_unescaped(md, NULL, "dc:title", out, out_len);
    return out[0] != '\0';
}
