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
holdShot("I", ["A", "B"], "04_Csus4");

samples.length = 0;
const prog = ["I", "V", "vi", "IV"];
const BEAT = 30;
// 1: block triads
for (const d of prog) chord(d, BEAT * 2);
// 2: block with 7ths
for (const d of ["ii", "V", "I", "vi"]) chord(d, BEAT * 2, ["B"]);
// 3: strum (Start+A = next style)
hold(["START"]); run(2); tap(["A"]); release(["START"]); run(4);
for (const d of prog) chord(d, BEAT * 2);
// 4: arpeggio, pluck sound (Start+B x3), with 7ths
hold(["START"]); run(2); tap(["A"]); tap(["B"]); tap(["B"]); tap(["B"]); release(["START"]); run(4);
for (const d of ["ii", "V", "I", "IV"]) chord(d, BEAT * 3, ["B"]);
// 5: back to block + square, record a loop, let it play twice, jam over it
hold(["START"]); run(2); tap(["A"]); tap(["A"]); tap(["B"]); release(["START"]); run(4);
hold(["START"]); run(2); tap(["D"]); release(["START"]); run(4);   // drums: ROCK
run(BEAT * 4);
shot("05b_drums");
tap(["START"]);              // arm
shot("06_armed");
for (const d of ["vi", "IV", "I", "V"]) chord(d, BEAT * 2 - 7);
tap(["START"]);              // end recording -> plays
run(BEAT * 4);
shot("07_loop_play");
run(BEAT * 4);
// jam: hold iii with B over the loop for a bar
hold(["B"]); run(1); hold(DIRS["iii"]); run(BEAT * 2); release(DIRS["iii"]); release(["B"]);
run(BEAT * 6);
// transpose the loop live: Start+Right (key of G)
hold(["START"]); run(2); tap(["R"]); release(["START"]); run(4);
run(BEAT * 8);
shot("08_loop_transposed");
hold(["START"]); run(2); tap(["D"]); tap(["D"]); tap(["D"]); release(["START"]); run(4);   // drums: FUNK
run(BEAT * 8);
tap(["START"]);              // stop
run(30);
shot("09_loop_stopped");
hold(["START"]); run(60); release(["START"]); run(4);   // hold = clear
shot("10_loop_cleared");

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
