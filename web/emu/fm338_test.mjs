// SPDX-License-Identifier: GPL-3.0-only
import assert from "node:assert/strict";
import fs from "node:fs";
import { crc32 } from "node:zlib";
import { restoreSectors, storeSectors } from "./worklet.js";

const wasm = fs.readFileSync(process.argv[2] || "build/fm338/emu/felucca.wasm");
const B = { FX: 0, SCL: 1, ENV: 2, LFO: 3, EDIT: 4, GLO: 5, HOME: 6, SAVE: 7, ARP: 8, SEQ: 9, PLAY: 10, REC: 11, OCTUP: 13 };

async function boot(sectors) {
  const { instance } = await WebAssembly.instantiate(wasm, {});
  const ex = instance.exports;
  ex._initialize();
  ex.web_nor_erase();
  const nor = () => new Uint8Array(ex.memory.buffer, ex.web_nor(), ex.web_nor_size());
  if (sectors) restoreSectors(nor(), sectors);
  ex.web_boot();
  function render(ms) {
    let peak = 0;
    const frames = Math.round(ms * 44.1);
    for (let k = 0; k < frames; k += 128) {
      const n = Math.min(frames - k, 128);
      ex.web_render(n);
      const samples = new Float32Array(ex.memory.buffer, ex.web_out_l(), n);
      for (const x of samples) {
        assert(Number.isFinite(x) && Math.abs(x) <= 1);
        peak = Math.max(peak, Math.abs(x));
      }
    }
    return peak;
  }
  const screen = () => new Uint16Array(ex.memory.buffer, ex.web_screen(), 240 * 240).slice();
  const chord = (...buttons) => { ex.web_buttons(buttons.reduce((bits, b) => bits | (1 << b), 0)); render(25); ex.web_buttons(0); render(25); };
  const tap = (button) => chord(button);
  const step = (key) => { ex.web_keys(1 << key); render(25); ex.web_keys(0); render(25); };
  const turn = (role, delta) => { ex.web_enc(role, delta); render(25); };
  render(800);
  const click = (x, y) => { ex.web_switch(x, y); render(25); };
  return { ex, nor, render, screen, tap, chord, step, turn, click };
}

function seedBass(device) {
  device.tap(B.ARP);
  device.step(0);
  device.turn(1, 3);
  device.step(7);
  device.turn(1, 3);
  device.step(2);
  device.tap(B.HOME);
  device.render(2400); // The keyboard audition and delay tail have decayed.
}

const d = await boot();
const rack = d.screen();
assert(new Set(rack).size > 30, "rack should compose the LCD");
d.tap(B.PLAY);
assert.equal(d.render(500), 0, "a fresh project starts silent");
const liveRack = await boot();
liveRack.click(214, 122); // Disable the delay tail to check key release.
liveRack.ex.web_keys(1);
assert(liveRack.render(350) > 0.003, "Home plays a held 303 note");
liveRack.ex.web_keys(1 | (1 << 12));
assert(liveRack.render(100) > 0.003, "an overlapping key keeps the 303 sounding");
liveRack.ex.web_keys(1);
assert(liveRack.render(100) > 0.003, "releasing the newest note returns to the remaining key");
liveRack.ex.web_keys(0);
liveRack.render(200);
assert(liveRack.render(50) < 0.0001, "releasing all keys closes the gate");
liveRack.turn(1, 2);
liveRack.ex.web_keys(1 << 1);
assert.equal(liveRack.render(30), 0, "a black key does not double a drum voice");
liveRack.ex.web_keys(1);
assert(liveRack.render(30) > 0.003, "Home white keys trigger the selected drum kit");
liveRack.ex.web_keys(0);
liveRack.tap(B.SAVE);
const liveBank = storeSectors(liveRack.nor())[0x97000];
assert.equal(liveBank[256 + 268 + 1], 0, "Home playing does not write 303 steps");
assert.equal(liveBank[256 + 268 + 512], 0, "Home playing does not write drum hits");
d.tap(B.PLAY);
seedBass(d);
d.tap(B.PLAY);
const bassPeak = d.render(500);
assert(bassPeak > 0.003, `the programmed bass pattern sounds (peak ${bassPeak})`);
d.tap(B.PLAY);
d.render(1600);
assert(d.render(250) < 0.001, "stopped output should settle");

d.turn(1, 2);  // ALGORITHM selects TR-808 on Home.
d.tap(B.EDIT);
d.tap(B.ARP);
d.step(0);
const programmed808 = d.screen();
d.turn(0, 1);  // SELECT TR-909
d.turn(4, 1); // K2 enters 909 flam writing.
d.step(0);
assert.notDeepEqual(d.screen(), programmed808);
d.tap(B.SAVE);
assert(d.ex.web_flash_writes_count() >= 2, "SAVE uses device storage");
const restored = await boot(storeSectors(d.nor()));
restored.turn(1, 2);
restored.tap(B.EDIT);
restored.tap(B.ARP);
assert.deepEqual(restored.screen(), programmed808, "TR-808 edit persists across a power cycle");

