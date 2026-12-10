// Headless test: plays a scripted performance through jsnes, saves
// screenshots and a WAV of the audio.
// Usage: NODE_PATH=<dir with jsnes,pngjs> node test/run.js build/chord-box.nes out_dir
const fs = require("fs");
const path = require("path");
const jsnes = require("jsnes");
const { PNG } = require("pngjs");

const [romPath, outDir] = process.argv.slice(2);
fs.mkdirSync(outDir, { recursive: true });

let frameBuf = null;
const samples = [];
const nes = new jsnes.NES({
  sampleRate: 44100,
  onFrame: (b) => { frameBuf = b.slice(); },
  onAudioSample: (l, r) => { samples.push(l); },
});
nes.loadROM(fs.readFileSync(romPath).toString("binary"));

const C = jsnes.Controller;
const BTN = { A: C.BUTTON_A, B: C.BUTTON_B, SEL: C.BUTTON_SELECT, START: C.BUTTON_START,
  U: C.BUTTON_UP, D: C.BUTTON_DOWN, L: C.BUTTON_LEFT, R: C.BUTTON_RIGHT };
const DIRS = { I: ["U"], ii: ["U", "R"], iii: ["R"], IV: ["D", "R"], V: ["D"],
  vi: ["D", "L"], vii: ["L"], "I8": ["U", "L"] };

function run(n) { for (let i = 0; i < n; i++) nes.frame(); }
function hold(btns) { btns.forEach((b) => nes.buttonDown(1, BTN[b])); }
function release(btns) { btns.forEach((b) => nes.buttonUp(1, BTN[b])); }
function tap(btns, n = 4) { hold(btns); run(n); release(btns); run(4); }
function chord(deg, frames, mods = []) {
  hold(mods); run(1); hold(DIRS[deg]); run(frames); release(DIRS[deg]); release(mods); run(3);
}
function shot(name) {
  const png = new PNG({ width: 256, height: 240 });
  for (let i = 0; i < 256 * 240; i++) {
    const v = frameBuf[i];
    png.data[i * 4] = v & 0xff;
    png.data[i * 4 + 1] = (v >> 8) & 0xff;
    png.data[i * 4 + 2] = (v >> 16) & 0xff;
    png.data[i * 4 + 3] = 255;
  }
  fs.writeFileSync(path.join(outDir, name + ".png"), PNG.sync.write(png));
}
function holdShot(deg, mods, name) {
  hold(mods); run(1); hold(DIRS[deg]); run(20); shot(name);
  release(DIRS[deg]); release(mods); run(10);
}

run(30);
shot("00_menu");
tap(["A"]); run(10);    // boot menu: Chord Box
shot("00_boot");
holdShot("V", [], "01_G");
holdShot("vii", [], "02_Bdim");
holdShot("iii", [], "03_Em");

