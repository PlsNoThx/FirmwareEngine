// Pure-C helpers for the bits of Sonos XML we need. No ESP-IDF, no heap:
// everything works in caller buffers so it can be unit-tested on a PC
// (see test/test_sonos_xml.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Decode &lt; &gt; &amp; &quot; &apos; &#NN; &#xNN; in place. Returns new length.
size_t sx_unescape(char *s);

// Copy the text between <tag ...> and </tag> into out (truncated, always
// NUL-terminated). Matches the tag name exactly, prefix included
// ("dc:title"). Returns true if the tag was found (even if empty).
// If end is non-NULL, the search stops there.
bool sx_tag_text(const char *xml, const char *end, const char *tag, char *out, size_t out_len);

// Copy attribute value name="..." from a start tag that begins at tag_start
// (the '<'). Returns true if found.
bool sx_attr(const char *tag_start, const char *name, char *out, size_t out_len);

// "H:MM:SS" -> seconds. Returns 0 for "NOT_IMPLEMENTED" / empty / junk.
uint32_t sx_parse_hms(const char *s);

// "http://192.168.1.20:1400/xml/..." -> "192.168.1.20"
bool sx_ip_from_url(const char *url, char *out, size_t out_len);

// ---- Zone group topology ------------------------------------------------

#define SX_MAX_GROUPS 16
#define SX_MAX_MEMBERS 16

typedef struct {
    char uuid[40];
    char name[48];
    char ip[16];
} sx_member_t;

typedef struct {
    char id[64];
    char coordinator_uuid[40];
    int member_count;           // visible, non-bridge members only
    sx_member_t members[SX_MAX_MEMBERS];
    int coordinator_index;      // index into members[]
} sx_group_t;

// Parse the (already unescaped) ZoneGroupState XML. Skips invisible members,
// bridges/boosts, and groups whose coordinator isn't visible. Returns the
// number of groups written, sorted by coordinator room name.
int sx_parse_zone_groups(const char *xml, sx_group_t *out, int max);

// "Kitchen", or "Kitchen + 2" for a group of three.
void sx_group_display_name(const sx_group_t *g, char *out, size_t out_len);

// ---- Now playing ---------------------------------------------------------

typedef enum {
    SX_SOURCE_TRACK = 0,  // queue / streaming service track
    SX_SOURCE_RADIO,      // radio stream (title comes from streamContent)
    SX_SOURCE_LINE_IN,
    SX_SOURCE_TV,
    SX_SOURCE_NONE,       // nothing loaded
    SX_SOURCE_GROUPED,    // this player follows another coordinator (x-rincon:)
} sx_source_t;

typedef struct {
    char title[128];
    char artist[96];
    char album[96];
    char art_uri[512];   // as given: relative ("/getaa?...") or absolute
    char track_uri[192];
    uint32_t position_s;
    uint32_t duration_s;
    sx_source_t source;
} sx_track_t;

// Title of an escaped DIDL document held in <element> (e.g. the station name
// in GetMediaInfo's CurrentURIMetaData). Modifies resp.
bool sx_didl_title(char *resp, const char *element, char *out, size_t out_len);

// Parse a GetPositionInfo SOAP response body (raw, still escaped). The
// response buffer is modified (DIDL is unescaped in place).
void sx_parse_position_info(char *resp, sx_track_t *out);

#ifdef __cplusplus
}
#endif
