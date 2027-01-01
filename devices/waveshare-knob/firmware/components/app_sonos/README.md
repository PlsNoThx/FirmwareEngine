# Sonos app

Controls Sonos speakers straight over home Wi-Fi. No hub, no Sonos account, no cloud: the knob
talks to the speakers the same way the Sonos app does on the local network (UPnP/SOAP on port 1400).

## Using it

**Now playing** (what opens first):

| Do this | It does |
|---|---|
| Turn the knob | Volume. Ticks round the edge light up to the level, a white dot marks it, and the number shows in the middle while you turn. Turning fast moves in steps of 2. A click is felt at 0 and 100. |
| Tap | Play / pause (radio stations that can't pause are stopped instead) |
| Swipe left | Next track |
| Swipe right | Previous track |
| Swipe up | Menu: Rooms, Speakers, Volume, Input |
| Swipe down, or hold | Back to the launcher |

The screen uses Knob OS's minimal look (`knob_ui.h`): black, a tick dial, white for the song, grey for the rest. Album art is a circle in the middle; while paused it dims under a play symbol. The room name is at the top in grey.
A group shows as "Kitchen + 2", and turning the knob moves the whole group's volume, keeping the
speakers' levels relative to each other (the same as the group volume slider in the Sonos app).

**The menu** has four pages (the dots at the top); swipe left or right between them, swipe down to go back.
Turn to move through a list.

| Page | Tap does | Hold does |
|---|---|---|
| Rooms | Control that room or group | |
| Speakers | Add the speaker to the group, or take it out (a tick marks members). "All speakers" groups the whole house | Only that speaker: the others leave and the music stays with it |
| Volume | Open one speaker of the group, then turn to set just its level; tap when done. The knob on the now-playing screen still moves the whole group, keeping the differences | |
| Input | Play Music (the queue), a soundbar's TV, or any speaker's line-in on this group | |

The knob stays with the room you picked in Rooms, in whatever group that room is now (including when
you regroup from the Sonos app). If you take that room out of the group you are editing, the knob stays with the group.
The last room you picked is remembered after a restart.

TV shows only while the soundbar is in the group; if another speaker is running the group, the soundbar
takes it over first. Line-in shows for speakers that have the socket, plugged in or not. Bluetooth (Move,
Roam, Era) can't be switched over the network, and Spotify or AirPlay can only be started from the phone.
"Music" goes back to the queue, not to a radio station that was playing before.

## How it works

```
components/sonos_core/    no UI. Discovery, rooms, commands, polling, album art.
  sonos_core.c              the Sonos task (SOAP) and the art task (download + decode)
  sonos_net.c               SSDP discovery, SOAP POST, HTTP(S) GET
  sonos_xml.c               parsing the Sonos XML (pure C, tested on a PC)
  sonos_plan.c              what to send to whom for grouping and inputs (pure C, tested on a PC)
  sonos_art.c               JPEG -> 360x360 RGB565, centre crop, bilinear scale
components/app_sonos/     the screens, plugs into Knob OS as `app_sonos`
```

- **Finding speakers**: first it tries the speaker it used last time (IP saved in NVS), which is
  instant. If that fails, an SSDP search (three multicast M-SEARCHes, up to 3 s). One speaker is
  enough: it lists every room and group in the house (`GetZoneGroupState`).
- **Now playing**: polled once a second while the app is on screen, nothing while it isn't
  (`GetTransportInfo`, `GetPositionInfo`; volume and mute every other second). The room list is
  re-read every 30 s, and at once if our speaker turns out to have joined another group.
- **Volume**: turns are added up and sent as one relative change (`SetRelativeVolume`, or
  `SetRelativeGroupVolume` after `SnapshotGroupVolume` for groups), so a fast spin is one request,
  not twenty. For 1.5 s after a turn the speaker's own reading is ignored so the ring doesn't jump.
- **Grouping**: a speaker joins with `SetAVTransportURI x-rincon:<coordinator>`, leaves with
  `BecomeCoordinatorOfStandaloneGroup`; if it was running the group, `DelegateGroupCoordinationTo`
  hands the music on first.
- **Inputs**: `x-rincon-queue:`, `x-rincon-stream:` (line-in) and `x-sonos-htastream:...:spdif` (TV).
  Which speakers have them is read once from `/xml/device_description.xml` (AudioIn, HTControl),
  the first time the Input page opens.
- **Album art**: fetched on its own task so it never slows the knob. Sonos' `/getaa` URLs, and
  https art URLs from services (using the certificate bundle). Baseline JPEG only; progressive
  JPEGs and PNGs show the plain background instead. Max 600 KB download, about 260 KB of PSRAM
  per decoded image.
- **Radio**: the station name comes from `GetMediaInfo`; "Artist - Title" from the stream is split
  into the two lines.

## Testing

The XML parsing and the grouping plans have PC tests:

```sh
cd components/sonos_core/test
cc -std=gnu11 -Wall -Wextra -I.. ../sonos_xml.c test_sonos_xml.c -o /tmp/t && /tmp/t
cc -std=c11 -Wall -Wextra -I.. ../sonos_plan.c test_sonos_plan.c -o /tmp/p && /tmp/p
```

## Not tried yet on the real knob

It builds with the launcher (ESP-IDF 5.4.2, LVGL 9.2) but hasn't run on the hardware or against
Ian's speakers. First things to check:
- [ ] It finds the speakers (watch `idf.py monitor` for `found player` and `group(s); selected`).
      If SSDP never answers (some mesh routers drop multicast), the fix is a "speaker IP" setting.
- [ ] Volume follows the knob without lag, and the direction feels right.
- [ ] Album art colours are right. If they look wrong while the launcher's own colours are fine,
      the byte order in `sonos_art.c` is the suspect.
- [ ] One speaker's volume inside a group.
- [ ] Grouping, taking out the speaker that runs the group, "only this one", line-in and TV against real speakers.
- [ ] Next/previous swipes aren't confused with the launcher's swipe down.

## Ideas for later

- GENA event subscriptions instead of polling (instant updates, less Wi-Fi, better battery).
- Favourites and playlists list (`Browse` on `FV:2`), with tap to play.
- Mute on a gesture; sleep timer.
- Show the position as a thin inner ring.
