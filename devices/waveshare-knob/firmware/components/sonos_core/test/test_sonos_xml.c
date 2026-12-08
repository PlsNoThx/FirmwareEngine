// Host-side test for the Sonos XML parsing. Run:
//   cc -std=c11 -Wall -Wextra -I.. ../sonos_xml.c test_sonos_xml.c -o /tmp/t && /tmp/t
// (from this directory). Samples are trimmed copies of real Sonos S2 responses.
#include "sonos_xml.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK_STR(a, b) do { if (strcmp((a), (b))) { printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); fails++; } } while (0)
#define CHECK_INT(a, b) do { if ((long)(a) != (long)(b)) { printf("FAIL %s:%d: %ld != %ld\n", __FILE__, __LINE__, (long)(a), (long)(b)); fails++; } } while (0)

static const char *TOPOLOGY_RESP =
    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body>"
    "<u:GetZoneGroupStateResponse xmlns:u=\"urn:schemas-upnp-org:service:ZoneGroupTopology:1\">"
    "<ZoneGroupState>&lt;ZoneGroupState&gt;&lt;ZoneGroups&gt;"
    "&lt;ZoneGroup Coordinator=\"RINCON_AAA01400\" ID=\"RINCON_AAA01400:1\"&gt;"
      "&lt;ZoneGroupMember UUID=\"RINCON_AAA01400\" Location=\"http://192.168.1.21:1400/xml/device_description.xml\" ZoneName=\"Living Room\" Icon=\"\" Configuration=\"1\"&gt;"
        "&lt;Satellite UUID=\"RINCON_SUB01400\" Location=\"http://192.168.1.29:1400/xml/device_description.xml\" ZoneName=\"Living Room\" Invisible=\"1\"/&gt;"
      "&lt;/ZoneGroupMember&gt;"
      "&lt;ZoneGroupMember UUID=\"RINCON_BBB01400\" Location=\"http://192.168.1.22:1400/xml/device_description.xml\" ZoneName=\"Kitchen\"/&gt;"
    "&lt;/ZoneGroup&gt;"
    "&lt;ZoneGroup Coordinator=\"RINCON_CCC01400\" ID=\"RINCON_CCC01400:7\"&gt;"
      "&lt;ZoneGroupMember UUID=\"RINCON_CCC01400\" Location=\"http://192.168.1.23:1400/xml/device_description.xml\" ZoneName=\"Bedroom &amp;amp; Office\"/&gt;"
      "&lt;ZoneGroupMember UUID=\"RINCON_DDD01400\" Location=\"http://192.168.1.24:1400/xml/device_description.xml\" ZoneName=\"Bedroom R\" Invisible=\"1\"/&gt;"
    "&lt;/ZoneGroup&gt;"
    "&lt;ZoneGroup Coordinator=\"RINCON_BRIDGE01400\" ID=\"RINCON_BRIDGE01400:3\"&gt;"
      "&lt;ZoneGroupMember UUID=\"RINCON_BRIDGE01400\" Location=\"http://192.168.1.30:1400/xml/device_description.xml\" ZoneName=\"BOOST\" IsZoneBridge=\"1\"/&gt;"
    "&lt;/ZoneGroup&gt;"
    "&lt;/ZoneGroups&gt;&lt;VanishedDevices&gt;&lt;/VanishedDevices&gt;&lt;/ZoneGroupState&gt;</ZoneGroupState>"
    "</u:GetZoneGroupStateResponse></s:Body></s:Envelope>";

