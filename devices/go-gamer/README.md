# Go Gamer → chord synth: feasibility and plan

_Dec 8, 2026, updated after the teardown photos. Research only, no firmware yet._

## Confirmed from the teardown

- **Model DGUN-3910** (Go Gamer Classic, 300 games). Board **DR2864-06-COB**, date code 231230.
- **Main chip: chip-on-board epoxy blob**, the NES-on-a-chip type. It can't be identified or reprogrammed.
- **Game flash: a small parallel NOR chip (probably 128 Mbit) on its own little carrier board, marked "057-128" and dated 231230.** The carrier is soldered to the main board by two rows of castellated edge pads, about 24 per side. It is *not* SPI, so there's no clip-on reflash, but the carrier is much easier to work with than a bare TSOP-48 (see "Flash carrier" below).
- **USB-C is power only, confirmed (board rev DR2864-06-COB-T).** It's a **6-pin** USB-C receptacle (VBUS, GND, CC1, CC2 only), so it physically has no D+/D− pins. R15/R20 are 5.1 kΩ CC pull-downs, which ask a charger for 5 V. D2/D3/D4 look like diodes that OR the USB 5 V and the 3×AAA battery together. **U1** (3-pin SOT-89 package by C3) is the LDO regulator making the logic rail, most likely 3.0–3.3 V, which fits the 2.7–3.1 V flash. The two round pads beside C3 are a likely spot to measure that rail. There's no charging circuit, since the AAA cells aren't rechargeable.
- Getting USB data (flashing or USB-MIDI through the original port) would mean swapping in a 16-pin USB-C receptacle and running new D+/D− wires. That matters only for the ESP32 path.
- **Audio:** an 8-pin mono amp (U4) sits next to the switched 3.5 mm jack (marked PHOTO-JACK). The speaker is on 2 leads to SPK OUT. The jack's switch cuts the speaker when headphones go in.
- **Buttons:** carbon-pad contacts printed on the main board for the d-pad, A, B, Start and Reset, plus two small side tact switches on the top edge (probably volume). LED1–LED5 backlight the buttons.
- **Screen:** about 2.4", portrait 3:4 (most likely 240×320), on a hot-bar-soldered orange flex. A flex that wide almost always means an 8-bit parallel (8080) bus. The ESP32-S3 can drive that natively with `esp_lcd` i80.
- **Room inside:** the board is single-sided and sits flat against the front shell. The only real free volume is the **AAA bay** (about 52×36×10 mm) once the batteries come out.

## Path A: hack the NES clone (looked at properly, Dec 8)

