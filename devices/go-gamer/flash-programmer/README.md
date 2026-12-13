# Go Gamer flash programmer (ESP32 + 5 × 74HC595)

Reads, backs up and rewrites the Go Gamer's game flash (Samsung
K5L5563CAA-D770 on the "057-128" carrier) with Ian's ESP-WROOM-32 dev board.
No T48 needed.

- `flash_programmer/flash_programmer.ino`: the ESP32 sketch (Arduino).
- `flash.py`: the Mac side. `pip3 install pyserial` once.

The order matters: **nothing gets written until the chip has answered its ID
and the original has been dumped twice, identically, and backed up.**

## What you need

| Part | Qty | Note |
|---|---|---|
| ESP-WROOM-32 dev board (30-pin, CP2102) | 1 | already have |
| 74HC595 | 5 | 74HC164 won't do: it has no output latch and no output-enable |
| SOP-44 → DIP-44 adapter PCB | 1 | or solder 30 AWG wires straight to the carrier pads |
| Breadboard (830) + jumpers | 1–2 | the Elegoo kit's is fine; two side by side is roomier |
| 10 kΩ resistors | 4 | pull-ups on CE#, OE#, WE#, data-OE |
| 100 nF capacitors | 6 | one per 595, one at the flash |
| 1N5817 Schottky diode | 1 | only if step 1 measures about 3.0 V (a 1N4007 drops too much) |
| Iron, flux, solder wick, multimeter | | already have |

## 1. Measure the Go Gamer's logic voltage

Batteries in, power on. Multimeter on DC volts: black on ground (the battery
minus or any big ground pad), red on the output of U1 (the 3-legged regulator
by C3; the two round pads beside C3 are the easy spot). Write the number down.

- **3.2–3.4 V**: the flash and the 595s run from the ESP32's 3V3 pin. No diode.
- **about 3.0 V**: put a 1N5817 in series from the ESP32's 3V3 (stripe
  towards the flash). That rail (about 3.0 V) powers the flash **and** the
  five 595s.

Power off and take the batteries out before going on.

## 2. Check the carrier's pins (unpowered, continuity mode)

Pins are numbered like a normal chip: pin 1 at the dot/notch/chamfer, 1–22
down that side, 23–44 back up the other side.

1. **Pin 23 → the rail from step 1** (beeps). That proves which end is pin 1.
2. **Pins 13 and 32 → ground.** Note which beep. One that doesn't beep is an
   extra address line (A22). **Never wire a pin that beeps to ground to a 595.**
3. **Pins 1 and 33**: do they beep to the rail or ground? Note it. On this
   carrier they are probably extra address lines (A20, A21), not RESET#/BYTE#.