static const char *POSITION_TRACK =
    "<s:Envelope><s:Body><u:GetPositionInfoResponse>"
    "<Track>3</Track><TrackDuration>0:04:12</TrackDuration>"
    "<TrackMetaData>&lt;DIDL-Lite xmlns:dc=&quot;http://purl.org/dc/elements/1.1/&quot; xmlns:upnp=&quot;urn:schemas-upnp-org:metadata-1-0/upnp/&quot; xmlns:r=&quot;urn:schemas-rinconnetworks-com:metadata-1-0/&quot; xmlns=&quot;urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/&quot;&gt;"
    "&lt;item id=&quot;-1&quot; parentID=&quot;-1&quot; restricted=&quot;true&quot;&gt;&lt;res protocolInfo=&quot;sonos.com-http:*:audio/mp4:*&quot; duration=&quot;0:04:12&quot;&gt;x-sonos-http:track.mp4&lt;/res&gt;"
    "&lt;r:streamContent&gt;&lt;/r:streamContent&gt;"
    "&lt;upnp:albumArtURI&gt;/getaa?s=1&amp;amp;u=x-sonos-spotify%3aspotify%253atrack%253a123&lt;/upnp:albumArtURI&gt;"
    "&lt;dc:title&gt;Simon &amp;amp; Garfunkel&#x27;s Song&lt;/dc:title&gt;"
    "&lt;upnp:class&gt;object.item.audioItem.musicTrack&lt;/upnp:class&gt;"
    "&lt;dc:creator&gt;Caf&#233; Tacvba&lt;/dc:creator&gt;"
    "&lt;upnp:album&gt;Re&lt;/upnp:album&gt;&lt;/item&gt;&lt;/DIDL-Lite&gt;</TrackMetaData>"
    "<TrackURI>x-sonos-spotify:spotify%3atrack%3a123?sid=12&amp;flags=8224&amp;sn=1</TrackURI>"
    "<RelTime>0:01:05</RelTime><AbsTime>NOT_IMPLEMENTED</AbsTime>"
    "</u:GetPositionInfoResponse></s:Body></s:Envelope>";

static const char *POSITION_RADIO =
    "<s:Envelope><s:Body><u:GetPositionInfoResponse>"
    "<Track>1</Track><TrackDuration>0:00:00</TrackDuration>"
    "<TrackMetaData>&lt;DIDL-Lite&gt;&lt;item&gt;"
    "&lt;r:streamContent&gt;Radiohead - Weird Fishes/Arpeggi&lt;/r:streamContent&gt;"
    "&lt;dc:title&gt;x-sonosapi-stream:s12345?sid=254&amp;amp;flags=8224&lt;/dc:title&gt;"
    "&lt;upnp:class&gt;object.item&lt;/upnp:class&gt;&lt;/item&gt;&lt;/DIDL-Lite&gt;</TrackMetaData>"
    "<TrackURI>x-sonosapi-stream:s12345?sid=254&amp;flags=8224&amp;sn=0</TrackURI>"
    "<RelTime>0:12:40</RelTime>"
    "</u:GetPositionInfoResponse></s:Body></s:Envelope>";

static const char *POSITION_EMPTY =
    "<s:Envelope><s:Body><u:GetPositionInfoResponse>"
    "<Track>0</Track><TrackDuration>NOT_IMPLEMENTED</TrackDuration>"
    "<TrackMetaData></TrackMetaData><TrackURI></TrackURI><RelTime>NOT_IMPLEMENTED</RelTime>"
    "</u:GetPositionInfoResponse></s:Body></s:Envelope>";

static const char *POSITION_TV =
    "<s:Envelope><s:Body><u:GetPositionInfoResponse>"
    "<TrackDuration>0:00:00</TrackDuration><TrackMetaData>NOT_IMPLEMENTED</TrackMetaData>"
    "<TrackURI>x-sonos-htastream:RINCON_AAA01400:spdif</TrackURI><RelTime>0:00:00</RelTime>"
    "</u:GetPositionInfoResponse></s:Body></s:Envelope>";