d.tap(B.SEQ);
assert.notDeepEqual(d.screen(), rack, "SEQ opens Song even from the drum grid");
const modules = [];
d.tap(B.FX);
for (const name of ["mixer", "master", "pcf", "delay", "distortion", "compressor"]) {
  const screen = d.screen();
  for (const other of [rack, ...modules])
    assert.notDeepEqual(screen, other, `${name} must have a distinct screen`);
  modules.push(screen);
  d.turn(1, 1); // ALGORITHM browses FX modules.
  if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.${name}`, Buffer.from(screen.buffer));
}
d.tap(B.FX);
assert.deepEqual(d.screen(), modules[0], "FX always opens the Mixer");
d.step(2); // second white key selects Master
assert.deepEqual(d.screen(), modules[1], "module shortcut selects Master");
d.turn(3, 8);
assert.notDeepEqual(d.screen(), modules[1], "Master's channel level is adjustable");
d.tap(B.HOME);
assert.notDeepEqual(d.screen(), modules[1], "HOME returns to the rack");
const mixer = await boot();
seedBass(mixer);
mixer.tap(B.FX);
const mixerOn = mixer.screen();
mixer.click(17, 18);
const mixerOff = mixer.screen();
assert.notDeepEqual(mixerOff, mixerOn, "clicking the Mixer power switch turns the channel off");
mixer.tap(B.SCL);
assert.deepEqual(mixer.screen(), mixerOn, "SCL toggles the same switch");
mixer.tap(B.HOME);
for (let track = 0; track < 4; track++) mixer.click(187, 39 + 48 * track);
mixer.tap(B.PLAY);
assert(mixer.render(500) < 0.0001, "all four Mixer switches off silence the pattern");
mixer.click(187, 39);
assert(mixer.render(500) > 0.01, "the Acid A switch restores its audio during playback");
mixer.tap(B.FX);
mixer.tap(B.SCL);
mixer.tap(B.PLAY);
mixer.tap(B.SAVE);
const reloadedMixer = await boot(storeSectors(mixer.nor()));
reloadedMixer.tap(B.FX);
assert.deepEqual(reloadedMixer.screen(), mixerOff, "Mixer switch state survives a power cycle");
for (const [key, name] of [[2, "Master"], [4, "PCF"], [6, "Delay"], [7, "Distortion"], [9, "Compressor"]]) {
  reloadedMixer.step(key);
  const prior = reloadedMixer.screen();
  reloadedMixer.tap(B.SCL);
  assert.notDeepEqual(reloadedMixer.screen(), prior, `SCL operates the ${name} switch`);
  reloadedMixer.click(17, 18);
  assert.deepEqual(reloadedMixer.screen(), prior, `${name} switch works directly on the panel`);
}

const link = await boot();
link.tap(B.SEQ);
link.turn(1, 1); // Song row 2.
link.turn(3, 8); // Acid A uses B1 on row 2, and A1 on row 1.
link.turn(0, 1); // Acid B is the filter destination.
link.tap(B.FX);
link.step(4);
link.tap(B.SCL);
link.click(26, 53); // Open the PCF Source strip.
link.click(76, 95); // Pick Acid A.
link.click(26, 53); // Close the picker.
const sourcePatternPixels = (screen) => Array.from({length: 17}, (_, y) =>
  screen.subarray((52 + y) * 240 + 89, (52 + y) * 240 + 111));
const sourceB1 = sourcePatternPixels(link.screen());
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.pcf-routing`, Buffer.from(link.screen().buffer));
link.tap(B.SEQ);
link.turn(1, -1);
link.tap(B.FX);
link.step(4);
assert.notDeepEqual(sourcePatternPixels(link.screen()), sourceB1, "303 B shows the triggering 303 A pattern for the selected song row");

const fx = await boot();
fx.tap(B.FX);
fx.step(4); // Third white key: PCF.
for (let k = 0; k < 4; k++) {
  const before = fx.screen();
  fx.turn(3 + k, 13);
  assert.notDeepEqual(fx.screen(), before, `PCF fader ${k + 1} is live`);
}
const beforeMode = fx.screen();
fx.tap(B.LFO);
assert.notDeepEqual(fx.screen(), beforeMode, "PCF has an options panel");
const options = fx.screen();
fx.turn(5, 1);
assert.notDeepEqual(fx.screen(), options, "PCF options knob 3 switches LP/BP");
fx.turn(3, 5); // PCF pattern.
fx.tap(B.LFO);
fx.tap(B.SCL); // Route the selected track.
const pcfPattern = fx.screen();
fx.tap(B.LFO);
fx.turn(6, 3); // K4 Source: TR-808.
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.pcf-options`, Buffer.from(fx.screen().buffer));
fx.tap(B.LFO);
const pcf808 = fx.screen();
assert.notDeepEqual(pcf808, pcfPattern, "PCF shows the external trigger source on the main panel");
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.pcf-controls`, Buffer.from(pcf808.buffer));
fx.turn(0, 1); // Acid B retains its own source.
fx.tap(B.LFO);
fx.turn(6, 4); // TR-909.
fx.tap(B.LFO);
fx.tap(B.SCL);
const pcf909 = fx.screen();
fx.turn(0, -1);
assert.deepEqual(fx.screen(), pcf808, "each destination has its own trigger source");
fx.tap(B.SAVE);
const savedSidechain = await boot(storeSectors(fx.nor()));
savedSidechain.tap(B.FX);
savedSidechain.step(4);
assert.deepEqual(savedSidechain.screen(), pcf808, "808 source survives a power cycle");
savedSidechain.turn(0, 1);
assert.deepEqual(savedSidechain.screen(), pcf909, "909 source survives a power cycle");
savedSidechain.tap(B.SEQ);
savedSidechain.tap(B.REC);
savedSidechain.tap(B.PLAY);
savedSidechain.tap(B.FX);
savedSidechain.step(4);
savedSidechain.tap(B.LFO);
savedSidechain.turn(6, -1); // Record changing Acid B's trigger from 909 to 808.
savedSidechain.tap(B.PLAY);
savedSidechain.tap(B.SAVE);
const recordedSource = storeSectors(savedSidechain.nor())[0x98000];
assert(recordedSource, "source automation saved to the alternate flash copy");
const sourceRecord = new DataView(recordedSource.buffer, recordedSource.byteOffset, recordedSource.byteLength);
const sourceMotion = 256 + 268 + 1824;
assert.equal(sourceRecord.getUint16(sourceMotion, true), 1, "one PCF source move recorded");
assert.equal(sourceRecord.getUint8(sourceMotion + 6), 252, "automation targets Acid B's PCF source");
assert.equal(sourceRecord.getUint8(sourceMotion + 7), 3, "automation records TR-808 as the new source");

