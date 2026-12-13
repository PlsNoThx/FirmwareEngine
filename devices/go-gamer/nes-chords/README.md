# Chord Box (NES ROM)

A d-pad chord instrument for the NES sound chip. It's an MMC1 (mapper 1) `.nes`
ROM with battery save RAM, so it runs in any NES emulator or flash cart. It started as firmware for
the My Arcade Go Gamer handheld (an NES-on-a-chip), and the same program can
go onto its flash chip later (see `../README.md`, Path A).

The name on screen is set in one place: `.define TITLE` in `src/chords.s`.

## Apps

The ROM boots into a menu. Every app has a settings page (Start) with
**EXIT** at the bottom, which comes back to the menu; Reset does too.

- **Chord Box**, the instrument below. EXIT is the last line of its settings.
- **Arpeggiator builder**: draw your own arpeggios on a 6 x 16 grid (rows are chord
  tones: root, 3rd, 5th and the same an octave up), 1-16 steps.
  They appear in Chord Box under ARP and follow whatever chord you play.
- **Drum builder**: draw beats on a 6 x 16 grid (kick, snare, clap, hat,
  open hat, rim). Chord Box: DRUM.
- **Bass builder**: a 6 x 16 grid of bass notes (root, 3rd, 5th, octave and
  passing tones) that follow the chord. Chord Box: BASS.
- **Song builder**: an 8-row chord chart (I..vii and I up), one column per bar,
  1-16 bars. Chord Box SONG plays it on its own; any d-pad chord you press
  wins over the song while you hold it.
- **Sound designer**: shape, volume, sustain, decay and effects (vibrato,
  pulse sweep, chorus, blip, laser, tremolo, swell). Chord Box: SOUND.
- **Metronome + tone**: a list like a settings page: tempo, beats per bar,
  click, a held reference tone for tuning, and EXIT. Start turns the tone on/off.
- **Garden**: a silent toy. Each button grows something somewhere along the
  ground: Up a tree (round, big or pine), Down a bush, Left grass and ferns,
  Right mushrooms, A flowers, B a sunflower. When the ground is full the
  oldest plant fades to make room. Settings: CLEAR, EXIT. The same plants
  grow in Chord Box as you play (see "The garden").

Each builder and the sound designer keeps **16** of what it makes, and each
can be **named** (up to 10 letters). The tempo is shared by every app.

Builder controls (Arpeggiator, Drum, Bass and Song builders), the same in
each: the d-pad moves around the grid and A turns a note or hit on/off.
**Hold B** and a small d-pad appears under the grid: left/right = fewer /
more steps (bars, for songs), up/down = faster / slower (1/4 .. 1/32 for arps
and bass lines; half / same / double for beats; the tempo for songs).
**Select** plays / stops. **Start** opens the settings page: play, which one
(1-16), steps, speed, tempo, name, exit. B + Start names it straight away.
Steps and speed are saved with each one, so Chord Box plays it the same way
(a beat brings its speed into DRUM SPEED when you pick it).
Sound designer: up/down picks a line, left/right changes it, A plays a chord,
Select plays the arp, Start opens its settings (which sound, name, exit).
Metronome: Select (or Start) turns the tone on/off.
On the Go Gamer there is no Select button; the plan is to wire Reset to it.

Naming: left/right moves, up/down picks the letter, A goes to the next
letter, B puts a space, Start is done.

Everything you make is kept in battery save RAM (the ROM is MMC1 with
8 KB of save RAM at $6000), so it is still there next time, and every app
reads the same save. The save starts with the tag `CBX5`; the 16-slot data
starts at $6200 (a `CBX4` save just gains steps and speeds). An older `CBX3` or `CBX2` save (4 slots, at $6004) is read
once into slots 1-4, names and all; anything else gets the starter patterns.
$7000-$71FF of the same chip is scratch memory (screen row buffers), cleared
at reset.

## Play it

Open `chord-box.nes` in [Mesen](https://www.mesen.ca/) (or any NES emulator,
including phone apps with a Bluetooth controller).

Each button does one thing.

