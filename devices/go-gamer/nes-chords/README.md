# Go Gamer Chord Box (NES ROM)

A d-pad chord instrument for the NES sound chip. It's a plain mapper-0 `.nes`
ROM, so it runs in any NES emulator today. The same program is what would go
onto the Go Gamer's own flash chip later (see `../README.md`, Path A).

## Play it

Open `chords.nes` in [Mesen](https://www.mesen.ca/) (or any NES emulator,
including phone apps with a Bluetooth controller).

Only the buttons the Go Gamer really has are used: d-pad, A, B and Start.

| Button | Does |
|---|---|
| D-pad, 8 ways | Chord on that scale degree: Up **I**, Up-Right **ii**, Right **iii**, Down-Right **IV**, Down **V**, Down-Left **vi**, Left **vii°**, Up-Left **I** an octave up |
| Hold **A** | Flip major ↔ minor (borrowed chords) |
| Hold **B** | Add the 7th |
| Hold **A+B** | sus4 |
| Tap **Start** | **Loop**: first tap arms it, recording starts on your first chord, tap again to play it back, tap to stop, tap to play again |
| Hold **Start** (¾ s) | Clear the loop |
| Start + Left/Right | Key down/up a fifth (transposes a playing loop too) |
| Start + Up | Octave (2–5, wraps round) |
| Start + Down | Drum pattern: off, rock, disco, half-time, funk |
| Start + A / Start + B | Play style (see below) / sound (square, pulse, thin, pluck, bell) |
| Start + Up-Right / Down-Right | Tempo up/down (75–225 BPM) |
| Start + Up-Left / Down-Left | Mode: major, minor, dorian, mixolydian, harmonic minor |
| Select (emulator only) | Same as a Start tap. It stands in for the Go Gamer's Reset button, in case that can be read |

**Looping:** the loop records chord changes (which degree, and A/B), not
audio, so key, mode, style and sound changes apply to a playing loop. Play
the d-pad over a running loop to jam: your chord takes over, and the loop
comes back when you let go. Up to 128 chord changes per loop; free length
(no quantising), ending exactly where you tap.

The screen shows the chord name, its Roman numeral, and a keyboard with the
chord tones lit.

## Play styles

One plain mode and ten arpeggiators (Start + A steps through them). The
triangle always holds the root in the bass. Arps run in 16th notes at the
tempo, and lock to the drum grid when drums are on.

| Style | What it plays |
|---|---|
| CHORD | The chord held: 3rd + 5th/7th on the pulses, voice-led |
| ARP UP | Root, 3rd, 5th, (7th), octave, repeat |
| ARP DOWN | The same, falling |
| UP-DOWN | Up then down, without repeating the top and bottom notes |
| UP 2 OCT | Up through two octaves |
| RANDOM | A random chord tone each step, never the same twice in a row |
| ALBERTI | Root, 5th, 3rd, 5th (classic piano left hand) |
| PEDAL | Alternates the root with each chord tone going up |
| OCTAVES | Each chord tone, then the same note an octave higher |
| MIRROR | Both pulses arpeggiate at once, one climbing, one falling |
| GATE | The full chord chopped in a 16-step trance-gate rhythm |

In the single-line arps the second pulse echoes the first a step late, at
half volume.

## Drums

Kick and snare are real samples on the NES sample (DPCM) channel, made by
`tools/drums.py` (a pitch-dropping sine kick, a tone + noise snare, and a
combined hit for when both land together). The hi-hats are on the noise
channel. Patterns are 16 steps of 16th notes at the current tempo.

With drums on, the loop locks to them: recording starts the beat on your
first chord, the loop length snaps to the nearest 16th step when you end
it, and the pattern restarts on beat 1 every time the loop comes round.
Drums keep running when the loop stops, and Start + Down back to "off"
silences them.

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
