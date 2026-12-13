# Hardware plan

> **Mains voltage.** Everything here sits inside a machine full of 120/230 V and a
> boiler at 1.5 bar. Unplug it, discharge, and keep the factory safety thermostat
> (and thermal fuse) wired in series with the heater no matter what. The ESP32 is
> never the last line of defence.

## Ian's machine
Nameplate: **ART. PL041/110**, 1050 W, **120 V 60 Hz**, pump 12–15 bar, 2 L tank,
heat-up ~3 min, produced 06/06/2007.

## How the stock PL041 works
Based on Lelit's PL41EM schematic (doc 8000059, as summarised in the
[GaggiMate Anna guide](https://docs.gaggimate.eu/docs/community-lelit-anna-pl41em/));
confirm against the 2007 machine when the cover is off:
- 1050 W element in a small boiler.
- **Coffee thermostat 95 °C** and **steam thermostat 125 °C**, selected by the steam
  button. Thermostat swing is several °C, which is what we are fixing.
- **Safety thermostat 165 °C** (manual reset) in the heater circuit.
- Vibratory pump (OLAB on newer units), switched by the coffee button.
- 3-way solenoid on newer units; unknown for 2007.
- Ready light, power light, 0.33 µF anti-interference capacitor.
- Photograph every connector before pulling anything. Lelit Fastons are very
  tight: pull straight along the terminal, rocking gently, never at an angle.

### US 110 V wiring (Lelit diagram PL041TEM/110, 02/05/2017)
Ian sent the [1st-line copy](https://www.1st-line.com/wp-content/uploads/2023/02/Electrical-Diagram-PL41TEM.pdf)
of the factory diagram. Parts: IG power switch, INT.2 coffee switch (coffee + hot
water), INT.3 steam switch (double pole, steam + hot water), T2 125 °C steam
thermostat, T3 165 °C manual-reset safety thermostat, S3 ready light, RES.1 element,
EV solenoid valve, PM pump with PP thermal protector, EC electronic card + NTC +
solid-state relay (the TEM's factory PID).
What it tells us for our build:
- **T3 safety is on the phase line right after the power switch**, so a trip cuts
  the whole machine. We leave it exactly there.
- On the TEM the brew thermostat is replaced by EC + NTC + SSR. **Our 2007 non-TEM
  machine has a coffee thermostat in that spot instead, and we keep it** as the
  fail-safe regulator. T2 (steam) is switched in by INT.3, also kept.
- The pump has an inline thermal protector (PP). Keep it, also in phase 2 when
  the dimmer drives the pump.
- This 110 V TEM has a solenoid valve (EV). Whether the 2007 unit does is still to
  confirm.

### Water path (from the Home-Barista thread Ian sent, a 2010-era PL041)
[How does my Le'Lit PL041 work?](https://www.home-barista.com/espresso-machines/how-does-le-lit-pl041-work-t13593.html)
- Tank → Ulka vibratory pump → non-adjustable OPV at the boiler inlet (bypass hose
  back to the tank) → boiler, which sits directly on top of the group.
- Brew water leaves the **top** of the boiler, goes to the **3-way solenoid**, then
  down a PTFE pipe and a central copper tube *through* the boiler to the shower
  screen. When the solenoid closes, the puck vents back up that tube to the drip
  tray. So these machines do have a 3-way solenoid; 2007 should too (confirm).
- With the hot water switch on, the pump runs but the solenoid stays closed; water
  goes out the steam wand (valve open) or back to the tank via the OPV (valve closed).

Consequences for the build:
- **Sense the shot from the solenoid coil, not the pump.** Put the "brew" opto
  across the solenoid terminals: it is only energised for a real shot, so hot-water
  draws won't start the shot timer. A second opto on the pump (optional) tells the
  firmware when any water is flowing.
- The pressure tee goes on the pump outlet, before the OPV, as in the Anna guide.
- The central brew tube through the boiler means boiler temp tracks brew temp more
  closely than on an offset-group machine, but the offset still needs measuring.

## Ground rules (Ian)
1. **No front-panel changes.** Power switch, coffee and steam buttons, lights all
   stay as they are and keep their original jobs. The knob is the new interface.
2. **Fail-safe to stock.** If the ESP32 is dead, unpowered, crashed or faulted, the
   machine must behave exactly like an unmodified PL041: switch it on and the stock
   thermostats heat the boiler, the buttons run the pump and steam.
3. The knob and phone are optional; nothing needs them to make coffee.

## How the fail-safe works: a changeover relay on the heater
The stock thermostats **stay wired in**. We add one SPDT relay that picks which path
feeds the heater:
```
                          ┌─ NC ── stock thermostat path (coffee 95 °C / steam 125 °C,
 L ─[power sw]─[T3 165 °C]┤          selected by the steam button, untouched) ──┐
                          │                                                    ├─ COM ─ heater ─ N
                          └──────────── SSR (PID) ─────────────────── NO ──────┘
                 (the SSR input side is tapped upstream of the thermostats)
```
- **Relay off (default, no power, ESP dead):** heater runs on the stock thermostats.
  That is literally the original circuit.
- **Relay on:** the SSR feeds the heater and the PID is in charge. In this mode the
  thermostats are bypassed for heating, but the 165 °C T3 safety stays in series on
  the phase line for both paths, always.
- **The relay is held on by a keepalive, not a plain GPIO.** The control loop
  toggles GPIO9 at 5 Hz into a retriggerable monostable (74HC123, or a TPL5010-style
  watchdog / simple charge-pump) that drives the relay coil through a transistor.
  If the loop stops for ~0.5 s (crash, hang, brown-out, firmware stuck with a pin
  high), the pulses stop, the relay drops, and the stock thermostats take over.
- **Firmware faults also hand back to stock** instead of just turning the heat off:
  thermocouple open/short, over-temperature, heating runaway. The UI and knob show
  "STOCK THERMOSTATS"; reset from the app/knob (or power-cycle) to go back to PID.
- **Break-before-make in software:** the firmware turns the SSR off, waits 200 ms,
  moves the relay, waits 200 ms, then lets the SSR heat (`core/takeover.h`). Relay
  contacts never switch under PID load. (On a sudden ESP death the relay can open
  under load once; a 16 A relay on a 9 A resistive load handles that.)
- On power-up the stock thermostats heat for the first ~3 s until the ESP has a
  good temperature reading, then the PID takes over. Not noticeable in practice.

Phase 2 (ESP drives the pump/valve for pre-infusion) uses the **same idea**: a DPDT
changeover relay whose NC contacts are the stock wiring (coffee button → pump and
solenoid). The ESP senses the button through an opto on the existing wire and,
only while its keepalive is running, drives the pump through the TRIAC instead.
Same keepalive line can hold both relays.

## Where the thermocouple goes (thermostats stay)
Both thermostat holes stay occupied, so the thermocouple can't use the Anna
guide's spot. Options, best first:
1. **Ring-lug (washer) K-type thermocouple, M4,** under one of the thermostat or
   boiler-flange mounting screws, with a dab of thermal paste. Cheap, reversible.
2. A thin-tip probe clamped against the boiler wall under the insulation.
3. If the boiler has a spare threaded port (check when the lid is off), an M4 or
   1/8" probe there.
The PID autotune absorbs the slower response of a surface probe; the brew offset
gets measured either way.

## Brew-water probe (permanent "shot" sensor)
Where the brew water goes after the solenoid, from the
[1st-line PL041 parts diagram](https://www.1st-line.com/technical-support/lelit-technical-support-page/parts-diagram-lelit-pl041-anna/)
and the photos in the [Home-Barista teardown](https://www.home-barista.com/espresso-machines/how-does-le-lit-pl041-work-t13593.html)
(a 120 V PL041 with a 03/2007 Ulka EP5, so the same era as Ian's):
- Solenoid (MC010) → grey PTFE tube with a red band → **push-in fitting with a
  green collet on the brass boiler top** → central copper tube straight down
  through the boiler → dispersion block (MC062) → shower screen.
- The group is bolted directly under the boiler, so there is no way to get a wire
  into the group itself. The boiler-top push-fit is the last reachable point.

**Plan:** replace that push-fit with a small brass tee:
```
         compression gland + 1.0 mm sheathed K-type probe
                       │  (probe runs straight down inside the central tube)
     PTFE from  ──── [ tee ] ──── (branch)
     solenoid          │
                 boiler-top port (same thread as the old push-fit)
```
- The probe tip sits **inside the central brew tube**, in the water that is about
  to hit the shower screen. During a shot it reads real brew-water temperature with
  ~1 s lag. Between shots that water sits inside the boiler, so it reads close to
  boiler temperature (no misleading cold readings, unlike a probe in the PTFE line).
- Choose the probe length so the tip ends a few cm above the dispersion block.
  Measure the tube depth with a stiff wire first.
- It sees full brew pressure (9–12 bar) and the 3-way valve's backflush, so
  brass/stainless only, no plastic push-fits on the probe side. Backflushing
  keeps it clean.
- The boiler-top fitting is most likely Lelit **MC075**, which Espresso Parts lists
  as an **M6 straight fitting for 5 mm tube** on top of the boiler
  ([listing](https://www.espressoparts.com/products/lelit-m6-straight-fitting)).
- The [PL41QE copper tube thread](https://www.home-barista.com/repairs/lelit-pl41qe-copper-tube-replacement-t52901.html)
  shows how it's built: the central copper tube (**MC027**) is threaded at both
  ends. The bottom end screws into the lower boiler half; the top end pokes up
  through the boiler top and the quick-connect **MC075 screws onto the tube** with
  internal threads. So the M6 thread is a male thread **on the copper tube itself**,
  and those threads are thin and fragile: one user's tube sheared off inside the
  fitting. Lelit techs tighten MC075 only "as tight as one finger on the spanner",
  with one wrap of thin PTFE tape. Replacing the tube means splitting the boiler
  (start with the bottom nuts); coffeeco.com.au has a step-by-step article.
- So: M6 x 1.0 male on the tube, 5 mm OD PTFE, ~3 mm bore. Use a **1.0 mm probe**.
  Parts chain: **M6 female → 1/8" BSP male adapter** (replaces MC075 on the tube),
  1/8" BSP brass tee, 1/8" BSP compression gland for a 1.0 mm sheath, and a 1/8" BSP
  push-in or compression fitting for the 5 mm PTFE on the branch.
- **Protect the copper tube threads:** assemble the tee, gland and PTFE fitting on
  the bench first, then screw the whole assembly onto the tube with one finger of
  torque. Afterwards, always hold the adapter with a second wrench when tightening
  anything on the tee, and support the tee (a small bracket or cable tie) so its
  weight and the PTFE line can't lever on the tube. Buy a spare MC027 and MC075 in
  case the thread is already weak; check it with calipers when the lid is off
  (6 mm OD, 1.0 mm pitch).
- Read by a second MAX31855 (CS on GPIO11, sharing SCK/MISO). Optional: firmware
  runs fine without it.

**What the firmware does with it:** shows brew-water temperature on the knob and
app during shots, and **learns the brew offset** automatically: the average
boiler-minus-water difference over the stable part of each shot (8 s in onward,
shots of at least ~14 s). The app shows the learned value and a "Use learned
offset" button, so no Scace or puck test is needed.

## What we add
| Part | Job | Notes |
|---|---|---|
| **ESP32-S3 DevKitC-1** (N8R2 or N16R8) | Brain, Wi-Fi | Any S3 board works; pins below assume DevKitC-1 |
| **MAX31855K breakout** + **K-type ring-lug thermocouple (M4)** | Boiler temperature | See mounting above. Add a 10 nF cap across T+/T-. If the reading drops while heating, swap the wires. |
| **2nd MAX31855K** + **1.0 mm sheathed K-type probe** (~100–150 mm) + 1/8" BSP gland, tee and M6 adapter | Brew-water temperature in the central tube | See "Brew-water probe" above. |
| **SSR-25DA** (or 40DA) + small heatsink | PID heater switch | 1050 W at 120 V is ~9 A. Zero-cross SSR, 3–32 V DC input. Mount on metal. |
| **SPDT power relay, 16 A, 5 V coil** (e.g. Omron G2RL-1-E or a 16 A relay module) | Heater changeover: stock (NC) vs PID (NO) | Coil driven by a transistor + flyback diode from the keepalive circuit. |
| **Keepalive:** 74HC123 monostable (or TPL5010) + NPN/MOSFET | Holds the relay only while the control loop runs | ~0.5 s timeout. |
| **HLK-PM05** (5 V 3 W) | Logic power from mains | Fused input (500 mA slow-blow), fed from the switched side of the power switch. |
| **120 V AC-detect opto modules** ×2 | Sense the shot (solenoid coil) and the steam button | Tap the existing wires inside; nothing changes on the panel. |
| **Pressure transducer** 0–1.2 or 0–1.6 MPa, 5 V, 0.5–4.5 V out, 1/8" NPT | Brew pressure | Tee on the pump outlet (Anna guide: rotate the pump's rubber mounts 180° for room). Divider 10k/20k into ADC. |
| *Phase 2:* zero-cross TRIAC dimmer + DPDT 10 A changeover relay | Pump/valve control with stock fallback | Half-cycle skipping for the vibratory pump. Keep the pump's thermal protector. |
| *Optional:* HX711 + 500 g load cell | Drip-tray scale for brew-by-weight | Later. |

Approximate cost: US$45–70.

## Low-voltage wiring
```
 GPIO4  ──> SSR control + (via NPN/logic MOSFET, 5 V)
 GPIO9  ──> keepalive monostable ──> relay driver ──> changeover relay coil
 Solenoid coil ──> opto #1 ──> GPIO5  (= shot running)
 Steam button wire ──> opto #2 ──> GPIO6
 Pressure sensor (5 V) ──> 10k/20k divider ──> GPIO1 (ADC1)
 MAX31855 (boiler): SCK GPIO12, MISO(SO) GPIO13, CS GPIO10, 3.3 V, GND
 MAX31855 (brew water): same SCK/MISO, CS GPIO11
 Phase 2: dimmer Z-C GPIO7, gate GPIO8 (pump relay shares the keepalive)
```
Pin numbers are defined in one place: [`firmware/src/pins.h`](firmware/src/pins.h).
The ready light stays where it is; it keeps showing whatever the heater path does.

## Safety layers (in order)
1. **165 °C safety thermostat (T3)** on the phase line, in series with both heater
   paths. Never removed or moved.
2. **Stock thermostats** remain the fallback regulator.
3. **Keepalive relay**: no healthy control loop = stock heating within ~0.5 s.
4. **Firmware limits**: above 160 °C, thermocouple fault, or no temperature rise
   after 60 s at full heat → fault → hand back to stock.
5. **Task watchdog** resets a hung ESP (and the keepalive has already dropped).

## Install steps
1. Bench test on a lamp: ESP32 + MAX31855 + SSR + changeover relay + keepalive.
   Check that pulling the ESP's USB or holding it in reset flips the lamp to the
   "stock" side within a second.
2. Photograph and label all machine wiring.
3. Fit the thermocouple, pressure tee, and opto taps (no panel changes).
4. Insert the changeover relay and SSR into the heater feed as drawn; leave the
   thermostats, T3 and all switch wiring as they are.
5. Power on with the ESP unplugged: the machine must heat and brew exactly like
   stock. Then with the ESP: watch it switch to PID after a few seconds.
6. Run the PID autotune, save. Measure the real basket temperature (Scace or a
   thermocouple in a puck of grounds) and set `brewOffset`.