d.tap(B.GLO);
const transport = d.screen();
for (const other of [rack, ...modules])
  assert.notDeepEqual(transport, other, "GLO opens its own transport panel");
d.turn(3, 3); // K1 changes the tempo counter.
const bpmX = 21, bpmY = 47, bpmWidth = 49;
const bpm = d.screen();
assert.notDeepEqual(bpm.subarray(bpmY * 240 + bpmX, (bpmY + 29) * 240 + bpmX + bpmWidth),
  transport.subarray(bpmY * 240 + bpmX, (bpmY + 29) * 240 + bpmX + bpmWidth), "tempo knob updates the BPM display");
d.tap(B.PLAY);
assert(d.render(400) > 0.003, "Transport can start playback");
d.tap(B.PLAY);
if (process.argv[3]) {
  const display = await boot();
  display.tap(B.SEQ);
  display.tap(B.GLO);
  fs.writeFileSync(`${process.argv[3]}.transport`, Buffer.from(display.screen().buffer));
}
const inst = await boot();
const instruments = [];
for (const [track, name] of ["303-a", "303-b", "808", "909"].entries()) {
  inst.tap(B.HOME);
  const overview = inst.screen();
  inst.tap(B.EDIT);
  const screen = inst.screen();
  if (track < 2) {
    const overviewStart = (34 + 48 * track + 22) * 240 + 39;
    const detailStart = 26 * 240 + 39;
    const rackKnobRow = overview.subarray(overviewStart, overviewStart + 141);
    assert.notDeepEqual(screen.subarray(detailStart, detailStart + 141), rackKnobRow, "Sound omits duplicate rack knobs");
    const switchStart = 15 * 240 + 147;
    const initialWave = screen.subarray(switchStart, switchStart + 50);
    inst.tap(B.EDIT);
    assert.deepEqual(inst.screen().subarray(switchStart, switchStart + 50), initialWave, "EDIT opens Sound without altering it");
    inst.turn(5, track === 0 ? 1 : -1);
    assert.notDeepEqual(inst.screen().subarray(switchStart, switchStart + 50), initialWave,
      "Sound knob 3 switches the waveform");
    inst.turn(5, track === 0 ? -1 : 1);
    inst.tap(B.ENV);
    const envelope = inst.screen();
    assert.notDeepEqual(envelope.subarray(detailStart, detailStart + 141), rackKnobRow, "Envelope omits duplicate rack knobs");
    for (let k = 0; k < 4; k++) {
      const before = inst.screen();
      inst.turn(3 + k, 1);
      assert.notDeepEqual(inst.screen(), before, `Envelope knob ${k + 1} changes a displayed parameter`);
      inst.turn(3 + k, -1);
    }
    assert.deepEqual(inst.screen().subarray(switchStart, switchStart + 50),
      envelope.subarray(switchStart, switchStart + 50), "Envelope controls leave the waveform alone");
    if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.${name}-envelope`, Buffer.from(envelope.buffer));
  } else {
    for (let row = 0; row < 44; row++) {
      const overviewStart = (34 + 48 * track + row) * 240 + 3;
      const detailStart = (4 + row) * 240 + 3;
      assert.deepEqual(screen.subarray(detailStart, detailStart + 204),
        overview.subarray(overviewStart, overviewStart + 204), `${name} reuses the rack faceplate`);
    }
  }
  for (const other of [rack, ...instruments])
    assert.notDeepEqual(screen, other, `${name} has a dedicated detail screen`);
  instruments.push(screen);
  if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.${name}`, Buffer.from(screen.buffer));
  inst.turn(0, 1);
}
const kit = await boot();
kit.turn(1, 3);
kit.tap(B.EDIT);
const voices = [];
const knobCounts = [4, 4, 3, 3, 3, 1, 1, 1, 2, 2, 2];
for (const [lane, count] of knobCounts.entries()) {
  const current = kit.screen();
  for (const other of voices) assert.notDeepEqual(current, other, "each 909 voice has its own panel");
  voices.push(current);
  if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.909-voice-${lane}`, Buffer.from(current.buffer));
  for (let k = 0; k < 4; k++) {
    const before = kit.screen();
    kit.turn(3 + k, k >= count ? 3 : -3); // Factory decay can be at its upper stop.
    if (k < count) assert.notDeepEqual(kit.screen(), before, `909 voice ${lane} knob ${k + 1} responds`);
    else assert.deepEqual(kit.screen(), before, `909 voice ${lane} leaves unused knobs inactive`);
  }
  kit.turn(1, 1);
}
const kit808 = await boot();
kit808.turn(1, 2);
kit808.tap(B.EDIT);
const voices808 = [];
const knobs808 = [3, 3, 2, 2, 2, 1, 1, 1, 3, 2, 1, 2, 2, 2, 1, 1, 1];
for (const [lane, count] of knobs808.entries()) {
  const current = kit808.screen();
  for (const previous of voices808) assert.notDeepEqual(current, previous, "each 808 voice has its own panel");
  voices808.push(current);
  if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.808-voice-${lane}`, Buffer.from(current.buffer));
  for (let k = 0; k < 4; k++) {
    const before = kit808.screen();
    kit808.turn(3 + k, k >= count ? 3 : -3);
    if (k < count) assert.notDeepEqual(kit808.screen(), before, `808 voice ${lane} knob ${k + 1} responds`);
    else assert.deepEqual(kit808.screen(), before, `808 voice ${lane} leaves unused knobs inactive`);
  }
  kit808.turn(1, 1);
}
const paired = await boot();
paired.turn(1, 2);
paired.tap(B.EDIT);
paired.turn(1, 2); // Low Tom
const tom = paired.screen();
paired.turn(1, 9);
const voiceHeading = (screen) => screen.subarray(54 * 240, 78 * 240);
assert.deepEqual(voiceHeading(paired.screen()), voiceHeading(voices808[11]), "ALGORITHM selects low conga");
paired.turn(1, -9);
assert.deepEqual(paired.screen(), tom, "ALGORITHM selects low tom again");
paired.tap(B.ARP);
assert.notDeepEqual(paired.screen(), tom, "ARP opens the 808 grid");
inst.turn(0, -3);
inst.tap(B.ARP);
const stepEditor = inst.screen();
inst.tap(B.ARP);
assert.deepEqual(inst.screen(), stepEditor, "ARP always opens the same combined 303 editor");
inst.step(0); // Step 1: F.
inst.step(3); // Step 2: G sharp.
inst.turn(1, 1);
inst.step(9); // Step 4: leave step 3 blank.
inst.turn(1, -3); // Back to step 2.
inst.turn(5, 1); // K3 sets Slide on step 2.
inst.turn(6, -1); // K4 changes Note to Rest without clearing its Slide setting.
inst.turn(1, -1); // Back to step 1.
inst.turn(4, 1); // K2 Accent.
inst.turn(5, 1); // K3 Slide.
inst.step(7); // Repitch step 1 without changing its accent/slide or step 2's gate.
inst.click(72, 94); // Accent cell of step 4.
inst.click(72, 107); // Slide cell of step 4.
inst.tap(B.LFO);
inst.turn(6, -12); // Shorten the pattern to four steps on the same screen.
inst.tap(B.LFO);
assert.notDeepEqual(inst.screen(), stepEditor, "combined editor shows step notes, timing and modifiers");
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.303-editor`, Buffer.from(inst.screen().buffer));
inst.tap(B.SAVE);
const written303 = storeSectors(inst.nor())[0x97000];
const acidAStart = 256 + 268; // First Acid A pattern in the bank record.
assert.deepEqual([...written303.subarray(acidAStart, acidAStart + 8)],
  [36, 7, 32, 4, 36, 0, 38, 7], "the gate and slide are independent, and pitch entry preserves other steps");
assert.equal(written303[acidAStart + 1792], 4, "pattern length is editable on the combined screen");
inst.tap(B.PLAY);
assert(inst.render(400) > 0.003, "the written 303 pattern plays");
const envWrite = await boot();
envWrite.tap(B.ARP);
envWrite.turn(4, 1); // Preserve the accent and slide when writing from ENV.
envWrite.turn(5, 1);
envWrite.tap(B.ENV);
envWrite.step(0); // F.
envWrite.step(1); // F sharp, a black key.
envWrite.tap(B.OCTUP);
envWrite.step(3); // G sharp, one octave up.
envWrite.turn(0, 1);
envWrite.step(9); // Acid B keeps its own octave.
envWrite.tap(B.SAVE);
const envBank = storeSectors(envWrite.nor())[0x97000];
assert.deepEqual([...envBank.subarray(acidAStart, acidAStart + 6)], [29, 7, 30, 1, 44, 1],
  "Envelope keys write exact chromatic pitches to successive steps and preserve accent and slide");
const acidBStart = acidAStart + 8 * 16 * 2;
assert.deepEqual([...envBank.subarray(acidBStart, acidBStart + 2)], [38, 1],
  "Envelope writes to the selected 303 with its own octave");
const dual303 = await boot();
dual303.tap(B.ENV);
dual303.step(0); // Acid A plays F on step 1.
for (let k = 0; k < 4; k++) dual303.turn(3 + k, k + 1);
dual303.turn(0, 1);
dual303.tap(B.ENV);
dual303.step(10); // Acid B plays a different pitch on step 1.
dual303.tap(B.SAVE);
const dualBank = storeSectors(dual303.nor())[0x97000];
const acidAParams = 256 + 8 + 75;
assert.deepEqual([...dualBank.subarray(acidAParams, acidAParams + 7)], [49, 93, 81, 66, 85, 0, 0],
  "ENV knobs set cutoff, resonance, envelope amount and decay on the selected 303");
assert.deepEqual([...dualBank.subarray(acidAParams + 7, acidAParams + 11)], [30, 76, 59, 49],
  "Acid B has independent envelope settings");
const dualScreen = dual303.screen();
dual303.click(137, 36);
assert.notDeepEqual(dual303.screen(), dualScreen, "303 Envelope shows changes to its channel switch");
dual303.click(137, 36);
assert.deepEqual(dual303.screen(), dualScreen, "clicking the 303 mixer switch twice restores it");
const homeKnobs = await boot();
const plainRack = homeKnobs.screen();
homeKnobs.turn(4, 10);
assert.deepEqual(homeKnobs.screen(), plainRack, "the Home knobs stay idle until LFO enables editing");
homeKnobs.tap(B.LFO);
const tuneFirst = homeKnobs.screen();
assert.notDeepEqual(tuneFirst, plainRack, "Home shows the mapped knobs without changing pages");
homeKnobs.turn(2, -1); // PRESETS wraps from saw to sine while Home editing is on.
assert.notDeepEqual(homeKnobs.screen(), tuneFirst, "PRESETS visibly changes the 303 waveform");
homeKnobs.turn(2, 1);
assert.deepEqual(homeKnobs.screen(), tuneFirst, "PRESETS wraps back to saw");
homeKnobs.turn(2, -1);
homeKnobs.turn(3, 1); // Start at CUT rather than TUNE.
assert.notDeepEqual(homeKnobs.screen(), tuneFirst, "moving knob 1 visibly reassigns knobs 2–4");
homeKnobs.turn(4, 12);
homeKnobs.turn(5, 3);
homeKnobs.turn(6, -5);
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.home-knobs`, Buffer.from(homeKnobs.screen().buffer));
homeKnobs.turn(3, 2); // ENV, DEC, ACC.
homeKnobs.turn(5, 5);
homeKnobs.turn(6, -5);
homeKnobs.turn(3, 1); // DEC, ACC, TUNE across the end of the rack.
homeKnobs.turn(6, 2);
homeKnobs.turn(3, 1); // ACC, TUNE, CUT.
homeKnobs.turn(5, -1);
homeKnobs.turn(6, 2);
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.home-wrap`, Buffer.from(homeKnobs.screen().buffer));
homeKnobs.turn(3, -1); // Back to DEC, ACC, TUNE.
homeKnobs.turn(6, 1);
homeKnobs.turn(3, 2); // Wrap forward to TUNE, CUT, RES.
homeKnobs.turn(3, -1); // Wrap backward to ACC, TUNE, CUT.
homeKnobs.turn(4, 1);
homeKnobs.turn(1, 2); // ALGORITHM selects TR-808 on Home.
homeKnobs.turn(4, 6); // BD level.
const drumLevels = homeKnobs.screen();
homeKnobs.turn(3, 1);
assert.deepEqual(homeKnobs.screen(), drumLevels, "knob 1 leaves the drum voice selection alone");
homeKnobs.turn(2, 5);
homeKnobs.turn(6, 11); // CH level.
homeKnobs.turn(2, 10);
homeKnobs.turn(6, 1); // Knob 4 wraps from Maracas and Accent to Bass Drum.
homeKnobs.turn(2, 1); // PRESETS selects the 808 Accent lane.
homeKnobs.turn(4, 1);
homeKnobs.tap(B.EDIT);
assert.deepEqual(voiceHeading(homeKnobs.screen()), voiceHeading(voices808[16]),
  "EDIT opens the 808 voice selected by PRESETS");
homeKnobs.tap(B.HOME);
homeKnobs.turn(1, 1);
homeKnobs.turn(2, 8); // Choose High Tom without enabling Home editing.
homeKnobs.tap(B.EDIT);
assert.deepEqual(voiceHeading(homeKnobs.screen()), voiceHeading(voices[4]),
  "PRESETS chooses the 909 voice with LFO off");
homeKnobs.tap(B.HOME);
homeKnobs.tap(B.LFO);
homeKnobs.turn(4, 5);
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.909-voices-home`, Buffer.from(homeKnobs.screen().buffer));
homeKnobs.turn(2, 1); // Rim Shot, Crash, Bass Drum.
homeKnobs.turn(6, 2);
homeKnobs.tap(B.EDIT);
assert.deepEqual(voiceHeading(homeKnobs.screen()), voiceHeading(voices[5]),
  "EDIT opens the 909 voice selected by PRESETS");
