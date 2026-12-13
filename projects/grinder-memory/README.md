# Grinder memory: motorized grind setting for the Lelit Fred

Status: design + first firmware draft (compiles). Not built or bench-tested yet.

Goal: store grind settings and doses (per bean / per drink), dial them in and grind the dose automatically on Ian's
**Lelit PL53/110 "Fred"** (150 W, 110 V, made 2009-03), while the knob still works by hand. Talks to the
PL041 espresso controller (`esplelit.local`) over Wi-Fi.

## What we know about the PL53's adjustment
- **Worm screw, many turns.** The knob turns a worm screw that moves the motor (and lower burr) up and
  down inside the housing ([Home-Barista](https://www.home-barista.com/advice/nuova-simonelli-mcf-vs-lelit-pl53-t6970.html)).
  Going from espresso to drip takes **dozens of knob turns** (retailers say 50+, owners say under 30 s of
  spinning) ([1st-line](https://www.1st-line.com/buy/lelit-pl53-fred-doserless-stepless-grinder/)).
  This is exactly what a motor is good at, and why memory is worth it here.
- **Fine resolution.** About 1/2 knob turn changes shot pressure by about 1/2 bar
  ([CoffeeGeek](http://coffeegeek.com/forums/espresso/grinders/344966)). With 3200 microsteps per motor turn and
  2:1 belt reduction we get 6400 steps per knob turn, far finer than anyone can taste.
- **Self-locking.** A worm drive holds its position under grinding load, so the motor needs **no holding
  current**: it is powered only while moving, and the knob turns freely by hand the rest of the time.
- **Burrs can touch.** The factory setting is 4 turns finer than usable, and Lelit says to turn 4–6 turns
  coarser before first use (1st-line). So the firmware keeps a soft limit above a calibrated burr-touch zero,
  and the driver current is capped so a mistake stalls rather than grinds the burrs or strips the worm.
- **Clogging.** Lelit's advice: when changing by more than one turn, especially finer, do it with the grinder
  running and beans in the hopper (1st-line). The firmware can enforce this (optional "running" input).
- **The knob** is Lelit part **MC334** (same knob as the Glenda steam knob): a push-on knob with a metal
  bracket and holding screw inside, about $15 ([1st-line](https://www.1st-line.com/buy/lelit-mc334/)).
  Buy a spare so the original stays untouched.

## Recommended mechanics: knob-pulley pass-through
```
          hand ─▶ [ printed knob with GT2 pulley skirt ]  ── on the stock worm shaft
                              ║ GT2 belt (6 mm)
                   [ GT2 pulley ] ── NEMA 17 pancake (dual shaft)
                                          └─ rear shaft: diametric magnet ─ AS5600 encoder
```
- Replace the stock knob with a **3D-printed knob whose lower skirt is a GT2 pulley** (e.g. 40T), fitted to
  the adjustment stem like the stock MC334 knob (reuse its metal bracket and screw if it has one). You still turn the knob by hand; the belt
  just back-drives the unpowered motor.
- A **NEMA 17 stepper** (34–40 mm body, ~0.4 N·m, dual shaft; a pancake if space is tight) sits on the
  grinder beside the knob on a printed bracket, with a 20T pulley: **2:1 reduction**. The PL53's worm
  lifts the whole grinder motor, so give it real torque. The motor turns twice per knob turn, which doubles
  torque margin while keeping driver current low. Trade-off: by hand you feel twice the motor's detent (still light with the driver off; use 1:1 pulleys if it bothers you).
- The belt is also the safety: a slightly loose belt skips teeth before the worm or its plastic parts are damaged. Tension it just
  enough to not skip under normal adjustment.
- Bracket: clamp band around the grinder body or use existing case screws. No drilling.
- Why not a direct coupler on the knob shaft: it puts the motor where your hand goes, so it kills the
  pass-through, and any misalignment loads the worm. Fine as a fallback (flexible jaw coupler, knob on the
  motor's rear shaft).

**Measure before printing:** adjustment stem diameter and shape (flat, spline, round with screw), shaft length showing past the case, knob
diameter, clearance beside the knob to the hopper and to the wall, and how the knob is held (set screw?).
Photos with a ruler are enough.

Alternative: a closed-loop stepper (MKS SERVO42D / BTT S42C) has the driver and encoder built in and
talks UART. Tidier wiring, but no rear shaft and more cost. The firmware's motion layer could be swapped.

## Electronics
| Part | Notes |
|---|---|
| ESP32 dev board | The one on the workbench is fine. ESP32-S3 also works (change pins). |
| TMC2209 stepper driver (e.g. BTT v1.3) | Silent (StealthChop), current set over UART, so the firmware caps torque. |
| NEMA 17, dual shaft (34–40 mm) | ~1.0–1.5 A rated; we start at ~400 mA and raise only until moves stop stalling. |
| AS5600 magnetic encoder board + 6×2.5 mm diametric magnet | On the motor's rear shaft. Tracks every hand turn while powered, and catches stalls. |
| 12 V 2 A supply + buck to 5 V for the ESP32 | Separate from the grinder's mains. |
| Optional: index hall sensor (DRV5032 / A3144) + small magnet on the moving motor carrier, if one is reachable | Lets the firmware re-find its reference without a manual zero. |
| Optional: "grinder running" input | Clamp-on AC current sensor on the grinder's cord, or a USB/opto signal. **Don't splice mains.** |
| 2 buttons (or a rotary encoder) | Local preset recall without the phone. |
| Relay 10–16 A motor-rated (Omron G5LE-1 / G2R-1) or isolated relay module | NO contact parallel to the grind switch. |
| 74HC123 (or 555) + 2× logic-level N-MOSFET (AO3400) + flyback diode | Keepalive watchdog for the relay coil. |
| 6.3 mm faston piggyback splitters, X2 0.1 µF + 100 Ω snubber | No-cut mains connection. |
| Optional: 500 g–1 kg bar load cell + HX711 (80 Hz) | Grind by weight, if Ian's scale isn't Bluetooth. |

Default wiring (`firmware/src/config.h`):
| ESP32 | To |
|---|---|
| GPIO 25 | TMC2209 STEP |
| GPIO 26 | TMC2209 DIR |
| GPIO 27 | TMC2209 EN (low = enabled) |
| GPIO 16 / 17 | TMC2209 UART (PDN_UART via 1 kΩ on TX) |
| GPIO 21 / 22 | AS5600 SDA / SCL |
| GPIO 34 | Index hall sensor (optional, active low; needs a 10 kΩ pull-up to 3.3 V) |
| GPIO 35 | Grinder-running input (optional, active high, 3.3 V max) |
| GPIO 32 / 33 | Buttons: recall preset 1 / 2, or stop (to GND) |
| GPIO 4 | Grind relay enable (instant stop) |
| GPIO 13 | Grind relay keepalive pulses (20 Hz) to the monostable |
| GPIO 18 / 19 | HX711 DOUT / SCK (optional scale) |

## Programmable dosing (grind switch relay)
The PL53's grind button is a mains momentary switch that runs the motor directly (Lelit-type 1NO 250 V 16 A
pushbuttons, e.g. [GEV 347979](https://www.gev-online.com/en/webshop/product/347979)). Confirm on yours.
A relay's **normally-open** contact goes **in parallel** with that switch, so:
- the button works exactly as before, by hand, with or without the ESP;
- unpowered, crashed or missing ESP = relay open = stock grinder.

**Fail-safe relay drive.** The coil needs two things at once: `GRIND_EN` (GPIO 4) high, for an instant stop,
and a retriggerable monostable (74HC123 or a 555, ~150 ms) kept alive by software pulses on GPIO 13 at 20 Hz.
Two low-side MOSFETs in series drive the coil. If the firmware hangs with GPIO 4 stuck high, the pulses stop
and the relay drops within ~150 ms. This is the same idea as the PL041 controller's keepalive. Firmware also caps
any ESP-started grind at `max_grind_s` (30 s default).

**Mains side (unplug first).** Piggyback 6.3 mm faston splitters on the switch's two terminals, run to the relay's
COM and NO. No cutting of stock wires. Use a relay rated for a motor load: 150 W at 110 V is ~1.4 A running with
a few times that at start, so a 10–16 A relay (Omron G5LE-1 / G2R-1 class) or a ready-made isolated relay module
with proper creepage. Add a small X2 RC snubber (0.1 µF + 100 Ω) across the contact to save it from the
motor's arcing. A mechanical relay is preferred over an SSR here, because SSRs tend to fail shorted.

**Dose modes**
- **Time** (no scale needed): `dose_s` per preset. Weigh one timed dose, adjust seconds.
- **Weight**: stops at the target minus a learned "still falling" amount (`weight_lead_g`, adapts after each dose).
  Sources:
  - **Load cell + HX711** under the cup holder (GPIO 18/19). Use a 500 g–1 kg bar cell and set the HX711 to
    80 Hz (RATE pin high). Calibrate once with a known weight (`POST /api/scale/calibrate {"grams":100}` after a tare).
  - **Bluetooth coffee scale** (Acaia, Felicita, Bookoo, Timemore, Decent, etc.): planned, once we know which
    scale Ian has. It would replace the HX711 as the weight source; nothing else changes.
- **Recipe flow:** `grind {preset}` moves to the preset's setting, waits for the move, then grinds its dose
  (grams if a scale is present, otherwise seconds).
- **Run while adjusting** (optional, `run_while_adjusting`): the ESP runs the grinder during finer moves of more
  than a turn, as Lelit advises against clogging. Off by default because it dispenses grounds.
- The local buttons also stop a dose in progress.

## Firmware (`firmware/`)
PlatformIO, Arduino framework on ESP32.
- **Position** is a float in **knob turns from zero**, positive = coarser. Zero is set once, with burrs
  just touching (see calibration). Turns are what you see on the dial, and they stay valid if the belt ratio changes.
- **Encoder is the truth.** The AS5600 is read about 500 times a second, so hand turns are tracked while the
  ESP32 is powered. The motor driver is disabled whenever it is not moving, so the knob turns freely.
- **Moves** always finish coming **from the coarse side** (overshoot by 0.25 turn, then come back) to take out
  backlash in the worm and thread, so every recall lands the same way.
- **Soft limits:** never below `min_turns` (default +0.5 turn above burr touch) and never above `max_turns`.
- **Stall/jam guard:** if the encoder falls behind the commanded steps by more than 1/8 knob turn, the motor
  stops and disables, and the state shows `stalled`.
- **Fast long moves:** default 2 knob turns per second, so espresso to drip (~40–50 turns) takes about 25 s.
- **Power loss:** position is saved to flash when a move or hand turn settles. On boot, the encoder's angle
  is compared with the saved angle; if it was turned more than ~30° while off, `homed` goes false until you
  re-zero (or the index sensor re-finds it).
- **Presets** in flash (NVS): id, name, position. Up to 16.
- **Network:** Wi-Fi + mDNS `grinder.local`, web page at `/`, REST + WebSocket API shared with the espresso
  controller (below). First boot opens an access point `grinder-setup` to enter Wi-Fi.

### API (shared with the PL041 controller)
Envelope on the WebSocket `/ws`: `{"v":1,"dev":"grinder","type":"state|cmd|event","data":{...}}`
| Call | Body / reply |
|---|---|
| `GET /api/state` | `{position, target, homed, busy, error, running, presets:[{id,name,position,dose_s,dose_g}], dose:{grinding,waiting,mode,target,elapsed_s,scale,weight_g}}` |
| `POST /api/grind/goto` | `{"position": 12.5}` or `{"preset": "house-espresso"}`; 409 if not homed |
| `POST /api/grind/stop` | stop now |
| `POST /api/grind/zero` | current position becomes 0 (burrs touching) |
| `POST /api/grind/jog` | `{"turns": -0.25}` |
| `GET /api/presets`, `POST /api/presets` | `{id, name, position}` (position omitted = current) |
| `DELETE /api/presets/{id}` | |
| `POST /api/dose` | `{"preset":id}` or `{"seconds":8.5}` or `{"grams":18}`, optional `"position"` to move first |
| `POST /api/dose/stop` | stop grinding now |
| `POST /api/scale/tare`, `POST /api/scale/calibrate` | `{"grams":100}` with a known weight |
| `GET/POST /api/config` | `min_turns, max_turns, run_current_ma, speed_tps, finer_requires_running, max_grind_s, run_while_adjusting` |
Events: `arrived`, `stalled`, `limit`, `hand_moved`, `not_running`, `homed`, `stopped`, and for dosing `dose_done`, `dose_stopped`, `dose_aborted` (value = seconds) and `dose_weight` (value = final grams, after settling).

WebSocket commands (same shape as the espresso controller, used by the Waveshare knob remote):
`{"v":1,"type":"cmd","id":7,"data":{"cmd":"goto","args":{"position":12.5}}}` →
`{"v":1,"dev":"grinder","type":"ack","data":{"id":7,"ok":true,"err":null}}`.
Commands: `grind` {preset | seconds | grams, position?}, `grind_stop`, `tare`, `goto` {position | preset}, `nudge` {delta} (signed turns, coalesced and clamped, for live
dialing with a knob), `jog` {turns}, `stop`, `zero`, `home`, `save_preset` {id, name, position?, dose_s?, dose_g?},
`delete_preset` {id}, `state`.

## Calibration and use
1. Grinder **off and empty** (no beans). Turn the knob by hand toward fine until the burrs just touch
   (you feel it, or a light chirp if you blip the motor). Back off a hair.
2. Web page → **Set zero**. Then set `max_turns` by turning to your coarsest useful setting.
3. Dial in a bean by hand as you do now, then **Save preset**. Recall from the page, the buttons, or the
   espresso controller's bean recipe.
4. After taking the burrs out for cleaning: repeat steps 1–2 (or **Re-home** if the index sensor is fitted).
   Presets stay valid relative to burr touch.
5. Switching espresso ↔ drip: start the grinder with a few beans in, then recall the preset, as Lelit advises.

## Open questions for Ian
- [x] Model: PL53/110 Fred (nameplate photo).
- [ ] Photo of the knob area from above and the side, with a ruler, and the knob pulled off (how is it held on?).
- [ ] Room beside the knob for a NEMA 17, and clearance to the cabinet above (the grinder sits under one).
- [ ] Want the optional "grinder running" sensing (protects against clogging when going finer)?
- [ ] Local buttons on the grinder, or phone / espresso controller / Waveshare knob only?
- [ ] Confirm the grind button is a 2-terminal mains momentary switch (photo of its back with the grinder unplugged).
- [ ] Which scale do you have (brand/model)? Decides Bluetooth scale vs load cell.