samples.length = 0;
const BEAT = 30;
// settings menu: Start opens it, d-pad up/down picks a line, left/right
// changes it, Start closes it
let sel = 0;
const ITEMS = 11;  // sound, arp, xfade, drum, drum speed, tempo, key, chords, garden, song, bass
function menu(changes, shotName) {
  tap(["START"]);
  for (const [line, steps] of changes) {
    while (sel !== line) { const down = ((line - sel + ITEMS) % ITEMS) <= ITEMS / 2;
      tap([down ? "D" : "U"]); sel = (sel + (down ? 1 : ITEMS - 1)) % ITEMS; }
    for (let i = 0; i < Math.abs(steps); i++) tap([steps > 0 ? "R" : "L"]);
  }
  run(8);
  if (shotName) shot(shotName);
  tap(["START"]); run(2);
}
// legato: chords back to back with no gap, `mods` held throughout
function legato(degs, frames, mods) {
  hold(mods); run(1);
  for (const d of degs) { hold(DIRS[d]); run(frames); release(DIRS[d]); }
  run(2); release(mods); run(3);
}
// 1: default (soft sound, up arp)
for (const d of ["I", "V", "vi", "IV"]) chord(d, BEAT * 2);
// 2: hold A over the arp: tap chords; the old chord's arp fades out as the
// new one's fades in (4 beats each)
hold(["A"]); run(1);
for (const d of ["I", "vi", "IV", "V", "I"]) { tap(DIRS[d], 8); run(BEAT * 5); }
shot("15_arp_xfade");
release(["A"]); run(BEAT * 3);
// 4: ambient: arp off, strings, hold A and tap chords; they blend into each other
menu([[0, 4], [1, -1]], "04_menu");
hold(["A"]); run(1);
for (const d of ["I", "vi", "iii", "IV", "I8", "V", "I"]) { tap(DIRS[d], 8); run(BEAT * 4); }
shot("13_ambient");
release(["A"]); run(BEAT * 5);
// and on dream, with a 16-beat crossfade (8.6 s at 112 BPM)
menu([[0, 7], [2, 4]], "14_xfade16");
hold(["A"]); run(1);
for (const d of ["vi", "IV", "I"]) { tap(DIRS[d], 8); run(60 * 9); }
release(["A"]); run(BEAT * 5);
menu([[0, -7], [2, -4]]);
// 5: drums on, back to the up arp, a quick tour of the other sounds with glide + layer
menu([[1, 1], [3, 1]]);
let cur = 4;
for (const sn of [1, 2, 3, 5, 6, 7, 8, 9, 10, 11]) {
  menu([[0, sn - cur]]); cur = sn;
  chord("vi", BEAT * 2, sn % 2 ? [] : ["A"]);
}
// 6: loop on chorus, up-down; then jam the layer and glide over it
menu([[0, 5 - cur], [1, 2], [3, 1]]);
shot("05b_drums");
tap(["SEL"]);                // arm
shot("06_armed");
for (const d of ["vi", "IV", "I", "V"]) chord(d, BEAT * 2 - 7);
tap(["SEL"]);                // end recording -> plays
run(BEAT * 4);
shot("07_loop_play");
hold(["A"]); run(BEAT * 8); release(["A"]);
menu([[6, 14]]);             // key of G, loop keeps playing
run(BEAT * 8);
shot("08_loop_transposed");
tap(["SEL"]);                // stop
run(30);
shot("09_loop_stopped");
tap(["SEL"], 50);            // hold Select: clear
run(10);
shot("10_loop_cleared");

// 7: every drum style, two bars each, on the up arp
menu([[1, 1 - 3], [0, 0 - 5], [3, 1 - 2]]);   // arp up, sound soft, drums rock
const DRUMS = ["ROCK", "FUNK", "BOOM BAP", "HOUSE", "DISCO", "HALF-TIME", "BREAK",
  "LATIN", "TRAP", "BALLAD", "SHUFFLE", "REGGAETON", "PLENA", "BOMBA"];
for (let i = 0; i < DRUMS.length; i++) {
  if (i) menu([[3, 1]], i === DRUMS.length - 1 ? "16_drums" : null);
  for (const d of ["I", "vi"]) chord(d, BEAT * 4 - 4);
}
menu([[3, 1]]);              // back to off

// 8: chord groups - the main progression runs clockwise Up, Right, Down, Left
const DIRS4 = ["I", "iii", "V", "vii"];      // Up, Right, Down, Left in DIRS
function groupDemo(steps, drum, shotName) {
  menu([[7, steps], [3, drum]], shotName);
  for (const d of DIRS4) chord(d, BEAT * 4 - 4);
}
groupDemo(1, 1, null);                        // POP, rock beat
shot("17_pop");
groupDemo(1, 4, null);                        // FOLK, ballad... (rock -> ballad is +9; keep simple)
groupDemo(1, -4, "18_menu_rock");             // ROCK, back to rock beat
groupDemo(3, 11, null);                       // REGGAETON, reggaeton beat
shot("19_reggaeton");
menu([[7, -6], [3, -12]]);                    // back to the scale, drums off

