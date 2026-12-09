# Go Gamer Chord Box (NES ROM)

A d-pad chord instrument for the NES sound chip. It's a plain mapper-0 `.nes`
ROM, so it runs in any NES emulator today. The same program is what would go
onto the Go Gamer's own flash chip later (see `../README.md`, Path A).

## Play it

Open `chords.nes` in [Mesen](https://www.mesen.ca/) (or any NES emulator,
including phone apps with a Bluetooth controller).

It uses only the buttons the Go Gamer really has (d-pad, A, B, Start), and
each one does one thing.

| Button | Does |
|---|---|
| D-pad, 8 ways | Chord on that scale degree: Up **I**, Up-Right **ii**, Right **iii**, Down-Right **IV**, Down **V**, Down-Left **vi**, Left **vii°**, Up-Left **I** an octave up |
| Hold **A** | Flip major ↔ minor |
| Hold **B** | Add the 7th |
| Tap **Start** | **Loop**: arm, record from your first chord, tap to play back, tap to stop, tap to play again |
| Hold **Start** | **Settings** fill the screen: d-pad up/down picks a line, left/right changes it. Let go of Start to play |
| Select (emulator only) | Same as a Start tap (stands in for the Go Gamer's Reset button) |

Settings: **arp** (off, up, down, up-down, random, octaves, gate), **beat**
(off, rock, funk), **tempo** (75–225 BPM), **key** (C to B), **scale**
(major, minor), **sound** (soft, bright, pluck) and **clear loop**.

**Looping:** the loop records chord changes (which degree, and A/B), not
audio, so key, mode, style and sound changes apply to a playing loop. Play
the d-pad over a running loop to jam: your chord takes over, and the loop
comes back when you let go. Up to 128 chord changes per loop; free length
(no quantising), ending exactly where you tap.

The screen shows the chord name, its Roman numeral, and a keyboard with the
chord tones lit.

## Arps

Arps run in 16th notes at the tempo and lock to the beat when it's on. The
triangle always holds the root in the bass.

| Arp | What it plays |
|---|---|
| OFF | The plain chord: 3rd + 5th/7th on the pulses, voice-led |
| UP | Root, 3rd, 5th, (7th), octave, repeat |
| DOWN | The same, falling |
| UP-DOWN | Up then down, without repeating the top and bottom notes |
| RANDOM | A random chord tone each step, never the same twice in a row |
| OCTAVES | Each chord tone, then the same note an octave higher |
| GATE | The full chord chopped in a 16-step trance-gate rhythm |

In the single-line arps the second pulse echoes the first a step late, at
half volume.

## Drums

Two beats, rock and funk. Kick and snare are real samples on the NES sample (DPCM) channel, made by
`tools/drums.py` (a pitch-dropping sine kick, a tone + noise snare, and a
combined hit for when both land together). The hi-hats are on the noise
channel. Patterns are 16 steps of 16th notes at the current tempo.

With drums on, the loop locks to them: recording starts the beat on your
first chord, the loop length snaps to the nearest 16th step when you end
it, and the pattern restarts on beat 1 every time the loop comes round.
The beat keeps running when the loop stops; set it to off in the settings
to silence it.

## Sound

Two pulse channels and the triangle. The triangle always plays the root as a
bass note. In CHORD style the pulses play the 3rd and the 5th (or the 7th
when B is held, a "shell" voicing), voice-led so each pulse moves to the
nearest note of the next chord.

## Build

Needs [cc65](https://cc65.github.io/) (`ca65`/`ld65`) and Python 3.

    make            # -> build/chords.nes

`tools/drums.py` makes the drum samples. `tools/gen.py` makes the graphics (public-domain font8x8, 2x big font,
keyboard tiles) and the note-period table.

## Test

`test/run.js` plays a scripted performance headless through
[jsnes](https://github.com/bfirsh/jsnes) 1.x and writes screenshots and a
WAV:

    npm install jsnes@1 pngjs   # somewhere, then:
    NODE_PATH=<that>/node_modules node test/run.js build/chords.nes out/