int main(void)
{
    char buf[256];

    // unescape
    strcpy(buf, "a &lt;b&gt; &amp;amp; &#233; &#x1F3B5; &bogus; &");
    sx_unescape(buf);
    CHECK_STR(buf, "a <b> &amp; \xC3\xA9 \xF0\x9F\x8E\xB5 &bogus; &");

    CHECK_INT(sx_parse_hms("0:04:12"), 252);
    CHECK_INT(sx_parse_hms("1:00:01"), 3601);
    CHECK_INT(sx_parse_hms("NOT_IMPLEMENTED"), 0);
    CHECK_INT(sx_parse_hms(""), 0);

    sx_ip_from_url("http://192.168.1.21:1400/xml/x.xml", buf, sizeof(buf));
    CHECK_STR(buf, "192.168.1.21");

    // tag prefix match must be exact
    CHECK_INT(sx_tag_text("<dc:titles>x</dc:titles><dc:title>y</dc:title>", NULL, "dc:title", buf, sizeof(buf)), 1);
    CHECK_STR(buf, "y");
    CHECK_INT(sx_tag_text("<a/>", NULL, "a", buf, sizeof(buf)), 1);
    CHECK_STR(buf, "");

    // topology
    static char topo[8192];
    strcpy(topo, TOPOLOGY_RESP);
    char *zgs = strstr(topo, "<ZoneGroupState>");
    assert(zgs);
    static char state[8192];
    sx_tag_text(topo, NULL, "ZoneGroupState", state, sizeof(state));
    sx_unescape(state);
    sx_group_t groups[SX_MAX_GROUPS];
    int n = sx_parse_zone_groups(state, groups, SX_MAX_GROUPS);
    CHECK_INT(n, 2);
    // sorted by name: "Bedroom & Office" before "Living Room"
    CHECK_STR(groups[0].members[groups[0].coordinator_index].name, "Bedroom & Office");
    CHECK_INT(groups[0].member_count, 1);
    CHECK_STR(groups[1].coordinator_uuid, "RINCON_AAA01400");
    CHECK_INT(groups[1].member_count, 2);
    CHECK_STR(groups[1].members[groups[1].coordinator_index].ip, "192.168.1.21");
    sx_group_display_name(&groups[1], buf, sizeof(buf));
    CHECK_STR(buf, "Living Room + 1");
    sx_group_display_name(&groups[0], buf, sizeof(buf));
    CHECK_STR(buf, "Bedroom & Office");

    // track
    static char resp[4096];
    sx_track_t t;
    strcpy(resp, POSITION_TRACK);
    sx_parse_position_info(resp, &t);
    CHECK_INT(t.source, SX_SOURCE_TRACK);
    CHECK_STR(t.title, "Simon & Garfunkel's Song");
    CHECK_STR(t.artist, "Caf\xC3\xA9 Tacvba");
    CHECK_STR(t.album, "Re");
    CHECK_STR(t.art_uri, "/getaa?s=1&u=x-sonos-spotify%3aspotify%253atrack%253a123");
    CHECK_INT(t.duration_s, 252);
    CHECK_INT(t.position_s, 65);

    strcpy(resp, POSITION_RADIO);
    sx_parse_position_info(resp, &t);
    CHECK_INT(t.source, SX_SOURCE_RADIO);
    CHECK_STR(t.artist, "Radiohead");
    CHECK_STR(t.title, "Weird Fishes/Arpeggi");

    strcpy(resp, POSITION_EMPTY);
    sx_parse_position_info(resp, &t);
    CHECK_INT(t.source, SX_SOURCE_NONE);
    CHECK_STR(t.title, "");

    strcpy(resp, POSITION_TV);
    sx_parse_position_info(resp, &t);
    CHECK_INT(t.source, SX_SOURCE_TV);
    CHECK_STR(t.title, "TV");

    strcpy(resp, "<s:Body><CurrentURI>x</CurrentURI><CurrentURIMetaData>&lt;DIDL-Lite&gt;&lt;item&gt;&lt;dc:title&gt;KEXP 90.3 &amp;amp; more&lt;/dc:title&gt;&lt;/item&gt;&lt;/DIDL-Lite&gt;</CurrentURIMetaData></s:Body>");
    CHECK_INT(sx_didl_title(resp, "CurrentURIMetaData", buf, sizeof(buf)), 1);
    CHECK_STR(buf, "KEXP 90.3 & more");

    strcpy(resp, "<TrackURI>x-rincon:RINCON_AAA01400</TrackURI><TrackMetaData></TrackMetaData>");
    sx_parse_position_info(resp, &t);
    CHECK_INT(t.source, SX_SOURCE_GROUPED);

    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("all sonos_xml tests passed\n");
    return 0;
}
