# espLELIT

A Gaggimate-style smart controller for a **Lelit PL041** single-boiler espresso machine:
PID boiler control, brew timer, pressure readout (later: pressure/flow profiling),
and phone/browser control over Wi-Fi. It is designed to work with the
grinder memory mod (separate project) so a bean recipe can set both the brew
temperature and the grind position.

This is our own firmware and hardware design. Gaggimate (CC BY-NC-SA) is the
inspiration; no code is copied from it.

| Doc | What's in it |
|---|---|
| [HARDWARE.md](HARDWARE.md) | Parts list, how it wires into the PL041, safety rules |
| [ARCHITECTURE.md](ARCHITECTURE.md) | Firmware modules, state machine, control loops |
| [PROTOCOL.md](PROTOCOL.md) | Wi-Fi API shared with the grinder |
| [firmware/](firmware/) | PlatformIO project (ESP32-S3) |
| [../knob/](../knob/) | Wireless Waveshare knob display (optional remote) |

## Status
- [x] Hardware plan and firmware architecture
- [x] Firmware scaffold: PID, thermocouple, SSR time-proportioning, state machine,
      safety watchdogs, settings in flash, web UI + WebSocket API
- [x] Host unit tests for the control logic (`firmware/test`)
- [x] Machine identified: **PL041/110**, 1050 W, 120 V 60 Hz, built 06/2007, 2 L tank
- [ ] Open it up: confirm thermostat ratings and whether it has a 3-way solenoid
- [x] Works with no app or knob: heats when switched on, buttons wake it
- [x] Fail-safe: stock thermostats stay wired; a keepalive-held relay gives them the heater back whenever the ESP is down or faulted
- [x] Wireless knob remote firmware (builds, untested on hardware)
- [x] Brew-water probe in the central brew tube + automatic brew-offset learning
- [ ] Bench test with SSR driving a lamp before touching the machine
- [ ] Install, then autotune PID on the real boiler
- [ ] Phase 2: pump control (pressure profiling), scale integration

## Primary reference
The [GaggiMate community guide for the Lelit Anna PL41EM](https://docs.gaggimate.eu/docs/community-lelit-anna-pl41em/)
covers the same IMAT-family single boiler (230 V, 2025 build). Ours is the older
120 V version, so wire colours and parts may differ, but the approach carries over.

## Open questions
1. Does this 2007 machine have a 3-way solenoid valve? (Look for a valve with two
   Faston terminals on the group feed. Affects backflushing and puck dryness.)
2. Thermostat ratings stamped on the boiler (the 2022 Anna uses 95 °C coffee,
   125 °C steam, 165 °C safety).