// 9: a loop recorded while holding A: playback keeps the crossfades
menu([[0, -1], [1, -1], [3, 12], [7, 6]]);   // dream, arp off, reggaeton beat, REGGAETON chords
tap(["SEL"]);
hold(["A"]); run(1);
for (const d of ["I", "iii", "V", "vii"]) { tap(DIRS[d], 6); run(BEAT * 4 - 14); }
tap(["SEL"]);                // stop recording -> plays
release(["A"]);
run(BEAT * 16 * 2);          // two times round, still crossfading
shot("20_fade_loop");
tap(["SEL"]); run(30);       // stop
tap(["SEL"], 50); run(10);   // hold: clear
menu([[3, -12], [7, -6]]);

// 10: B over a running chord loop: tap B = drums off / on, hold B = the
// d-pad cross: Up fill, Down drop / back, Left / Right drum speed
menu([[1, 1], [3, 1]]);      // up arp, rock
tap(["SEL"]);
for (const d of ["vi", "IV", "I", "V"]) chord(d, BEAT * 4 - 4);
tap(["SEL"]);                // loop plays
run(BEAT * 8);
tap(["B"], 4); run(BEAT * 8);   // tap B: drums off
tap(["B"], 4); run(BEAT * 4);   // tap B: back in, on the bar
hold(["B"]); run(20);
shot("21_drum_mode");
const pad = (d, n = BEAT * 8) => { hold(DIRS[d]); run(6); release(DIRS[d]); run(n); };
pad("I", BEAT * 4);          // up: fill
pad("V");                    // down: drop
shot("22_drop");
pad("I", BEAT * 8);          // up while dropped: fill, and the drums come back
pad("iii", BEAT * 16);       // right: double speed
shot("23_drum_speed");
pad("vii", BEAT * 4);        // left: back to the same speed
pad("vii", BEAT * 16);       // left: half speed
pad("iii", BEAT * 2);        // right: same
pad("V", BEAT * 4);          // down: drop
pad("V", BEAT * 4);          // down: back
release(["B"]); run(BEAT * 4);
shot("24_after_drums");
// 11: drum speed from the settings menu too
menu([[4, 1], [3, 8]], "25_menu_speed");     // double, trap
run(BEAT * 16);
menu([[4, -1], [3, -8]]);    // same speed, rock
run(BEAT * 8);
// 12: any tempo, 40-240 BPM in 1s: the loop, arp and drums all follow
menu([[5, -32]], "26_tempo_80");             // 80 BPM
run(60 * 8);
menu([[5, 80]], "27_tempo_160");             // 160 BPM
run(60 * 6);
menu([[5, -48], [3, -1]]);   // back to 112, drums off
tap(["SEL"]); run(20); tap(["SEL"], 50);

// WAV (mono 16-bit)
const n = samples.length;
const buf = Buffer.alloc(44 + n * 2);
buf.write("RIFF", 0); buf.writeUInt32LE(36 + n * 2, 4); buf.write("WAVE", 8);
buf.write("fmt ", 12); buf.writeUInt32LE(16, 16); buf.writeUInt16LE(1, 20);
buf.writeUInt16LE(1, 22); buf.writeUInt32LE(44100, 24); buf.writeUInt32LE(88200, 28);
buf.writeUInt16LE(2, 32); buf.writeUInt16LE(16, 34); buf.write("data", 36);
buf.writeUInt32LE(n * 2, 40);
let peak = 0;
for (let i = 0; i < n; i++) peak = Math.max(peak, Math.abs(samples[i]));
for (let i = 0; i < n; i++) {
  const v = Math.max(-1, Math.min(1, samples[i] / (peak || 1) * 0.9));
  buf.writeInt16LE(Math.round(v * 32767), 44 + i * 2);
}
fs.writeFileSync(path.join(outDir, "demo.wav"), buf);
console.log(`samples ${n} (${(n / 44100).toFixed(1)} s), peak ${peak.toFixed(3)}`);
