# Waveshare ESP32-S3 Knob (1.8" round touch, with battery)

Bought December 2026 from AliExpress. Goal: one multifunction device: Sonos knob, Muninn
side screen, LoRa display, Bluetooth audio.

Sources: the [Waveshare wiki](https://www.waveshare.com/wiki/ESP32-S3-Knob-Touch-LCD-1.8),
the official demo package (`ESP32-S3-Knob-Touch-LCD-1.8-Demo.zip` from files.waveshare.com),
and the strings in its two factory firmware images. Pin numbers below come from the demo code;
check them against the schematic before wiring anything.

## Hardware

| Part | Detail | Which chip |
|---|---|---|
| Main MCU | ESP32-S3R8, 8 MB PSRAM, 16 MB flash, Wi-Fi + BLE 5 | - |
| **Second MCU** | **ESP32-U4WDH** (original ESP32, 4 MB flash): **has Bluetooth Classic, so A2DP works** | - |
| Display | 1.8" IPS 360x360, ST77916 over QSPI (GPIO 13-18, 21), backlight GPIO 47 | S3 |
| Touch | CST816, I2C 0x15 (SDA 11, SCL 12, RST 10) | S3 |
| Knob | Rotary encoder, A = GPIO 8, B = GPIO 7. **No push switch**: tap the screen to "click". The encoder is also wired to the ESP32. | both |
| Audio out | PCM5100A stereo DAC on I2S (BCLK 39, WS 40, DOUT 41), 3.5 mm jack, no speaker | S3 (and the ESP32 in Bluetooth mode) |
| Mic | PDM mic (CLK 45, DATA 46) | S3 |
| Haptics | DRV2605 vibration driver, I2C | S3 |
| Storage | microSD slot | S3 |
| Battery | 3.7 V 800 mAh 102035 LiPo, onboard charging, voltage on GPIO 1 (ADC1 ch0, x2 divider) | S3 |
| USB-C | Flip the plug: one way is S3 native USB, the other is the ESP32's UART | - |
| Free pins | UART0 GPIO 43/44; CN1 (2x5, 1.27 mm): GPIO 0, 19, 20 (S3 USB D-/D+), 5 V, GND, ESP32 USB, OUTL/OUTR | S3 |

Factory firmware: the ESP32 runs an A2DP sink ("TAIJI_KNOB_AUDIO"), a BLE HID media knob
("TAIJI_KNOB_HID") and a UART link to the S3 (`uart1.c`). The S3 runs LVGL with a
"Bluetooth mode", a music player, a weather clock and a Wi-Fi web config page.

## Verdicts

### 1. Sonos volume knob: yes, the best fit
- The S3 talks to Sonos directly: UPnP/SOAP on port 1400 (`SetRelativeVolume`, play/pause,
  next, group volume), GENA events for now-playing, album art from `/getaa` (JPEG decodes
  fine with 8 MB PSRAM at 360x360). No hub needed; the Mac mini hub stays optional.
- Prior art on GitHub: `rkrossa/sonosknob` (Sonos on this exact board), `xon94010/WiimKnob`,
  `joshuacant/BlueKnob`, and an ESPHome config, `nkinnan/Waveshare-ESP32-S3-Knob-...`.
- Limits: "portable" means anywhere in the house on home Wi-Fi only. Battery is the real
  constraint (see below). Wi-Fi reconnect after deep sleep is about 1 to 2 s; with a static
  IP and a saved channel/BSSID it drops to under a second, which is fine for a knob.

### 2. Muninn side screen: possible, needs a small server change
- Muninn is a web app on Render with Supabase auth. The device would call it over HTTPS with
  a per-device token; that needs a new endpoint (e.g. `/api/device/feed`) and a way to pair a
  device to an account. The current API expects a browser session.
- Good fit: turn the knob to flip through recommendation cards, tap to save, a vibration on
  save. Show picks from searches already run (a fresh town brief takes minutes).
- Rules that apply: no map of picks on the device (Google ToS, no Places coordinates on a
  non-Google map); don't store Places names or ratings in flash, fetch and show only.
- No GPS on the board, so the town comes from the account or a picker.

### 3. LoRa transmitter screen: yes, depending on the transmitter
- Nothing about the LoRa transmitter is in this repo yet: what radio and firmware is it?
- Meshtastic node: use **BLE**. The S3 connects as a BLE central to the Meshtastic phone API,
  so no wires; it works alongside Wi-Fi on the S3.
- Custom radio: wire **UART** to GPIO 43/44 (plus 5 V/GND). Only 5 free pins, so an SPI LoRa
  chip (SX1262 needs about 7) won't fit cleanly; a UART LoRa module (Ebyte E22, RYLR998) would,
  if you want the radio inside the knob itself.

### 4. Bluetooth audio: yes as a receiver, no for sharing to several headphones
- Because of the second ESP32, Bluetooth Classic is on the board.
- **Works today**: phone -> knob over Bluetooth -> 3.5 mm out (factory "Bluetooth mode").
  Pairs with the stereo plan: knob as the Bluetooth input to the NAD.
- **One pair of headphones**: the ESP32 can be an A2DP *source* to one Bluetooth headset,
  but then what is the audio source? Only the mic, the SD card or Wi-Fi audio from the S3.
- **Sharing to two headsets at once: no.** The ESP32 can't reliably run two A2DP links,
  and LE Audio/Auracast needs a chip this board doesn't have.
- Experimental: Bluetooth in -> S3 over the UART link -> HTTP stream that Sonos plays
  (several seconds of delay, like the vinyl-to-Sonos plan).

## Can they live in one firmware? Yes

```
            ESP32-S3 (one ESP-IDF app, LVGL)                      ESP32 (own firmware)
 +-----------------------------------------------------+      +----------------------+
 | Mode ring: turn knob on home screen, tap to enter   |      | A2DP sink -> I2S DAC |
 |  [Sonos] [Muninn] [LoRa] [BT audio] [Settings]      | UART | AVRCP (track info)   |
 +-----------------------------------------------------+<---->| knob/vol commands    |
 | Shared services: input (encoder, touch, haptics),   |      +----------------------+
 | Wi-Fi manager, BLE central, battery/sleep, NVS      |
 | config, HTTPS client, UART link to the ESP32        |
 +-----------------------------------------------------+
```
- Each mode is a screen plus a small task; only the active mode keeps its radio busy.
  Sonos and Muninn need Wi-Fi; LoRa (Meshtastic) needs BLE; Bluetooth audio runs on the
  ESP32, and the S3 only shows track info and sends volume.
- Shared Wi-Fi + BLE on the S3 works (Espressif coexistence) at some throughput cost; fine for
  these jobs.
- 16 MB flash leaves room for two OTA slots, so updates can go over Wi-Fi.
- ESP-IDF + LVGL is the base Waveshare's demos already use. ESPHome is the shortcut if a
  Home Assistant server ever exists.

## Battery (estimates; measure on the bench)
- Screen on with Wi-Fi: roughly 120-200 mA, so about 4 to 6 hours from 800 mAh.
- Screen off, light sleep, wake on knob turn (GPIO 7/8): days.
- Check the schematic for whether the ESP32 can be powered off when Bluetooth audio isn't
  in use; if it can't, it costs standby time.

## Open questions
- [ ] What is the LoRa transmitter (Meshtastic or custom, which radio)?
- [ ] Get the schematic: which S3 pins carry the UART link to the ESP32, and how the DAC is
      shared between the two chips.
- [ ] Measure real current draw in each mode.
- [ ] By "Bluetooth audio sharing", receiver for the stereo, or one source to two headsets?
