# Go Gamer Chord Box (NES ROM)

A d-pad chord instrument for the NES sound chip. It's a plain mapper-0 `.nes`
ROM, so it runs in any NES emulator today. The same program is what would go
onto the Go Gamer's own flash chip later (see `../README.md`, Path A).

## Play it

Open `chords.nes` in [Mesen](https://www.mesen.ca/) (or any NES emulator,
including phone apps with a Bluetooth controller).

| Button | Does |
|---|---|
| D-pad, 8 ways | Chord on that scale degree: Up **I**, Up-Right **ii**, Right **iii**, Down-Right **IV**, Down **V**, Down-Left **vi**, Left **vii°**, Up-Left **I** an octave up |
| Hold **A** | Flip major ↔ minor (borrowed chords) |
| Hold **B** | Add the 7th |
| Hold **A+B** | sus4 |
| Tap **Start** | Next key around the circle of fifths |
| Start + Up/Down | Octave |
| Start + Left/Right | Mode: major, minor, dorian, mixolydian, harmonic minor |
| Tap **Select** | Play style: block, strum, arpeggio, oom-pah (Select stands in for the Go Gamer's Reset button) |
| Select + Up/Down | Tempo (75–225 BPM) |
| Select + Left/Right | Sound: square, pulse, thin, pluck, bell |

The screen shows the chord name, its Roman numeral, and a keyboard with the
chord tones lit.

## Sound

Two pulse channels and the triangle. The triangle always plays the root as a
bass note. The pulses play the 3rd and the 5th (or the 7th when B is held,
a "shell" voicing), voice-led so each pulse moves to the nearest note of the
next chord. Arpeggio mode runs one pulse through the chord with the other as
a half-volume echo.

## Build

Needs [cc65](https://cc65.github.io/) (`ca65`/`ld65`) and Python 3.

    make            # -> build/chords.nes

`tools/gen.py` makes the graphics (public-domain font8x8, 2x big font,
keyboard tiles) and the note-period table.

## Test

`test/run.js` plays a scripted performance headless through
[jsnes](https://github.com/bfirsh/jsnes) 1.x and writes screenshots and a
WAV:

    npm install jsnes@1 pngjs   # somewhere, then:
    NODE_PATH=<that>/node_modules node test/run.js build/chords.nes out/
