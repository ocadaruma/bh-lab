'use strict';
// Node self-test for the demo-only arpeggiator / strum helpers.
// Run: node docs/demo/arp.test.js
const A = require('./arp.js');

let failures = 0;
function expectTrue(what, cond) {
  if (!cond) { failures++; console.log('FAIL ' + what); }
}
function expectSeq(what, next, want) {
  const got = want.map(() => next());
  const ok = JSON.stringify(got) === JSON.stringify(want);
  if (!ok) { failures++; console.log(`FAIL ${what}\n  got:  [${got}]\n  want: [${want}]`); }
}

// Tempo -> 16th-note interval.
expectTrue('96 BPM = 156.25ms', A.stepIntervalMs(96) === 156.25);
expectTrue('60 BPM = 250ms', A.stepIntervalMs(60) === 250);
expectTrue('200 BPM = 75ms', A.stepIntervalMs(200) === 75);
expectTrue('tempo clamps low', A.stepIntervalMs(30) === A.stepIntervalMs(60));
expectTrue('tempo clamps high', A.stepIntervalMs(300) === A.stepIntervalMs(200));

// Patterns over a 4-note chord.
expectSeq('up', A.createSequence(4, 'up'), [0, 1, 2, 3, 0, 1]);
expectSeq('down', A.createSequence(4, 'down'), [3, 2, 1, 0, 3, 2]);
expectSeq('up-down ping-pong', A.createSequence(4, 'up-down'), [0, 1, 2, 3, 2, 1, 0, 1, 2]);
expectSeq('up-down 2 notes', A.createSequence(2, 'up-down'), [0, 1, 0, 1, 0]);

// Single-note chords stay put in every pattern.
for (const p of A.PATTERNS) expectSeq('single note: ' + p, A.createSequence(1, p), [0, 0, 0]);

// Random: deterministic for a seeded rng, always in range.
const seqA = A.createSequence(4, 'random', A.mulberry32(42));
const seqB = A.createSequence(4, 'random', A.mulberry32(42));
const runA = Array.from({ length: 20 }, () => seqA());
const runB = Array.from({ length: 20 }, () => seqB());
expectTrue('random deterministic with seed', JSON.stringify(runA) === JSON.stringify(runB));
expectTrue('random in range', runA.every((v) => v >= 0 && v < 4));
expectTrue('random actually varies', new Set(runA).size > 1);
const seqC = A.createSequence(4, 'random', A.mulberry32(7));
expectTrue('different seeds differ', JSON.stringify(Array.from({ length: 20 }, () => seqC())) !== JSON.stringify(runA));

// Strum: ascending, spanning 10..30 ms.
expectTrue('strum single = 0', A.strumDelayMs(0, 1) === 0);
{
  const d = [0, 1, 2, 3].map((i) => A.strumDelayMs(i, 4));
  expectTrue('strum first = 10', d[0] === 10);
  expectTrue('strum last = 30', d[3] === 30);
  expectTrue('strum ascending', d.every((v, i) => i === 0 || v > d[i - 1]));
}

if (failures) { console.log(`\n${failures} test(s) failed`); process.exit(1); }
console.log('all arp tests passed');
