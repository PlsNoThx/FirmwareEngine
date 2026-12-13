# Firmware architecture

PlatformIO, Arduino framework on ESP32-S3. The control logic lives in a plain C++
library (`firmware/lib/core`) with **no Arduino dependencies**, so it is unit
tested on a PC (`pio test -e native`). The Arduino side is thin glue: read pins,
call the core, write pins, serve the UI.

```
firmware/
  lib/core/src/        pure logic, host-testable
    pid.*                PID with derivative-on-measurement, anti-windup, feed-forward
    autotune.*           relay (Astrom-Hagglund) autotune -> Kp/Ki/Kd
    ssr_window.h         time-proportioning: PID output 0..1 -> SSR on/off in a 1 s window
    pulse_skip.h         phase 2: pump power 0..1 -> which mains half-cycles to fire
    safety.*             over-temp, sensor fault, heating-runaway watchdog
    machine.*            state machine + shot timer, decides setpoint and heater
    settings.h           all tunables with defaults
  src/                 ESP32 glue
    main.cpp             tasks: control loop (10 Hz), sensors, network
    pins.h               every GPIO in one place
    sensors.*            MAX31855 read + median filter, pressure ADC, switch inputs
    storage.*            settings + bean recipes in NVS (Preferences)
    net.*                Wi-Fi (STA, AP fallback for setup), mDNS, REST + WebSocket
    web_ui.h             single-page UI, embedded in flash (gzip later)
  test/test_core/      Unity tests for lib/core
```

## Control loop (every 100 ms, highest-priority task)
1. Read thermocouple (MAX31855 converts every ~100 ms), filter: median of 3 then
   light EMA. Read switches, pressure.
2. `Machine::update(inputs)` returns the target setpoint, whether heating is
   allowed, and the current state.
3. `Safety::check()` can veto heating and latch a fault.
4. PID runs every 1 s window boundary (boiler is slow); output 0..1 goes into
   `SsrWindow`, which is polled every tick to set the SSR pin.
5. Publish a status snapshot to the network task (lock-free double buffer).

## Heater path
`core/takeover.h` drives the changeover relay through a keepalive pulse train
(GPIO9, 5 Hz). The PID only heats while the relay is on and settled; any fault,
missing sensor, or stopped control loop returns the heater to the stock
thermostats. See HARDWARE.md for the circuit.

## States
```
            power on (UI)               temp within ±1 °C
 STANDBY ───────────────▶ HEATING ─────────────────▶ READY
   ▲  ▲                      ▲  │                      │
   │  │ idle timeout          │  └──── steam sw ──▶ STEAM (steam setpoint)
   │  │                       │                       │ steam sw off
   │  └───────────────────────┴──── brew sw ──▶ BREWING (timer runs,
   │                                               heater feed-forward)
 FAULT (latched: over-temp, TC fault, runaway) ── user reset ──▶ STANDBY
       heater handed back to the stock thermostats while faulted
```
- **Brew feed-forward**: while brewing, cold water enters the boiler. We add a
  configurable boost (default +35 % duty) on top of the PID so the temperature
  dip is smaller, like a manual "temperature surf" but automatic.
- **Steam**: setpoint jumps to the steam target (default 130 °C; the stock thermostat was 125 °C).
- **Auto standby** after N minutes without brewing (default 30). Optional wake
  schedule later.

## Phase 2: pump control
A zero-cross interrupt counts mains half-cycles; `PulseSkip` decides whether to
fire the TRIAC on each one (Bresenham distribution, so 50 % power = every other
half-cycle). That gives pre-infusion (low power for N seconds) and later a
pressure PID using the transducer. Flow can be estimated from pump power and
pressure once calibrated.

## Grinder integration
See [PROTOCOL.md](PROTOCOL.md). The espresso controller holds **bean recipes**
(name, brew temp, dose, grinder preset or position, preinfusion). Selecting a
bean sets the brew setpoint and, if a grinder is found via mDNS, asks it to move
to that grind position.