homeKnobs.tap(B.SAVE);
const homeBank = storeSectors(homeKnobs.nor())[0x97000];
assert.deepEqual([...homeBank.subarray(acidAParams, acidAParams + 7)], [75, 95, 65, 68, 77, 3, 2],
  "Home knobs edit the right parameters as assignments wrap both ways");
const drums808Params = acidAParams + 2 * 7 + 4 * 5;
assert.equal(homeBank[drums808Params], 106, "both knob 2 and wrapped knob 4 reach the first 808 voice");
assert.equal(homeBank[drums808Params + 10 * 4], 114, "Home knob 4 reaches the closed hat");
assert.equal(homeBank[256 + 8 + 9], 33, "Home reaches 808 Accent after the drum voices");
const drums909Params = drums808Params + 16 * 4;
assert.equal(homeBank[drums909Params + 4 * 4], 102, "Home reaches 909 High Tom");
assert.equal(homeBank[drums909Params], 96, "909 Home knobs wrap back to Bass Drum");
const projects = await boot();
projects.tap(B.ENV);
projects.step(0);
projects.step(4);
projects.turn(1, -2); // Focus the first step.
projects.tap(B.LFO);
projects.turn(3, 30); // Step 1 cutoff: 47 + 30.
projects.turn(4, -10); // Stack a resonance lock on the same step.
projects.tap(B.LFO);
projects.turn(3, 2); // Change the base cutoff to 49.
projects.tap(B.EDIT);
projects.turn(5, 3); // Sine on the base sound.
projects.chord(B.HOME, B.EDIT);
projects.turn(0, 8); // SELECT moves from A1 to B1.
projects.chord(B.HOME, B.REC);
projects.tap(B.SAVE);
const copiedBank = storeSectors(projects.nor())[0x99000];
assert(copiedBank, "HOME + EDIT and HOME + REC copy into the bank selected on Home");
assert.deepEqual([...copiedBank.subarray(acidAStart, acidAStart + 4)], [29, 1, 33, 1],
  "paste copies the 303 pattern's notes");