**Has anyone done it?** Not on this exact board (DR2864, DGUN-3910). Nobody has published a dump, and MAME doesn't list it. But the same job has been done on close relatives:
- **Sup Game Box 400-in-1** (VT/OneBus chip, TSOP-48 parallel flash, same as yours). Someone ran their own 6502 code with the stock TFT working. ([guide](https://nyh-workshop.github.io/Custom-ROM-Sup-Game-Box-400in1/Custom_ROM), [Hackaday.io](https://hackaday.io/project/175322-dissecting-a-hand-held-noac-console-sup-400-in-1))
- **My Arcade Gamer V (DGUN-2573)**, a sibling My Arcade handheld (VT32, 32 MB S29GL256 parallel flash). Its whole menu has been disassembled and can be rebuilt byte-for-byte, though the published work runs in an emulator. ([dgun2573-disasm](https://github.com/GamingFanboy365/dgun2753-disasm))
- VT03/OneBus test ROMs and emulators that understand these chips (EmuVT, NintendulatorNRS, MAME). ([colortest-vt03](https://gh.hhj520.top/freem/colortest-vt03))

**The concrete process** (it follows the Sup 400-in-1 recipe):
1. **Tools:** hot-air station (or flux and braid), an XGecu **T48** programmer, and either its TSOP-48 adapter or a TSOP-48-to-DIP breakout to wire the carrier to. About $100–150 in total.
2. Lift the 057-128 flash carrier (see "Flash carrier"). Read it on the T48 (it should identify as a 128 Mbit S29GL-type part) and **keep that dump safe**. It's the only copy of the screen-init code for this board.
3. Worth it: put the carrier on headers so later reflashes are unplug and plug back in.
4. Load the dump in EmuVT/MAME. Keep the first 512 KB "startup template" (CPU setup, **TFT init**, any opcode bit-swap), clear the menu region, and patch in a jump to our code.
5. Write the synth in 6502 assembly (ca65 or asm6f), test it in an emulator, then write it back.

**Risks:** if this unit scrambles opcodes or hides the TFT init somewhere unusual, step 4 can take weeks of disassembly. Every code change means pulling the chip and reflashing, because USB-C has no data lines. A slip with hot air on the TSOP can kill the board.

**What it would sound like:** a real NES sound chip (APU).
- 2 pulse/square voices (12.5 / 25 / 50 % width) + 1 triangle + 1 noise + a 7-bit sample channel.
- **That's one true 3-note chord**: two pulses plus the triangle. The triangle has no volume control, so it works as the bass or root rather than a pad.
- 4-note chords and 7ths come from the classic chiptune trick of fast arpeggios on one channel. That's the Mega Man / Castlevania sound.
- No filters, no detune, no smooth pads. It sounds like a Game Boy / NES chord box, not a synth pad. Some VT chips add a second APU, but we'd only find out after dumping.
- There's already a NES synth to compare with: [SynthNes](https://avicr.itch.io/synthnes) (MIDI-driven, real NES hardware).

**Zero-risk first step:** the chord engine and controls are plain NES code. I can write them as a normal `.nes` ROM that runs in any emulator (Mesen, or a phone NES app with a controller) **before anyone touches the soldering iron**. If you like the sound, the same code goes onto the Go Gamer via the steps above. If not, Path B.


## Flash carrier (from Ian's close-up, Dec 9)

The flash isn't soldered straight to the main board. It sits on a small daughterboard ("057-128", 231230) with castellated pads down both long edges. Factories use these so one main board takes whichever flash chip is cheapest that month, often a BGA part. The carrier almost always re-creates the standard **TSOP-48 NOR pinout** (pins 1–24 down one side, 25–48 back up the other), so the main board doesn't care which chip is fitted.

**What that changes:**
- **Removal is easier.** Castellated pads let go with hot air, or with flux and braid along each edge. There are no 0.5 mm TSOP legs to bend. Nothing on the chip itself gets touched.
- **No TSOP adapter needed** if the pads follow the TSOP-48 order. Short wires from the carrier pads to a TSOP-48-to-DIP-48 breakout (or straight to the T48's TSOP-48 adapter pads) let the T48 treat it as a normal S29GL/MX29GL-style chip.
- **It can be made socketable.** If the pad pitch is 1.27 mm, solder 1.27 mm header pins to the carrier and a matching female header to the main board's pads. After that every reflash is pull it out, program it, plug it back in. Check clearance first, because the LCD sits over this area.

**Confirming the pinout before wiring anything:**
1. Count the pads per side (24 + 24 = TSOP-48 layout) and measure the pitch (calipers across 10 pads).
2. With the board unpowered, use a multimeter in continuity mode: standard TSOP-48 NOR has **VCC on pin 37** and **GND on pins 27 and 46**. Check those against the main board's 3.3 V rail and ground.
3. Read the chip marking (angled light, or a phone macro photo) and pull its datasheet. A BGA chip on a TSOP-pattern carrier is fine.
4. Optional cross-check: pin 47 is BYTE# (often tied to ground or VCC on the main board) and pin 11 is WE#.

**Programming route:** lift the carrier, wire or socket it to the T48, **read twice and compare the two dumps** before writing anything. Keep that dump forever. Reading it in-circuit isn't worth trying, because the NES chip shares the bus and would fight the programmer.

## The flash chip, identified (Dec 9)

Marking: **SAMSUNG K5L5563CAA-D770** (date code 1507, which looks like a 2015 chip reused in a 2023 board, normal for these toys). ([datasheet summary](https://www.datasheetcafe.com/k5l5563caa-d770-datasheet-pdf/))
- A multi-chip package: **256 Mbit NOR flash (16M × 16)** plus 64 Mbit pseudo-SRAM, in an **84-ball BGA**. That's why it's on a carrier: nobody hand-solders that, and the carrier turns it into an edge-pad part.
- **2.7–3.1 V.** Don't run it from 5 V, and 3.0 V is safer than 3.3 V for long sessions.
- AMD-style NOR command set: 555/2AA unlock, A0 program, 80/30 sector erase, 90 autoselect. Samsung's manufacturer ID is **0xEC**, which makes a handy wiring check (below).
- The carrier says "128", so the NES chip probably only uses half the flash (16 MB). The top address line is likely tied off on the carrier.
- The two small resistors on the carrier (01C = 10 kΩ) are almost certainly pull-ups holding the RAM half and/or write-protect disabled. Leave them.

**Carrier pinout: 22 pads per side = the 44-pin SOP NOR layout** (Ian counted, Dec 9). This is the old 29LV160-style package (500 mil, **1.27 mm pitch**), and many famiclone boards are still laid out for it. Standard SOP-44 pinout ([MX29LV160 datasheet](https://www.insidegadgets.com/wp-content/uploads/2017/09/MX29LV160.pdf)), counting anticlockwise from pin 1:

| Pins | Signal | | Pins | Signal |
|---|---|---|---|---|
| 1 | RESET# | | 23 | **VCC** |
| 2–3 | A18, A17 | | 24–31 | Q4, Q12, Q5, Q13, Q6, Q14, Q7, Q15 |
| 4–11 | A7 … A0 | | 32 | **GND** |
| 12 | CE# | | 33 | BYTE# |
| 13 | **GND** | | 34–42 | A16 … A8 |
| 14 | OE# | | 43 | A19 |
| 15–22 | Q0, Q8, Q1, Q9, Q2, Q10, Q3, Q11 | | 44 | WE# |

**The catch:** a standard SOP-44 only reaches A19 (16 Mbit), but this carrier is labelled 128 (Mbit), which needs **3 more address lines (A20–A22)**. Famiclone makers usually put them on pins a real 16 Mbit chip doesn't strictly need. The likely candidates are **pin 1 (RESET#), pin 33 (BYTE#), and one of the two ground pins (13 or 32)**. That fits the two 10 kΩ resistors on the carrier, which would hold the real chip's RESET# and write-protect high, since those pins have been repurposed.

**Checks (board unpowered, multimeter on continuity):**
1. Find pin 1: look for a dot, a notch or a chamfered corner on the carrier's silkscreen.
2. Pin 23 to the 3 V rail (U1's output / the pads by C3). That confirms the orientation.
3. Pins 13 and 32 to ground. **If only one beeps, the other is an extra address line.**
4. Pins 1 and 33: on a standard board they'd go to a pull-up or VCC. If they run toward the epoxy chip instead, they're address lines too.

The DIY programmer settles any doubt: with the 41 standard pins wired, the ID read should return 0xEC. Then toggle each mystery pin while dumping. An address line changes the data, while a dead pin doesn't.

## Programming without a T48

**Arduino Uno: no.** It's 5 V logic, which would damage a 3 V chip without level shifters on about 45 lines, and it only has 20 pins.

**ESP32-S3 (or a Raspberry Pi Pico): yes.** Both run 3.3 V logic and have native USB.

| Signal group | Lines | How |
|---|---|---|
| Address A0–A19 + 3 extra (A20–A22) | 23 | **3 × 74HC595** shift registers (24 outputs), 3 GPIO (data, clock, latch) |
| Data DQ0–DQ15 | 16 | Direct GPIO (bidirectional) |
| CE#, OE#, WE#, RESET# | 4 | Direct GPIO |
| Total GPIO | **23** | ESP32-S3 DevKitC or a Pico has enough. An original ESP32 is too tight. |

Parts: 3 × 74HC595, a breadboard, 30 AWG wire-wrap wire, a 3.0 V supply for the chip (an LDO or the dev board's 3V3 through a small diode). About $5 if you already have the board.

Process:
1. Lift the carrier and solder thin wires to its pads (or put it on 1.27 mm headers).
2. **Wiring check:** send the autoselect sequence (AA→555, 55→2AA, 90→555, then read address 0). It should return **0x00EC**. If it doesn't, the wiring or pinout is wrong, and no writes happen until it does.
3. **Dump:** read all words and stream them over USB serial. The full 32 MB takes roughly 1–2 minutes. Dump twice and compare checksums.
4. **Write:** erase only the sectors that change (the menu region), then word-program them. That's seconds to a minute, not a full-chip rewrite.
5. Verify by reading back, then re-solder or plug the carrier back in.

I'd write the programmer firmware (ESP32-S3 with ESP-IDF, or Arduino) plus a small Python script on the Mac for dump/flash/verify.

**T48 vs DIY:** the T48 (~$70) is quicker to get going and well proven, but it won't list this Samsung part, so you'd pick a compatible TSOP NOR and turn off the ID check. The DIY programmer costs almost nothing, we fully understand it, and it can be reused for the next reflash. Both need the carrier lifted and wired.

## DIY programmer with Ian's ESP32-WROOM-32 (Dec 9)

Ian has an original **ESP32-WROOM-32 30-pin dev board** (CP2102, USB-C) and an Elegoo MB102 breadboard supply (3.3 V / 5 V). That's enough brains. It just needs shift registers.

**Why not 8-bit mode?** The Samsung chip is x16 only (no BYTE# pin), and pin 33 on the carrier is probably reused as an address line anyway. So all 16 data lines are needed.

**Pin budget:** a 30-pin board gives 19 usable in/out GPIO plus 4 input-only (34, 35, 36, 39). 3 address 595s + 16 data in/out + control would be 25, which is too many. The trick:
- **Address:** 3 × 74HC595 (A0–A22, plus one spare), with their output-enable tied low.
- **Writing data:** 2 more 74HC595s on the *same chain*, with their output-enable on a GPIO so they go high-impedance while reading.
- **Reading data:** the 16 data lines also go straight to 16 ESP32 inputs (12 normal GPIO + the 4 input-only pins).

| ESP32 pins | Job |
|---|---|
| 2, 5, 12, 15 | 595 chain: SER, SRCLK, RCLK, data-595 OE. Boot-strapping pins are safe here because they only drive 595 inputs |
| 4, 16, 17 | Flash CE#, OE#, WE# (10 kΩ pull-ups to 3.3 V so the flash stays quiet while the ESP32 boots) |
| 13, 14, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33, 34, 35, 36, 39 | DQ0–DQ15 inputs |
| 1, 3 | Left alone: USB serial to the Mac |

That uses 23 of 23, so it's tight but it fits. Every chain shift moves 40 bits (24 address + 16 data).

**Speed:** about 2 µs per word, so reading 16 MB is about 20 s. Sending it to the Mac at 921,600 baud takes about 3 minutes. Writing only the changed sectors takes seconds.

**Voltage:** first measure the Go Gamer's own logic rail (U1's output, the pads by C3, with the batteries in). If it's 3.3 V, power the flash from the same 3.3 V as the ESP32. If it's about 3.0 V, power the flash from 3.3 V through a 1N5817 diode (about 3.0 V). The ESP32's 3.3 V signals are then within the chip's normal tolerance.

**Safety order:** check pins 13 and 32 with a multimeter *before* wiring. A pad that's really ground must never be driven by a 595 output.

**Mounting the carrier:** the carrier was made to drop into a SOP-44 footprint (1.27 mm pitch, 500 mil). A cheap **SOP-44 → DIP-44 adapter PCB** should take it directly. Solder the carrier on, and it plugs into a breadboard like a normal chip.

### Still to get

| Item | Qty | Approx. |
|---|---|---|
| 74HC595 (DIP-16) | 5 (buy a 10-pack) | $6 |
| SOP-44 → DIP-44 adapter PCB (1.27 mm) | 2 | $3 |
| 830-hole breadboard + jumper wire kit | 1 each (if not already in the bins) | $10 |
| 10 kΩ resistors, 100 nF capacitors | 4 each, 5 caps | in any kit |
| 1N5817 diode | 1 (only if the rail measures ~3.0 V) | — |
| Multimeter, soldering iron, flux, solder wick | if not already owned | — |
| Hot-air station | optional; flux + wick + iron can lift the carrier's castellated pads | $40 |

### Software (to write once you say go)
- ESP32 firmware (Arduino or ESP-IDF): `id`, `dump`, `erase <sector>`, `write`, `verify` commands over serial.
- A Mac Python script: `flash.py dump go-gamer.bin`, `flash.py write menu.bin --at 0x...`, with checksums and two-pass verify.

## Path B: keep the stock board as a carrier, add an ESP32-S3

The stock board is more useful than expected. It keeps doing everything except "think".

| Keep on the stock board | How |
|---|---|
| Carbon-pad buttons + side buttons | Cut the trace from each pad to the epoxy chip with a knife; solder a thin wire from the pad side to a GPIO (internal pull-up, pads short to GND) |
| Amp U4, speaker, switched jack | Cut the trace from the chip's audio out to U4's input; feed U4 from our DAC instead. Jack-switching of the speaker keeps working for free |
| USB-C + power switch | Rewire as the charge input for the new battery (see below) |
| Button LEDs | Optional: drive from a GPIO for a "note on" flash |
| Screen | **Try to reuse first** (i80 8-bit); fallback is a 2.4" 240×320 SPI ST7789/ILI9341 module, which is the same size |

The epoxy chip has to be stopped. Cut its supply trace (or hold its RESET pad low; there's a RESET test pad by the DR2864 label) so it can't fight our signals.

| New part | Pick | Goes where |
|---|---|---|
| MCU | **Seeed XIAO ESP32-S3** | AAA bay. Built-in LiPo charger + its own USB-C (for flashing and USB-MIDI; see below) |
| DAC | **PCM5102A** breakout (I2S) | AAA bay. Line out into U4's input; can also drive the jack directly for cleaner headphone sound |
| Battery | 1S LiPo, flat ~503040 (~600 mAh) or 503450 (~1000 mAh) | AAA bay, under the boards |
| Button inputs | **PCF8574 / MCP23017 I2C expander** if the screen ends up on i80 (it eats ~12 pins) | Glued to the back of the stock board |

**USB-C choice:** simplest is to route the stock USB-C's 5 V to the XIAO's 5 V pin (charging works) and leave data unconnected. Firmware updates then need the case open. Better: replace the stock 6-pin power-only USB-C receptacle with a 16-pin one and wire its D+/D− to the S3 to get **flashing and USB-MIDI through the original port**.

## Control mapping (unchanged)

| Input | Action |
|---|---|
| D-pad (8-way incl. diagonals) | Diatonic chord on that degree: ↑ I, ↗ ii, → iii, ↘ IV, ↓ V, ↙ vi, ← vii°, ↖ I (octave up) |
| **A** (hold) | Swap quality: major ↔ minor (borrowed chords) |
| **B** (hold) | Add the 7th |
| **A + B** (hold) | sus4 / sus2 |
| **Start** tap / hold + d-pad | Next key (circle of fifths) / mode or octave |
| **Reset** tap / hold + d-pad | Play style (block, strum, arp, bass+chord) / sound patch and tempo |
| Side buttons | Volume (digital, in the synth engine) |
| Screen | Big chord name, Roman numeral, key, mini keyboard |

Voice-leading picks the closest inversion each time. Engine: 6–8 voices, 44.1 kHz, PolyBLEP saw/square, ADSR, filter, chorus.

## Still needed

1. A close photo of the screen flex where it lands on the board (to count the pins), and any text on the back of the screen panel. That decides reuse vs. a new 2.4" SPI panel.
2. A rough depth of the AAA bay (ruler is fine).
3. Your pick on the direction card.
