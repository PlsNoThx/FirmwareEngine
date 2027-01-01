# Knob OS

Firmware for the [Waveshare knob](../README.md): one launcher, several apps. Turn the knob to
pick an app on the ring, tap the screen to open it, swipe down (or hold a finger on the screen)
to come back.

| App | Status | Needs |
|---|---|---|
| Daily Text | Built, not yet tried on the knob: the day's scripture and comment from Examining the Scriptures Daily. Downloads the year's official EPUB from jw.org once, then works offline. Turn to scroll, swipe sideways for other days, tap for today, swipe up for the time zone (US Eastern to start) | Wi-Fi once a year |
| Sonos | Works: volume, play/pause, next/prev, rooms, album art; grouping and input switching (not yet tried on speakers) (see components/app_sonos/README.md) | Wi-Fi |
| Muninn | Built, not yet tried on the knob: Muninn's globe drawn on the knob (zoom on the encoder, drag to move, tap a coin), linked live to the phone. See `components/app_muninn/README.md` | Wi-Fi |
| Mesh (Meshtastic) | Placeholder; [plan](plans/mesh.md): Heltec V4 or RAK over BLE | BLE |
| Espresso | Placeholder; [plan](plans/espresso.md): screen for a GaggiMate PID mod in the Lelit PL041 | Wi-Fi |
| Pebble | Built, not yet tried on the knob: turn to roll a rough random rock until it wears into a sphere (typically 10 to 17 turns of the knob, longer for harder stones; wireframe about 12); tap or swipe sideways for marble, sandstone, obsidian, dalmatian, cat's eye or wireframe; hold for a new rock, swipe down to leave. A part-worn rock is kept between visits | - |
| Settings | Works: updates over Wi-Fi, brightness, Wi-Fi (scan, join with a knob keyboard, forget), Bluetooth devices (find, remember, forget), screen timers, haptics, lock code and when it asks, about | - |

## Lock

Off until you turn it on in Settings > Lock, which has six rows:

| Row | Choices |
|---|---|
| Power on | ask / no |
| After Sleep | ask / no (waking from the ring's Sleep) |
| Idle | never / screen off / 5 min / 30 min (screen off never happens if Settings > Screen has "Off after never") |
| Zones | 6 / 12 (changing it asks for a new code) |
| Clicks per zone | 2 to 5, default 3 (the code stays the same) |
| Set code / Change code | enter the new code twice; swipe down or hold to cancel |

The lock splits the rim into zones, a few knob clicks each, around the favicon from ianquimby.com.
Turn to the first zone, reverse direction to enter it, turn to the second, reverse again, turn to
the third and stop for a moment (a tap also enters the lit zone).
Turning back less than one zone's worth of clicks does nothing. Three dots fill as zones go in.
There is no default code: turning the lock on asks for one, and nothing locks without it. Five
wrong tries pause the dial for 30 seconds. It keeps casual hands out, not a determined person
with a USB cable.

## Install and update

**First time (USB, once, from a Mac or PC with Chrome or Edge)**

1. Download [knob_os_full.bin](https://github.com/PlsNoThx/FirmwareEngine/releases/download/knob-latest/knob_os_full.bin).
2. Plug the knob in with USB-C. One way round reaches the S3, the other the second ESP32, so flip the plug if the port says it's the wrong chip.
3. Open [esptool-js](https://espressif.github.io/esptool-js/), press **Connect**, pick the knob's port and check it says **ESP32-S3**.
4. Set the flash address to `0x0`, choose the file and press **Program**. Unplug and plug back in.

If it won't connect, hold BOOT while plugging in. This replaces the factory firmware on the S3; Waveshare's demo download has the factory images if you want them back.

**After that (no cable)**

Join Wi-Fi in Settings > Wi-Fi, then open **Settings > Update** and either tap the knob to install the newest build, or open `http://knob.local` on an iPad or phone on the same network (there you can also upload a `knob_os.bin`). The page only works while the Update screen is open.

**Direct mode** (no other network): on the Update screen, swipe up (or tap, if the knob has no Wi-Fi).
The knob becomes a hotspot called `Knob` and shows a password. Join it from a phone or iPad, open
`http://192.168.4.1` and upload a `knob_os.bin` you downloaded beforehand. Swipe down to stop.

If the knob ever crashes, the `knob.local` page shows the reason and a backtrace from the last one.

The second chip (Bluetooth audio) gets its firmware from Knob OS: when **Share** says an update is ready, tap and pick **Update audio chip**. That chip needs [one USB flash](../audio-splitter/README.md) first.

After an update, open any app once to keep it. If the knob restarts before you do, it goes back to the previous build.

GitHub builds and publishes every firmware change on the default branch (`.github/workflows/knob-firmware.yml`).

## Build it yourself

ESP-IDF 5.4 (tested with v5.4.2). Dependencies download on the first build.

```sh
. ~/esp/esp-idf/export.sh
cp sdkconfig.secrets.example sdkconfig.secrets   # optional: built-in Wi-Fi name and password
# optional, to include the audio chip's firmware:
(cd ../audio-splitter && ./build.sh) && cp ../audio-splitter/build/knob_audio_share.bin components/app_share/audio_chip.bin
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodem* flash monitor
```

Changing `sdkconfig.secrets` or `sdkconfig.defaults` only takes effect after `rm sdkconfig`.

## Layout

```
main/apps.c                 the app list, in ring order (one line per app)
components/knob_app/        Knob OS itself
  include/knob_app.h          the app contract: knob_app_t, input events
  include/knob_services.h     what apps can use: Wi-Fi, haptics, LVGL lock, brightness, battery
  include/knob_ui.h           shared look: title, placeholder
  launcher.c                  ring, app switching, input dispatch, dim/off when idle
  lock.c                      zone lock: when it asks, and the dial
  board.c                     display (ST77916 QSPI), touch (CST816), knob (pulse lines), DRV2605, battery ADC
  wifi.c                      station mode (started when needed), scan, forget
  ble.c                       Bluetooth LE scan + remembered devices (NimBLE)
  prefs.c                     saved preferences: haptics, screen timers, lock on/off
  ui.c                        the shared minimal look (knob_ui.h)
components/app_<name>/      one component per app
```

## Adding an app

1. Make `components/app_foo/` with a `CMakeLists.txt`
   (`idf_component_register(SRCS "app_foo.c" REQUIRES knob_app)`) and `app_foo.c` that exports
   `const knob_app_t app_foo = {.id = "foo", .name = "Foo", .icon = LV_SYMBOL_..., .enter = ...};`
2. Add `app_foo` to `REQUIRES` in `main/CMakeLists.txt`.
3. Add `extern const knob_app_t app_foo;` and `&app_foo,` in `main/apps.c`.

The rules an app follows:
- `enter(root)` builds the UI into `root` (360x360, black). `leave()` stops its timers and tasks;
  the launcher deletes `root` afterwards.
- `input(in)` gets the knob (`KNOB_IN_ROTATE`, `delta` in clicks, + is clockwise) and touch
  gestures (tap, long press, swipes). Return `true` if used. An unused swipe down or long press
  goes home.
- Set `KNOB_NEEDS_DRAG` to get continuous panning instead of swipes: `KNOB_IN_DRAG` with
  `phase` start/move/end and `dx`/`dy` since the last event (moves are merged if the app falls
  behind). Swipe down no longer goes home for that app; long press still does.
- `enter`, `input` and `leave` run in the LVGL task with the lock held. From your own task, wrap
  LVGL calls in `knob_lvgl_lock(0)` / `knob_lvgl_unlock()`.
- Settings go in NVS under the app's `id` as namespace.
- Set `.needs = KNOB_NEEDS_WIFI` and the launcher starts Wi-Fi as the app opens; call
  `knob_wifi_wait_connected(ms)` before networking.

## Things to check on the real device

The code builds but has not run on the knob yet. First flash, check:
- [ ] Screen shows the ring the right way up and colours are right (if red and blue are swapped,
      flip `rgb_ele_order` in `board.c`; if colours are noise, flip `swap_bytes`).
- [ ] Touch lands where the finger is (if mirrored, swap/invert x/y in `touch_read_raw`).
- [ ] One knob click moves one app, clockwise moves forward (else *Reverse knob direction* in menuconfig > Knob OS).
- [ ] Haptic click is felt. Battery voltage in Settings looks right (about 3.7-4.2 V).

## Sleep

Pick **Sleep** on the ring to put the main chip into deep sleep. Turn the knob to wake it; it starts
fresh. Swipe down within a second and a half to cancel. The second chip is not put to sleep.

## Tumble

A falling-pebble puzzle: turn the knob to move, tap the middle to rotate, hold the right side to drop faster, swipe down to leave.
Rules test on a computer: see the top of `test/test_tumble.c`.

## Maps (directions from an iPhone)

Open **Maps** on the knob, then pick **Knob** in iPhone Settings > Bluetooth, accept the pairing and
turn on **Share System Notifications**. Start a route in Google Maps and lock the phone. The knob
shows the text of the latest navigation notification (Google Maps, Apple Maps or Waze) and also
puts it on the knob.local page, to see what each app really sends. No app is needed on the phone,
and there is no map: iOS only shares notification text. Swipe up to forget the phone.

Parser test on a computer: see the top of `test/test_ancs_parse.c`.