| Button | Does |
|---|---|
| D-pad, 8 ways | Chord on that scale degree: Up **I**, Up-Right **ii**, Right **iii**, Down-Right **IV**, Down **V**, Down-Left **vi**, Left **vii°**, Up-Left **I** an octave up |
| Hold **A** | **Hold + crossfade**, the ambient mode: the chord keeps ringing after you let go of the d-pad. Press a new chord and it crossfades in: pulse 2 fades out of the old chord and back in on the new one, then pulse 1 does the same, so old and new overlap and nothing slides in pitch. Let go of A and it fades away. Works over a playing loop too. (Under an arp the chord just changes and keeps ringing) |
| Tap **B** | **Drums on / off.** They come back in on the right step of the bar, so a playing loop stays in time. Turning them back on brings back the last style (rock the first time) |
| Hold **B** | **Drum mode**: the screen shows a d-pad cross and the d-pad drives the drums. Up = fill to the end of the bar (if the drums are dropped, the fill brings them back), Down = drop the kick and snare out / bring them back, Left / Right = drum speed slower / faster (x1/2, x1, x2, shown in the middle). The style is picked in the settings. Made for jamming over a running chord loop |
| **Start** | Open / close the **settings**: d-pad up/down picks a line, left/right changes it |
| **Select** | **Loop**, acting the moment you press it: press to record (REC shows), play your chords, press to play it back. Then press to stop, press to play again. **Hold** to clear |

The d-pad plays plain triads of the key; A and B no longer change the chord.

Settings, in order: **sound** (12 chip sounds, below), **arp** (off, up,
down, up-down, random, octaves, gate), **xfade (A)** length in beats,
locked to the tempo (1/2, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32; 4 by default,
so at 112 BPM 4 beats is 2.1 s and 32 beats is 17 s), **drum** (14 styles, below),
**drum speed** (half, same, double: the drums run at half or twice the
chords' speed, still locked to the same bars, so a loop recorded at one
drum speed keeps time at another),
**tempo** (40–240 BPM in steps of 1; hold left/right to sweep. It is the master: chords, arp, drums, a recorded loop and the crossfade all follow it, even mid-loop) and **key** (C major, C minor, D♭ major, ... B
minor), **chords** (the d-pad chord group, below), **garden** (on/off, below). Clearing the loop is a
long press on Select.

**Chord groups.** CHORDS sets what the 8 d-pad directions play, in the
current key. In each group the main progression runs clockwise Up, Right,
Down, Left; the diagonals are the useful extras.

| Group | Up / Right / Down / Left | Diagonals (UR, DR, DL, UL) |
|---|---|---|
| SCALE | the key's own chords, as at the top | |
| POP | I, V, vi, IV | ii, iii, bVII, Imaj7 |
| FOLK | I, IV, V, vi | ii, Vsus4, iii, Isus4 |
| ROCK | I5, IV5, V5, bVII5 (power chords) | bIII5, vi, bVI5, I |
| DOO-WOP | I, vi, IV, V | ii, iii, V7, I7 |
| BLUES | I7, IV7, V7, bVII7 | #iv dim7, ii7, bIII, I |
| REGGAETON | i, VI, III, VII | iv, v, V7, i7 |
| SAD | i, iv, VI, V | III, bVII, ii half-dim, i7 |
| JAZZ | Imaj7, ii7, V7, vi7 | iii7, IVmaj7, VI7, #iv half-dim |
| LO-FI | Imaj7, IVmaj7, vi7, iii7 | ii7, V7, bVIImaj7, bIIImaj7 |

Groups are built on the key's root; major/minor in KEY only changes SCALE.


