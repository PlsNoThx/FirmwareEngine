// Headless test: plays a scripted performance through jsnes, saves
// screenshots and a WAV of the audio.
// Usage: NODE_PATH=<dir with jsnes,pngjs> node test/run.js build/chords.nes out_dir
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
shot("00_boot");
holdShot("V", ["B"], "01_G7");
holdShot("vii", ["B"], "02_Bm7b5");
holdShot("iii", ["A"], "03_E_flip");

samples.length = 0;
const BEAT = 30;
// settings menu: Start opens it, d-pad up/down picks a line, left/right
// changes it, Start closes it
let sel = 0;
const ITEMS = 6;   // sound, arp, drum, tempo, key, clear loop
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
// 1: default (soft sound, up arp), no drums
for (const d of ["I", "V", "vi", "IV"]) chord(d, BEAT * 2);
// 2: drums on (rock)
menu([[2, 1]]);
// 3: tour of the sounds over the up arp
const SOUNDS = ["BRIGHT", "NASAL", "PLUCK", "ORGAN", "CHORUS", "SWEEP", "VIBRATO",
  "BLIP", "LASER", "WOBBLE", "DREAM"];
for (let i = 0; i < SOUNDS.length; i++) {
  menu([[0, 1]], i === SOUNDS.length - 1 ? "04_menu" : null);
  for (const [d, m] of [["vi", []], ["IV", ["B"]]]) chord(d, BEAT * 2, m);
}
// 4: plain chords (arp off) on dream, vibrato and wobble
menu([[1, -1], [2, -1]]);
for (const [d, m] of [["I", ["B"]], ["vi", ["B"]]]) chord(d, BEAT * 3, m);
menu([[0, -4]]);             // vibrato
for (const [d, m] of [["IV", []], ["V", ["B"]]]) chord(d, BEAT * 3, m);
menu([[0, 3]]);              // wobble
for (const [d, m] of [["ii", ["B"]], ["V", []]]) chord(d, BEAT * 3, m);
// 5: loop with chorus, up-down arp, funk
menu([[0, -5], [1, 3], [2, 2]]);
shot("05b_drums");
tap(["SEL"]);                // arm
shot("06_armed");
for (const d of ["vi", "IV", "I", "V"]) chord(d, BEAT * 2 - 7);
tap(["SEL"]);                // end recording -> plays
run(BEAT * 4);
shot("07_loop_play");
run(BEAT * 4);
hold(["B"]); run(1); hold(DIRS["iii"]); run(BEAT * 2); release(DIRS["iii"]); release(["B"]);
run(BEAT * 6);
menu([[0, 4], [4, 14]]);     // laser sound, key of G, loop keeps playing
run(BEAT * 8);
shot("08_loop_transposed");
tap(["SEL"]);                // stop
run(30);
shot("09_loop_stopped");
tap(["SEL"], 50);            // hold Select: clear
run(10);
shot("10_loop_cleared");
menu([[2, -2]]);             // drums off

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