assert.equal(copiedBank[acidAParams], 51, "base cutoff stays independent of the locks");
assert.equal(copiedBank[acidAParams + 5], 3, "the Sine oscillator saves");
const lockOffset = 256 + 268 + 1824 + 4 + 384 * 4 + 4;
assert.deepEqual([...copiedBank.subarray(lockOffset, lockOffset + 7)], [2, 0, 75, 107, 0, 76, 69],
  "paste and save keep both Step FX overrides");
const drumStepFx = await boot();
drumStepFx.turn(1, 2); // TR-808.
drumStepFx.tap(B.EDIT);
drumStepFx.tap(B.LFO);
const firstDrumStep = drumStepFx.screen();
drumStepFx.step(4); // Third white key selects step 3 without writing a hit.
const thirdDrumStep = drumStepFx.screen();
assert.deepEqual(thirdDrumStep.subarray(54 * 240, 78 * 240), firstDrumStep.subarray(54 * 240, 78 * 240),
  "selecting a step leaves the drum name header alone");
const stepRim = (screen, x) => screen.subarray(200 * 240 + x, 200 * 240 + x + 13);
assert.notDeepEqual(stepRim(thirdDrumStep, 9), stepRim(firstDrumStep, 9),
  "the selection border leaves step 1");
assert.notDeepEqual(stepRim(thirdDrumStep, 35), stepRim(firstDrumStep, 35),
  "the selection border moves onto step 3");
