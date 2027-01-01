# Knob audio share

Firmware for the knob's **second** chip (ESP32-U4WDH). It takes Bluetooth audio
from one phone or computer and plays it on two Bluetooth speakers or headphones,
plus the 3.5 mm jack. It is a port of
[bluetooth-a2dp-splitter](https://github.com/maheshsaiganesh/bluetooth-a2dp-splitter)
(MIT, taken at commit 61a9017). **Not yet tried on a knob.**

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

## 2. Flash

    esptool.py --chip esp32 write_flash 0 knob_audio_share_full.bin

## 3. Use

1. Put both speakers or headphones in pairing mode near the knob. It finds them.
2. On the phone, pair with **Knob Audio Share** and play something.

For the 3.5 mm jack, the S3 chip must be running a Knob OS that hands the DAC
over (this branch or later). The two Bluetooth outputs work without it. The jack
is line level: powered speakers or an amplifier are the safe choice.

With that Knob OS, the **Share** app shows the phone and speakers, and can
resync, set the jack's delay and volume, and forget the speakers.

The serial console (115200 baud) shows status; `f` forgets the speakers, `+` and
`-` move the jack's delay. See the top of `main/hub.c`.

## Build

    ./build.sh merged    # ESP-IDF 5.4; fetches BTstack 1.6.2
