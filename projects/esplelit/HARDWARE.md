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
  the whole machine. Fine to keep as-is; moving it to sit only in the heater leg
  (as the Anna guide suggests) is optional.
- On the TEM the brew thermostat is replaced by EC + NTC + SSR, in the same place
  our SSR goes. **Our 2007 non-TEM machine should have a coffee thermostat in that
  spot instead**; that is the one we remove. T2 (steam) is switched in by INT.3.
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

## What we add
| Part | Job | Notes |
|---|---|---|
| **ESP32-S3 DevKitC-1** (N8R2 or N16R8) | Brain, Wi-Fi, BLE | Any S3 board works; pins below assume DevKitC-1 |
| **MAX31855K breakout** + **M4 K-type thermocouple** | Boiler temperature | Screws into the steam thermostat's hole (away from the cold-water inlet). Add a 10 nF cap across T+/T-. If the reading drops while heating, swap the wires. |
| **SSR-25DA** (or 40DA) + small heatsink | Switches the heater | 1050 W at 120 V is ~9 A. Zero-cross SSR, 3–32 V DC input. Mount on metal, it gets warm. |
| **HLK-PM05** (5 V 3 W) | Logic power from mains | Fused input (500 mA slow-blow). Keep it away from the boiler. |
| **120 V AC-detect opto modules** ×2 | Sense coffee and steam buttons (phase 1) | Isolated "switch is on" signals. Not needed if you take the Phase 1b route below. |
| **Pressure transducer** 0–1.2 or 0–1.6 MPa, 5 V, 0.5–4.5 V out, 1/8" NPT | Brew pressure | Tee on the pump outlet (see the Anna guide: rotate the pump's rubber mounts 180° to make room). Divider 10k/20k into ADC. Reads pump-side pressure, slightly ahead of the puck. |
| *Phase 2:* **zero-cross TRIAC dimmer** (RobotDyn-style) | Pump power control | Vibratory pumps need half-cycle skipping, not phase angle. Rated for the pump's inductive load. |
| *Optional:* SSD1306/SH1106 OLED + rotary encoder | Local display | Phone UI covers it; nice to have on the machine. |
| *Optional:* HX711 + 500 g load cell | Drip-tray scale for brew-by-weight | Later. |

Approximate cost without the optional bits: US$35–55.

## Wiring concept
```
 Mains L ──[power switch]──[SSR load]──[165 °C safety]──[heater]── N
                               ^
         ESP32 GPIO4 ──[NPN/logic MOSFET]──┘  (SSR control side, 5 V)

 Remove the 95 °C coffee thermostat and the 125 °C steam thermostat; the SSR is
 the only regulator. KEEP the 165 °C safety thermostat, ideally on the phase
 side between SSR and heater, so a trip cuts only the heater (the pump still
 works to cool the boiler). The Anna guide notes the factory position also cuts
 the pump/valve neutral.
 Re-wire the ready light across the heater: it then blinks with the PID duty.
 HLK-PM05 input from the switched side of the power switch.

 Solenoid coil ──> opto #1 ──> GPIO5  (= shot running; pump still on the original switch)
 Steam switch ──> opto #2 ──> GPIO6
 Pressure sensor (5 V) ──> 10k/20k divider ──> GPIO1 (ADC1)
 MAX31855: SCK GPIO12, MISO(SO) GPIO13, CS GPIO10, 3.3 V, GND
 Phase 2 dimmer: Z-C GPIO7, PWM/gate GPIO8
```
Pin numbers are defined in one place: [`firmware/src/pins.h`](firmware/src/pins.h).

## Safety layers (in order)
1. **Factory safety thermostat** in series with the heater. Never removed.
2. **Ready light across the heater**: a visible check that heat follows the PID.
3. **Firmware hard limits**: heater off above 160 °C, on any thermocouple fault,
   or if temperature has not risen after 60 s of full heat (runaway / dry boiler).
4. **Watchdog**: ESP task watchdog resets the chip; the SSR pin defaults LOW at
   boot, so a crash means heater off.
5. **Idle shutoff**: back to standby after a configurable time (default 30 min).

## Phase 1 vs 1b: who switches the pump?
- **Phase 1 (least rewiring, what the firmware does now):** pump and valve stay on
  the original buttons. Opto modules tell the ESP32 when a shot or steam is on,
  so it can time shots and boost heat.
- **Phase 1b (GaggiMate style):** buttons become low-voltage inputs to the ESP32
  (no opto needed), and the ESP32 switches the pump (TRIAC dimmer) and the 3-way
  valve (small SSR). Needed for pre-infusion and pressure profiling. The firmware
  already has the pump power logic (`pulse_skip.h`); the outputs get wired up in
  phase 2. Note: the original Steam+Coffee hot-water combo goes away unless we add it.

## Rule: the machine always works without the knob or phone
Ian's requirement. How each phase meets it:
- **Phase 1:** the coffee and steam buttons stay wired exactly as stock; the
  ESP32 only listens. The controller turns on with the machine's power switch
  (`powerOnAtBoot`, default on), holds temperature on its own, and pressing the
  coffee or steam button wakes it from auto-standby. The knob and phone are
  optional remotes: if they're off or out of range, nothing changes.
- **Phase 2 (ESP drives pump and valve):** the buttons stay the primary control.
  The ESP reads them and runs the pump/valve itself (needed for pre-infusion), but
  the pump and solenoid are fed through a **DPDT relay whose normally-closed
  contacts restore the stock wiring** (button → pump/solenoid). The ESP only
  energises the relay to take over once it has booted and passed its self-check.
  ESP dead, unpowered, crashed or faulted = relay drops = machine works like stock
  (minus PID; the heater SSR fails off, so in that state you'd want the stock
  thermostats or a manual bypass switch for heat; to decide before phase 2).
- Nothing on the knob is required to pull a shot; it can only adjust and monitor.

## Install steps
1. Bench test: ESP32 + MAX31855 + SSR switching a lamp. Confirm the web UI works.
2. Photograph and label all machine wiring.
3. Fit thermocouple, pressure T-fitting (PTFE tape), opto sense wires.
4. Wire the SSR, move the safety thermostat, remove the two regulating thermostats.
   Test with the lid off, watching the temperature curve in the UI.
5. First heat to a low target (80 °C) and watch it climb.
6. Run the PID autotune, save. Then measure the real basket temperature (Scace or a
   thermocouple in a puck of grounds) and set `brewOffset`: the probe on top of the
   boiler reads hotter than the puck, so expect a non-zero offset.