assert.deepEqual(stepRim(thirdDrumStep, 22), stepRim(firstDrumStep, 22),
  "the step between them stays unselected");
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.drum-step-fx`, Buffer.from(thirdDrumStep.buffer));
drumStepFx.tap(B.FX); // Mixer, with Step FX still on and step 3 selected.
drumStepFx.turn(5, 4); // Lock the 808 delay send on step 3.
drumStepFx.turn(2, 4); // PRESETS selects Distortion without moving the step.
drumStepFx.turn(4, 5); // Lock the 808 distortion shape on step 3.
drumStepFx.click(20, 230); // Select Mix using the preview tab.
drumStepFx.turn(1, 1); // ALGORITHM selects step 4, staying in Mix.
drumStepFx.turn(3, -6); // Lock Mixer level on step 4.
drumStepFx.tap(B.SAVE);
const effectsBank = storeSectors(drumStepFx.nor())[0x97000];
assert.equal(effectsBank[acidAStart + 512 + 2 * 4], 0, "selecting a step leaves the 808 hit unchanged");
const lockedEffects = [...effectsBank.subarray(lockOffset, lockOffset + 10)];
assert.equal(lockedEffects[0], 3, "the 808 pattern stores all three effect overrides");
assert.deepEqual([lockedEffects[1], lockedEffects[4], lockedEffects[7]], [2, 2, 3],
  "browsing effects preserves the step, while ALGORITHM moves it");
assert.deepEqual([lockedEffects[2], lockedEffects[5], lockedEffects[8]], [100, 246, 99],
  "PRESETS selects Distortion and the Mix tab restores the Mixer controls");
const oldProject = await boot(storeSectors(projects.nor()));
oldProject.turn(0, 8); // Select B1, which should restore its notes and locks.
oldProject.tap(B.ENV);
oldProject.tap(B.LFO);
const restoredLock = oldProject.screen();
oldProject.chord(B.LFO, B.REC);
oldProject.render(1800);
assert.notDeepEqual(oldProject.screen(), restoredLock, "clearing a step removes its saved override from the editor");
const beforeClear = oldProject.ex.web_flash_writes_count();
oldProject.chord(B.HOME, B.SAVE);
assert.equal(oldProject.ex.web_flash_writes_count(), beforeClear, "HOME + SAVE requires confirmation");
oldProject.chord(B.HOME, B.SAVE);
assert(oldProject.ex.web_flash_writes_count() > beforeClear, "confirmation commits the new project");
const newProject = await boot(storeSectors(oldProject.nor()));
newProject.turn(0, 8);
newProject.tap(B.PLAY);
assert.equal(newProject.render(500), 0, "the older bank stays cleared after power cycling");
newProject.tap(B.PLAY);
newProject.turn(0, -8);
newProject.tap(B.SAVE); // Replacing the reset marker preserves the project identity.
const markerReplaced = await boot(storeSectors(newProject.nor()));
markerReplaced.turn(0, 8);
markerReplaced.tap(B.PLAY);
assert.equal(markerReplaced.render(500), 0, "saving bank A after clear cannot resurrect bank B");
const performance = await boot();
performance.tap(B.SEQ);
performance.tap(B.HOME);
const recPixels = (screen) => screen.subarray(19 * 240 + 91, 19 * 240 + 113);
const recOff = recPixels(performance.screen());
performance.click(101, 19);
const recArmed = recPixels(performance.screen());
assert.notDeepEqual(recArmed, recOff, "Home REC button arms song recording");
performance.tap(B.PLAY);
assert.notDeepEqual(recPixels(performance.screen()), recArmed, "Home REC lights red during recording");
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.home-rec`, Buffer.from(performance.screen().buffer));
performance.turn(0, 2); // Queue A3 while A1 is running.
performance.chord(B.HOME, B.OCTUP); // Queue B3, keeping the slot.
performance.tap(B.LFO);
performance.turn(3, 1); // Start at Cutoff.
performance.turn(4, 10); // Record a knob on the rack in the same performance.
performance.render(2100);
performance.click(101, 19);
assert.deepEqual(recPixels(performance.screen()), recOff, "Home REC button disarms recording");
performance.tap(B.PLAY);
performance.tap(B.SAVE);
const performanceBank = storeSectors(performance.nor())[0x97000];
const arrangementStart = 256 + 8 + 10;
assert.deepEqual([...performanceBank.subarray(arrangementStart + 4, arrangementStart + 8)], [10, 0, 0, 0],
  "live SELECT and OCT launch B3 and save the change to the next sequencer bar");
assert.equal(new DataView(performanceBank.buffer, performanceBank.byteOffset).getUint16(256 + 268 + 1824, true), 1,
  "a Home parameter move can overdub alongside live pattern launches");