4. **Pin 44 (WE#, the flash's write pin)**: follow its trace on the main
   board. If it runs to the epoxy chip, Chord Box can save your builds into
   the flash itself and keep them with the power off. If it only goes to a
   resistor or the rail, saving needs one bodge wire. Note which.

Send Claude the results before wiring if any of it is a surprise.

**Ian's board (Dec 13):** U1 legs read 0 / 4.2 / 3.3 V, so the flash runs at
3.3 V (no diode). Pin 23 beeps to U1's 3.3 V leg, so pin 1 is the top-left
pad with the chip text upright and "057-128" at the bottom. Pins 13 and 14
beep to ground (14 = OE#, tied low on the console). Pins 1, 32, 33 and 44
beep to neither rail; pins 1 and 44 read about 480 ohms to ground, the usual
signature of a line into the epoxy chip. So 32 and 33 are extra address
lines, and WE# (44) is driven by the console's chip, so saving to flash
should work. Pin 1 is RESET# or A20: `flash.py probe` decides.

## 3. Lift the carrier

Plenty of flux along one edge, then drag a fat tip with solder wick along the
22 castellated pads until they are clean. Same on the other edge. Lift gently
with a plastic spudger, never pry against a pad. Don't heat the carrier's
middle (the BGA chip is under it).

Then solder it onto the SOP-44 → DIP-44 adapter (pin 1 to pin 1), or solder
short wires to its pads.

## 4. Wire the breadboard

Everything is off USB while wiring.

### The 595 chain

74HC595 pins (notch up, pin 1 top-left): QB 1, QC 2, QD 3, QE 4, QF 5,
QG 6, QH 7, GND 8, QH' 9, SRCLR 10, SRCLK 11, RCLK 12, OE 13, SER 14,
QA 15, VCC 16.

On **all five**: 16 → flash rail (step 1), 8 → GND, 10 → flash rail, a 100 nF
from 16 to 8. All the 11s together → ESP **GPIO5**. All the 12s together →
ESP **GPIO12**.

| Chip | Pin 14 (SER) from | Pin 9 (QH') to | Pin 13 (OE) |
|---|---|---|---|
| U1 (A0–A7) | ESP **GPIO2** | U2 pin 14 | GND |
| U2 (A8–A15) | U1 pin 9 | U3 pin 14 | GND |
| U3 (A16–A22) | U2 pin 9 | U4 pin 14 | GND |
| U4 (D0–D7) | U3 pin 9 | U5 pin 14 | ESP **GPIO15** + 10 kΩ to 3V3 |
| U5 (D8–D15) | U4 pin 9 | nothing | same as U4 |

### The carrier (SOP-44 pin → where it goes)

| Pin | Signal | Goes to | | Pin | Signal | Goes to |
|---|---|---|---|---|---|---|
| 1 | A20 (or RESET#) | U3 QE | | 23 | VCC | flash rail + 100 nF to GND |
| 2 | A18 | U3 QC | | 24 | Q4 | GPIO21 and U4 QE |
| 3 | A17 | U3 QB | | 25 | Q12 | GPIO34 and U5 QE |
| 4 | A7 | U1 QH | | 26 | Q5 | GPIO22 and U4 QF |
| 5 | A6 | U1 QG | | 27 | Q13 | GPIO35 and U5 QF |
| 6 | A5 | U1 QF | | 28 | Q6 | GPIO23 and U4 QG |
| 7 | A4 | U1 QE | | 29 | Q14 | GPIO36 (VP) and U5 QG |
| 8 | A3 | U1 QD | | 30 | Q7 | GPIO25 and U4 QH |
| 9 | A2 | U1 QC | | 31 | Q15 | GPIO39 (VN) and U5 QH |
| 10 | A1 | U1 QB | | 32 | A22 (not ground, confirmed) | U3 QG |
| 11 | A0 | U1 QA | | 33 | A21 (or BYTE#) | U3 QF |
| 12 | CE# | GPIO4 + 10 kΩ to 3V3 | | 34 | A16 | U3 QA |
| 13 | GND | GND (confirmed Dec 13) | | 35 | A15 | U2 QH |
| 14 | OE# | GPIO16 + 10 kΩ to 3V3 | | 36 | A14 | U2 QG |
| 15 | Q0 | GPIO13 and U4 QA | | 37 | A13 | U2 QF |
| 16 | Q8 | GPIO26 and U5 QA | | 38 | A12 | U2 QE |
| 17 | Q1 | GPIO14 and U4 QB | | 39 | A11 | U2 QD |
| 18 | Q9 | GPIO27 and U5 QB | | 40 | A10 | U2 QC |
| 19 | Q2 | GPIO18 and U4 QC | | 41 | A9 | U2 QB |
| 20 | Q10 | GPIO32 and U5 QC | | 42 | A8 | U2 QA |
| 21 | Q3 | GPIO19 and U4 QD | | 43 | A19 | U3 QD |
| 22 | Q11 | GPIO33 and U5 QD | | 44 | WE# | GPIO17 + 10 kΩ to 3V3 |

Ground: ESP GND, the flash rail's ground and all 595 GNDs together. U3 QH is
spare. GPIO1/3 (TX/RX) stay free for USB.

Data line Qn goes to the ESP pin listed **and** to its 595 output: the 595
drives it when writing, the ESP reads it when reading (the sketch keeps the
two from ever fighting).

## 5. Load the sketch

Arduino IDE → Boards Manager → install **esp32** by Espressif. Board
**ESP32 Dev Module**. Open `flash_programmer/flash_programmer.ino`, Upload.
(Builds clean on esp32 core 4.0.0.) Close the Serial Monitor afterwards: `flash.py`
needs the port.

## 6. Wiring check: the ID

```
python3 flash.py id
```

Expect `ID 00EC ...` and "wiring OK". Anything else: stop, check power,
CE#/OE#/WE#, the data lines and the first few address lines. Nothing is
written by this command, so try as often as you like.

Then:

```
python3 flash.py probe
```

and send Claude the three lines. They show whether pins 1, 33 and 13/32 are
address lines. If one reads flat when low (`0 vary`), it is a real RESET#:
then every later command gets `--hold 0x100000` (pin 1), `0x200000` (pin 33)
or `0x400000` (pin 13/32) so the chip stays out of reset.

## 7. Back up the original (do not skip)

```
python3 flash.py dump original-1.bin
python3 flash.py dump original-2.bin
python3 flash.py compare original-1.bin original-2.bin
```

About 3 minutes each, 16 MB. They must say **identical**. If not, a wire is
loose: fix it and dump again. Then copy `original-1.bin` somewhere safe (iCloud
and a USB stick) and upload it to the project. It's the only copy of this
board's screen setup and menu code, and nobody has published one.

## 8. Make the new image (Claude does this from the dump)

The stock menu and all 300 games get wiped: the new image is **only Chord
Box**, and the console boots straight into it. Chord Box can't go on exactly
as it is (see "Why the ROM needs repacking"), and the dump is still needed
for one thing: the few hundred bytes of start-up code that switch on the
screen and set up the chip. Claude finds that code in the dump, copies it
into Chord Box's own start-up, and builds `go-gamer-chordbox.bin`: Chord Box
where the console looks for its first code, everything else blank (FF).

## 9. Write and verify

```
python3 flash.py write go-gamer-chordbox.bin
python3 flash.py verify go-gamer-chordbox.bin
```

`write` compares the chip with the file in 8 KB pieces and only erases and
writes the pieces that changed. Since this image wipes the stock menu and
games, nearly the whole chip changes: expect a few minutes of erasing, then
a short write (Chord Box itself is only 40 KB).

If anything goes wrong at any point: `python3 flash.py write original-1.bin`
puts the console back exactly as it came.

## 10. Put it back

Unsolder the carrier from the adapter and solder it back on the main board,
pin 1 where it was. Batteries in, power on.

(Worth considering: 1.27 mm headers on the carrier and a socket on the
board, so the next reflash is unplug and plug in. Check the screen clears
it first.)

## Why the ROM needs repacking

`chord-box.nes` is an MMC1 ROM (mapper 1) with 32 KB of program and 8 KB of
graphics. It only uses MMC1 for the battery save RAM at $6000. The Go Gamer
is a VT / OneBus NES-on-a-chip. Those chips only understand MMC3-style
registers: a write to $8000–$FFFF goes to the chip's own bank registers
([nesdev: VT02+ MMC3 registers](https://www.nesdev.org/wiki/VT02%2B_MMC3_Compatibility_Registers),
[VT03](https://nesdev.org/wiki/VT03)). So:

1. **The MMC1 setup writes must go.** In a Go Gamer build they would scramble
   the banking. A Go Gamer build drops them and runs as a plain 32 KB + 8 KB
   (NROM-style) game.
2. **RAM at $6000 may not exist.** On these chips it's optional. Chord Box
   keeps its saves there and uses $7000–$71FF as scratch for the screen. If
   the dump shows no RAM there (or the K5L's built-in 8 MB of RAM isn't
   mapped there), the Go Gamer build moves the scratch into the NES's own
   2 KB and keeps what you make only until power-off.
3. **No battery anyway.** Even with RAM at $6000, the Go Gamer has no backup
   battery, so things made in the builders won't survive switching it off.
4. **The console has to start it with no menu.** The stock menu gets
   wiped, so Chord Box has to sit where the chip looks for its first code
   after power-on and do the chip's own setup itself: the screen start-up,
   the bank registers, and any opcode scrambling the stock code uses. Those
   come from the dump (it's why the dump matters even though nothing else
   from it is kept). Until that's done the screen may stay dark, and the
   original backup puts it right.

## Protocol (for the next session)

Serial 921600. Word addresses, hex. `I` id, `P` probe, `H mask` hold bits,
`R a n` raw read (≤ 0x1000 words, LE, then CRC32), `C a n` CRC32,
`B a n` blank check, `E a` sector erase, `W a n` then data + CRC32 (FFFF
words skipped), `Z` read mode. The 595 chain shifts 40 bits per bus cycle:
D15..D0, spare, A22..A0. `flash.py write` was tested against a simulated chip
(mixed 4K/32K-word sectors): only changed chunks are erased, neighbours in the
same sector are restored, and the full verify passes.
