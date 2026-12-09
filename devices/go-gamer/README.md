# Go Gamer → chord synth: feasibility and plan

_Dec 8, 2026, updated after the teardown photos. Research only, no firmware yet._

## Confirmed from the teardown

- **Model DGUN-3910** (Go Gamer Classic, 300 games). Board **DR2864-06-COB**, date code 231230.
- **Main chip: chip-on-board epoxy blob**, the NES-on-a-chip type. It can't be identified or reprogrammed.
- **Game flash: a small parallel NOR chip (probably 128 Mbit) on its own little carrier board, marked "057-128" and dated 231230.** The carrier is soldered to the main board by two rows of castellated edge pads, about 24 per side. It is *not* SPI, so there's no clip-on reflash, but the carrier is much easier to work with than a bare TSOP-48 (see "Flash carrier" below).
- **USB-C is power only**, through a slide power switch next to it. The 3×AAA bay is wired in with red/black leads.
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

**USB-C choice:** simplest is to route the stock USB-C's 5 V to the XIAO's 5 V pin (charging works) and leave data unconnected. Firmware updates then need the case open. Better: run the stock USB-C's D+/D− to the S3 too (the stock board probably doesn't route them; check under a loupe) to get **flashing and USB-MIDI through the original port**.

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