The NES has two pulse voices. Under an arp, pulse 1 plays the arp and
pulse 2 is its echo (or, mid crossfade, the new chord's arp). With the arp
off both pulses play the chord.

**On the real Go Gamer** there is no Select: the nearest button is Reset,
and we don't yet know if the game can read it or if it hard-resets the
chip. If it can't be read, the loop moves to a combo (hold B, press Start).

**Looping:** loops snap to the tempo grid. With drums on, recording starts
on a beat (the one you just passed, or the next one if you pressed more
than half a beat after it; the drums never stop), and the second press
rounds the length to whole bars. With drums off, recording starts with
your first chord and the length rounds to whole beats. Chord changes are
snapped to the nearest 16th note, so a slightly early or late press lands
in time. Playback carries straight on from the second press with no stop
or jump. The loop records
chord changes (which degree, and whether A was held), not audio, so key,
sound, arp and chord-group changes apply to a playing loop. A loop recorded
while holding A keeps its crossfades and its slow fade-out when it plays
back. Play the d-pad over a running loop to jam: your chord takes over,
and the loop comes back when you let go. Up to 128 chord changes.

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

Fourteen styles: rock, funk, boom bap (swung), house, disco, half-time,
break, latin, trap, ballad, shuffle (swung), and three from Puerto Rico:
reggaeton (the dembow), plena (the panderos: steady low hits, off-beat
slaps) and bomba (sicá: the barril's 3-3-2 under the cuá sticks). Swung styles stretch the
on-beat 16ths and shorten the off-beat ones, and the arp swings with them.

The kick and the body of the snare are samples on the NES sample (DPCM)
channel, made by `tools/drums.py`: a driven 808-style kick with a fast
pitch dive and a click, a two-tone snare head with low noise, and a
combined hit for when both land together. The noise channel adds the
bright part: the snare's crack, closed / soft / open hats, a ghost snare
or rim, and a three-hit clap. It is one voice, so each step plays the
loudest thing in it (clap, snare, ghost, open, hat, soft hat).

With drums on, the loop locks to them: recording starts the beat on your
first chord, the loop length snaps to the nearest 16th step when you end
it, and the pattern restarts on beat 1 every time the loop comes round.
The beat keeps running when the loop stops; set it to off in the settings
to silence it.

## Sound

Two pulse channels and the triangle. The triangle always plays the root as a
bass note. With the arp off the pulses play the 3rd and the 5th (or the 7th
when B is held, a "shell" voicing), voice-led so each pulse moves to the
nearest note of the next chord.

The 12 sounds shape the two pulses:

| Sound | What it is |
|---|---|
| SOFT | 50% square, gentle decay |
| BRIGHT | 25% pulse, the classic NES lead |
| NASAL | 12.5% pulse, thin and reedy |
| PLUCK | 25% pulse, decays to nothing |
| STRINGS | fades in slowly, with vibrato (best with the arp off) |
| CHORUS | both pulses on the arp note, one a few cents flat |
| SWEEP | pulse width sweeps 12.5 → 25 → 50% (PWM) |
| VIBRATO | 50% square, vibrato fades in after the attack |
| BLIP | starts an octave up for 3 frames, the chiptune "hard attack" |
| LASER | pitch dives 2 octaves into each note |
| WOBBLE | tremolo |
| DREAM | sweep + vibrato + chorus, slow decay |

## Build

Needs [cc65](https://cc65.github.io/) (`ca65`/`ld65`) and Python 3.

    make            # -> build/chord-box.nes

`tools/drums.py` makes the drum samples. `tools/gen.py` makes the graphics (public-domain font8x8, 2x big font,
keyboard tiles) and the note-period table.

## Test

`test/run.js` plays a scripted performance headless through
[jsnes](https://github.com/bfirsh/jsnes) 1.x and writes screenshots and a
WAV:

    npm install jsnes@1 pngjs   # somewhere, then:
    NODE_PATH=<that>/node_modules node test/run.js build/chord-box.nes out/

## The garden

The Garden app's plants grow along the ground above the keys as you play.
Each new chord plants one, and the d-pad picks what, the same way as in the
Garden app: Up a tree (round or pine), Down a bush, Left grass and ferns,
Right a mushroom, Up-Right and Down-Left flowers, Down-Right and Up-Left a
sunflower. Loops and songs plant too, as their chords change. When the
ground is full the oldest plant fades to make room. Flowers and mushroom
caps take the key's colour and brighten on every beat; stems are lighter in
major and deeper in minor. Stop playing for 4 seconds and the garden fades
away a plant at a time, ready to regrow. GARDEN in the settings turns it off
(and clears it).

The garden is 7 rows high, so the Garden app's big tree is swapped for the
round one. It uses the Garden app's own code (`gd_plant`, `gd_tick` in
`apps.s`) on a lower ground line, with Chord Box's colours: palette 1 (white,
stem green, key colour) for flowers and mushrooms, palettes 2 and 3 (bark,
green, dark green or yellow) for trees, bushes, grass and sunflowers. The
plant tiles are in both pattern tables now, in the room freed by sharing
repeated quarters of the big chord letters.

## Credits and licence

Everything in the ROM is original: the code, the sound patches, the drum
patterns and the kick/snare samples (synthesised by `tools/drums.py`). The
only outside piece is the 8x8 text font, font8x8 by Daniel Hepper, based on
the IBM VGA fonts, which is public domain (github.com/dhepper/font8x8).
No song data from anyone else is in the ROM.
