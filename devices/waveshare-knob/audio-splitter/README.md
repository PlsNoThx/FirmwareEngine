# Knob audio share

Firmware for the knob's **second** chip (ESP32-U4WDH). It takes Bluetooth audio
from one phone or computer and plays it on two Bluetooth speakers or headphones,
plus the 3.5 mm jack. It is a port of
[bluetooth-a2dp-splitter](https://github.com/maheshsaiganesh/bluetooth-a2dp-splitter)
(MIT, taken at commit 61a9017). Tried on a knob with AirPods + Pixel Buds.

It needs [BTstack](https://github.com/bluekitchen/btstack), which is free for
personal use only; anything commercial needs a license from BlueKitchen.

## 1. Save the factory firmware (once)

On a computer. Plug the knob in with USB-C. The cable's orientation picks the
chip: flip the plug until a CH340 serial port appears.

    pip install esptool
    esptool.py chip_id            # must say "ESP32-U4WDH", not "ESP32-S3"
    esptool.py --chip esp32 read_flash 0 0x400000 knob-esp32-factory.bin

Keep that file. To restore it:

    esptool.py --chip esp32 write_flash 0 knob-esp32-factory.bin

## 2. Flash over USB (once)

    esptool.py --chip esp32 write_flash 0 knob_audio_share_full.bin

Coming from the version without Wi-Fi updates, this keeps the pairings instead:

    esptool.py --chip esp32 write_flash 0x1000 bootloader.bin 0x8000 partition-table.bin \
        0xf000 ota_data_initial.bin 0x20000 knob_audio_share.bin

After that it updates without a cable: Knob OS brings this firmware along in its
own Wi-Fi update. If the chip runs another version, **Share** > tap > **Update
audio chip** sends it over (about a minute, music stops). The chip keeps its old
version until the new one has started Bluetooth and heard from the screen chip.

## 3. Use

1. Put both speakers or headphones in pairing mode near the knob, then on the
   knob open Share, tap and choose **Find speakers** (it looks for a minute).
2. On the phone, pair with **Knob Audio Share** and play something.

For the 3.5 mm jack, the S3 chip must be running a Knob OS that hands the DAC
over (this branch or later). The two Bluetooth outputs work without it. The jack
is line level: powered speakers or an amplifier are the safe choice.

With that Knob OS, the **Share** app shows the phone and speakers. Turn for the
speakers' volume, tap to play or pause, swipe left or right to skip, swipe up for
the menu:

- **Speaker volume:** both or one at a time. This is the headphones' own volume,
  which the phone can't reach, so if it's too quiet, turn it up here.
- **Stereo split:** left to one speaker, right to the other. Only while two play.
- **Test sounds:** left/right voice, clicks to hear whether the speakers are in
  step, a bass to treble sweep and a short tune. No phone needed.
- Resync, jack delay and volume, find and forget speakers, Bluetooth on/off.

The serial console (115200 baud) shows status; `f` forgets the speakers, `+` and
`-` move the jack's delay. See the top of `main/hub.c`.

## If it breaks up

Disconnect the headphones from the phone itself, so they only talk to the knob.
Then look at the console's `status:` line (every 5 s for the first 10 minutes
after a restart, or press `s`):

| Shows | Means |
| --- | --- |
| `role S` on any link | that device runs the radio timing; the knob should be `M` on all |
| `dropped` rising, `max queue 10` | the link to that speaker is too slow |
| `starved` rising | the phone's audio arrives late |
| all quiet but still choppy | the problem is in the headphones' own buffering |

To trade quality for reliability, build with a lower bitrate:
`idf.py -DSPLITTER_DEFINES="SOURCE_MAX_BITPOOL=35" build`.

## Video lag

Sound is about half a second behind the phone. The knob reports its delay (its
220 ms buffer, the radio and the slowest headphones' own figure) to the phone,
and video apps that use it hold the picture back to match. Games and apps that
ignore it will lag.

## Build

    ./build.sh merged    # ESP-IDF 5.4; fetches BTstack 1.6.2
    cc -pthread -o /tmp/t test/test_chip_ota.c && /tmp/t    # update transfer, on a computer

`test/test_clips.c` checks the test sounds and the stereo split's SBC coding; it
needs BTstack's SBC sources (`3rd-party/bluedroid`, `src/classic/btstack_sbc*.c`).
