# espKnob: wireless knob for espLELIT + grinder

A [Waveshare ESP32-S3-Knob-Touch-LCD-1.8](https://www.waveshare.com/wiki/ESP32-S3-Knob-Touch-LCD-1.8)
(round 360×360 touch screen, rotary knob, haptic motor, battery) used as a
wireless remote for the [espLELIT controller](../esplelit/) and the grinder.

**It is optional.** The machine's own coffee/steam buttons always work, and the
controller heats on its own when the machine is switched on. If the knob is
flat, off, or out of Wi-Fi range, nothing about making coffee changes.

## Screens (swipe left/right)
| Screen | Shows | Knob | Touch |
|---|---|---|---|
| **Brew** | Boiler temp on an arc, setpoint, state, shot timer, pressure | ±0.5 °C setpoint (sent when you stop turning) | Hold: power on / standby. "Reset fault" button if faulted |
| **Beans** | Recipe list from the controller | Scroll | Tap: use this bean (sets brew temp, controller moves the grinder) |
| **Grinder** | Position in knob turns, target while moving | Nudge grind; slow = 0.02 turn per click, fast spin up to 0.5 per click | Button: grind the active bean's dose (moves to its grind first; by weight if a scale is set up, else by time), tap again to stop. Tap: stop a move. Hold: save the current grind to the active bean |

Haptic click on every detent. Backlight dims after 30 s, off after 2 min; any
touch or turn wakes it.

## How it connects
Joins your Wi-Fi, finds `esplelit.local` and `grinder.local` by mDNS, and keeps a
WebSocket open to each using the shared [protocol](../esplelit/PROTOCOL.md).
First boot (no Wi-Fi saved): it opens the **espKnob-setup** access point; join it
and open `http://192.168.4.1` to enter Wi-Fi name, password and the controller
PIN if you set one.

Why Wi-Fi and not BLE/ESP-NOW: the controller and grinder already speak Wi-Fi
for the phone UI, so the knob needs no extra radio protocol, and it can talk to
both devices at once. Modem sleep keeps battery use down.

## Hardware notes
- ESP32-S3 side only; the board's second chip (ESP32-U4WDH) is unused.
- Display ST77916 over QSPI (CS 14, CLK 13, D0–D3 15–18, RST 21, backlight 47).
  Init values come from Waveshare's demo, converted for Arduino_GFX
  (`firmware/src/st77916_knob_init.h`).
- Touch CST816 at 0x15 and haptics DRV2605 on I2C SDA 11 / SCL 12.
- Encoder lines on GPIO 8 (clockwise pulse) and 7 (counter-clockwise pulse).

## Build
```
cd firmware
pio run -e knob -t upload     # USB-C set to the ESP32-S3 side
pio test -e native            # encoder decoder + acceleration tests
```
Uses the pioarduino platform because Waveshare's board support needs
Arduino-ESP32 ≥ 3.2. Builds; **not yet tested on the real board.**
