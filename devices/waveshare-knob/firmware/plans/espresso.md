# Plan: Espresso app (Lelit PL041 + GaggiMate-style PID)

Status: plan only. Not being built yet (Ian, Dec 8).

## Goal
Temperature (and later pressure) control for the Lelit PL041 with no holes drilled. All sensors
and switching sit on a board inside the machine; the knob is a wireless screen and remote.

## Key finding: GaggiMate already splits "brain" and "screen"
GaggiMate ([jniebuhr/gaggimate](https://github.com/jniebuhr/gaggimate), CC BY-NC-SA 4.0, fine for
personal use) has two boards:
- **Controller** (ESP32-S3, in the machine): thermocouple, SSR for the heater, pump, valve,
  optional pressure sensor. Runs the PID loop itself. It talks to the display over BLE
  (nanopb frames, `lib/NanoPbComm`) and **shuts the heater and pump off if the display stops
  pinging** (`PING_TIMEOUT_SECONDS`).
- **Display** (normally a LilyGo T-RGB): brew logic, profiles, timers, web UI, Home Assistant.
  There is a **`display-headless` build** with no screen, and it serves a documented
  **WebSocket API** (`docs/websocket-api.yaml`, JSON at `ws://<host>/ws`).

## Recommended design
```
 Lelit PL041 (inside)                                       outside
 +-------------------------------------------+
 | GaggiMate controller board  --BLE-->  ESP32-S3 running    |   Wi-Fi    +-----------+
 | (thermocouple, SSR, pump)             display-headless    | <--------> | Knob      |
 |                                       (web UI + /ws API)  |  WebSocket | Espresso  |
 +-------------------------------------------+               |            | app       |
                                                                          +-----------+
```
- The machine works on its own (phone/browser web UI, physical switches). The knob is a
  convenience screen, so a flat knob battery or the knob sleeping never cuts the heater.
- The knob does **not** speak the controller's BLE protocol directly. If it did, it would have to
  be the brain and stay connected the whole time the machine is on (the ping watchdog), which
  fights the knob's 4-6 h battery.
- Wi-Fi inside a steel case: put the ESP32's antenna near a plastic part or use a u.FL external
  antenna routed under the drip tray. Test signal before closing the case.

## Knob app (when built)
- Needs: `KNOB_NEEDS_WIFI`. Settings: the machine's host name or IP (NVS `espresso`).
- WebSocket client (`esp_websocket_client`), JSON via cJSON.
- Screen: big current temp in the middle, target temp on an arc (`ct`/`tt` from `evt:status`),
  mode (`m`), profile (`p`), pressure (`pr`) when `cp` is true, warnings (`warn`).
- Knob turns the target temp in 0.5 C steps; tap starts/stops a brew or flush; swipe left/right
  changes mode (brew / steam / hot water); shot timer during a brew; haptic buzz at shot end.
- Exact request names for mode and temp changes: read `docs/websocket-api.yaml` and the web UI
  source at build time (status fields above are confirmed).

## Open questions for Ian
- [ ] Buy a GaggiMate controller PCB (shop.gaggimate.eu) or build from their open hardware files?
- [ ] Is the PL041 supported or close enough? (Single boiler, vibration pump, like the Gaggia
      Classic GaggiMate targets; check GaggiMate docs/Discord for Lelit installs and the
      thermostat/wiring diagram.)
- [ ] Pressure sensor too, or temperature only first?
- [ ] Mains wiring inside the machine: done by Ian, or with help? (230/120 V near water.)