const take = await boot();
take.tap(B.SEQ);
take.tap(B.REC);
take.tap(B.PLAY);
take.tap(B.ARP);
take.step(3); // Chromatic 303 note, quantized to the next sixteenth.
take.turn(4, 1); // Accent on the recorded note.
take.turn(5, 1); // Slide on the recorded note.
take.turn(0, 2);
take.turn(1, 16); // 808 Accent lane.
take.step(0);
take.turn(1, -16);
take.step(0); // 808 kick.
take.turn(0, 1);
take.step(2);
take.step(2); // 909 kick goes high.
take.turn(4, 1); // Flam Edit.
take.step(2);
take.tap(B.PLAY);
take.tap(B.SAVE);
const takenSong = storeSectors(take.nor());
const takeBank = takenSong[0x97000];
const takeData = new DataView(takeBank.buffer, takeBank.byteOffset);
const takeMotion = 256 + 268 + 1824;
const takePoints = new Map();
for (let i = 0; i < takeData.getUint16(takeMotion, true); i++) {
  const offset = takeMotion + 4 + 4 * i;
  takePoints.set(takeData.getUint8(offset + 2), [takeData.getUint16(offset, true), takeData.getUint8(offset + 3)]);
}
const noteStep = takePoints.get(10)[0];
assert.equal(noteStep % 8, 0, "303 entry is quantized to a sixteenth");
assert.deepEqual(takePoints.get(10), [noteStep, 32]);
for (const target of [12, 14, 16]) assert.deepEqual(takePoints.get(target), [noteStep, 1]);
assert.deepEqual(takePoints.get(18), [0, 1], "808 kick is recorded to the song");
assert.deepEqual(takePoints.get(34), [0, 1], "808 accent is recorded independently");
assert.deepEqual(takePoints.get(35), [8, 7], "909 hit records high velocity and flam together");
assert.equal(takeBank[acidAStart + 1], 0, "the underlying bass pattern stays blank");
assert.equal(takeBank[acidAStart + 512], 0, "the underlying 808 pattern stays blank");
const replayTake = await boot(takenSong);
replayTake.tap(B.PLAY);
assert.equal(replayTake.render(500), 0, "the same patterns stay blank outside the song");
replayTake.tap(B.PLAY);
replayTake.tap(B.SEQ);
replayTake.tap(B.PLAY);
assert(replayTake.render(500) > 0.003, "recorded steps play from the song after a power cycle");
const seq = await boot();
seedBass(seq);
seq.tap(B.SEQ); // From HOME, opens the song pattern sequencer.
const arranged = seq.screen();
assert.notDeepEqual(arranged, rack);
seq.tap(B.REC);
seq.tap(B.PLAY);
seq.tap(B.ENV);
seq.turn(3, 18); // First pass: 303 A cutoff.
seq.render(220);
seq.turn(3, -8);
seq.tap(B.PLAY);
seq.tap(B.HOME);
seq.tap(B.SEQ);
seq.tap(B.PLAY);
seq.tap(B.FX);
seq.turn(4, -30); // Second pass: pan, alongside the recorded cutoff.
seq.render(220);
seq.turn(4, 38);
seq.tap(B.PLAY);
seq.tap(B.HOME);
seq.tap(B.SEQ);
seq.tap(B.REC);
seq.render(1800); // Let the temporary status message clear.
const recordedSong = seq.screen();
seq.tap(B.SAVE);
const saved = storeSectors(seq.nor());
const bankA = saved[0x97000];
assert(bankA, "song save writes the bank A record");
const record = new DataView(bankA.buffer, bankA.byteOffset, bankA.byteLength);
const payload = 256;
assert.equal(record.getUint32(payload, true), 7, "flash record version includes recorded song steps");
const motion = payload + 268 + 1824;
const endOfMoves = motion + 4 + 384 * 4;
const count = record.getUint16(motion, true);
assert(count >= 4, "both live takes retained their points");
const targets = new Set();
for (let n = 0; n < count; n++)
  targets.add(record.getUint8(motion + 4 + n * 4 + 2));
assert.equal(targets.size, 2, "overdub retains automation for both parameters");
const loaded = await boot(saved);
loaded.tap(B.SEQ);
assert.deepEqual(loaded.screen(), recordedSong, "song automation reloads from flash");
const plain = await boot();
seedBass(plain);
plain.tap(B.SEQ);
plain.tap(B.PLAY);
loaded.tap(B.PLAY);
assert.notEqual(loaded.render(450), plain.render(450), "restored automation changes song playback");
for (const version of [1, 2, 3, 4, 5, 6]) {
  const legacy = bankA.slice();
  const legacyRecord = new DataView(legacy.buffer, legacy.byteOffset, legacy.byteLength);
  const bankOffset = 268, oldBankOffset = { 1: 248, 2: 248, 3: 260, 4: 264, 5: 268, 6: 268 }[version];
  const oldMotion = motion - (bankOffset - oldBankOffset);
  const legacyLength = version === 6 ? record.getUint32(12, true) :
    (version === 1 ? oldMotion : endOfMoves - (bankOffset - oldBankOffset)) - payload;
  legacy.set(bankA.subarray(payload + bankOffset, version === 1 ? motion : endOfMoves), payload + oldBankOffset);
  if (version === 4) {
    const switchOffset = payload + 8 + 251;
    legacy.set(bankA.subarray(switchOffset + 4, switchOffset + 9), switchOffset);
    legacy[switchOffset] = 0; // Saved with Acid A muted.
  }
  legacyRecord.setUint32(payload, version, true);
  legacyRecord.setUint16(payload + 8, 177, true);
  legacyRecord.setUint32(12, legacyLength, true);
  legacyRecord.setUint32(16, crc32(legacy.subarray(payload, payload + legacyLength)), true);
  legacyRecord.setUint32(28, crc32(legacy.subarray(0, 28)), true);
  const upgraded = await boot({ [0x97000]: legacy });
  upgraded.tap(B.SAVE);
  const nextBank = storeSectors(upgraded.nor())[0x98000];
  assert(nextBank, `v${version} still loads and saves through the alternate copy`);
  const nextRecord = new DataView(nextBank.buffer, nextBank.byteOffset, nextBank.byteLength);
  assert.equal(nextRecord.getUint16(payload + 8, true), 177, `v${version} settings survive migration`);
  assert.equal(nextRecord.getUint32(payload + 8 + 251, true), 0, `v${version} keeps PCF pattern mode by default`);
  if (version === 4)
    assert.equal(nextRecord.getUint8(payload + 8 + 255), 0, "v4 Mixer bypass survives migration");
  assert.equal(nextRecord.getUint16(motion, true),
    version === 1 ? 0 : count, `v${version} loads its expected automation`);
}

const long = await boot(saved);
long.tap(B.SEQ);
long.tap(B.LFO);
for (let page = 0; page < 15; page++) long.tap(B.OCTUP); // 4 + 240 bars.
long.turn(3, 12);
long.tap(B.LFO);
long.turn(1, 240);
long.step(26); // Last white key on page 16 selects bar 256.
long.turn(3, 3); // Acid A uses A4 at bar 256.
long.tap(B.REC);
long.tap(B.PLAY);
long.tap(B.FX);
long.turn(4, 4);
long.tap(B.PLAY);
long.tap(B.SEQ);
long.turn(1, -16);
long.tap(B.PLAY);
long.tap(B.FX);
for (let move = 0; move < 1120; move++) {
  for (let knob = 3; knob <= 6; knob++) long.ex.web_enc(knob, move % 2 ? -1 : 1);
  long.render(16);
}
long.tap(B.PLAY);
long.tap(B.SEQ);
long.tap(B.REC);
long.tap(B.SAVE);
const longSaved = storeSectors(long.nor());
const extendedBank = longSaved[0x98000];
assert.equal(new DataView(extendedBank.buffer, extendedBank.byteOffset).getUint32(payload, true), 8,
  "extending a v7 project writes a v8 bank");
assert.deepEqual(extendedBank.subarray(acidAStart, acidAStart + 32), bankA.subarray(acidAStart, acidAStart + 32),
  "the v8 bank preserves the legacy notes");
function songCopy(sectors, base) {
  const parts = [];
  for (let sector = base; sector < base + 0x5000 && sectors[sector]; sector += 0x1000)
    parts.push(sectors[sector].subarray(256));
  return Buffer.concat(parts);
}
const firstSong = songCopy(longSaved, 0xF2000);
assert.equal(firstSong.readUInt16LE(0), 256);
const longCount = firstSong.readUInt16LE(2);
assert.equal(longCount, 4096, "a full 4,096-move recording saves");
assert.equal(firstSong.length, 5 * 3840, "full automation spans all five extended flash sectors");
assert.equal(firstSong[4 + 255 * 4], 3, "the last white key edits bar 256");
assert.equal(firstSong.subarray(1028, 1028 + count * 4).compare(Buffer.from(bankA.subarray(motion + 4, motion + 4 + count * 4))),
  0, "migration preserves the v7 automation points");
assert(Math.floor(firstSong.readUInt16LE(1028 + (longCount - 1) * 4) / 128) === 255,
  "recorded automation uses the last bar's absolute phase");

const longReloaded = await boot(longSaved);
longReloaded.tap(B.SEQ);
longReloaded.turn(1, 255);
if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.last-bar`, Buffer.from(longReloaded.screen().buffer));
longReloaded.turn(3, 1); // Change A4 to A5 on bar 256.
longReloaded.tap(B.SAVE);
const secondSaved = storeSectors(longReloaded.nor());
const secondSong = songCopy(secondSaved, 0xF7000);
assert.equal(secondSong[4 + 255 * 4], 4, "bar 256 can be edited after reboot");
assert.equal(secondSong.readUInt16LE(2), longCount);
assert.deepEqual(secondSong.subarray(1028, 1028 + 4 * longCount), firstSong.subarray(1028, 1028 + 4 * longCount),
  "saving another bank record preserves the extra automation");

const interrupted = { ...longSaved };
for (let sector = 0xF7000; sector < 0xFC000; sector += 0x1000)
  if (secondSaved[sector]) interrupted[sector] = secondSaved[sector];
const recovered = await boot(interrupted); // Power cut after the new song copy, before committing its bank.
recovered.tap(B.SAVE);
assert.equal(songCopy(storeSectors(recovered.nor()), 0xF7000)[4 + 255 * 4], 3,
  "an uncommitted extended copy does not replace the prior song");

const occupied = new Uint8Array(4096).fill(0xFF);
occupied[300] = 0x12; // Foreign data without an FM338 owner marker.
const guarded = await boot({ ...saved, [0xF7000]: occupied });
guarded.tap(B.SEQ);
guarded.tap(B.LFO);
guarded.tap(B.OCTUP);
guarded.tap(B.SAVE);
const guardedFlash = storeSectors(guarded.nor());
assert.deepEqual(guardedFlash[0xF7000], occupied, "extended storage preserves foreign firmware data");
assert.deepEqual(guardedFlash[0x97000], bankA, "the prior song survives when extended storage is unavailable");
assert(!guardedFlash[0xF2000] && !guardedFlash[0x98000], "the extended save checks both halves before writing");

if (process.argv[3]) fs.writeFileSync(`${process.argv[3]}.arrangement`, Buffer.from(recordedSong.buffer));

if (process.argv[3]) fs.writeFileSync(process.argv[3], Buffer.from(rack.buffer));
console.log("FM338 WASM: rack, four instrument screens, 808/909 voice controls, combined 303 step editor, six FX screens, Step FX, Home knobs, pattern copy, bank jumps, live song recording, and flash round-trip passed");
