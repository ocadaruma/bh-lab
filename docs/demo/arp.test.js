'use strict';
// Node self-test for the demo-only arpeggiator / strum helpers.
// Run: node docs/demo/arp.test.js
const A = require('./arp.js');

let failures = 0;
function expectTrue(what, cond) {
  if (!cond) { failures++; console.log('FAIL ' + what); }
}
function expectSeq(what, got, want) {
  const ok = JSON.stringify(got) === JSON.stringify(want);
  if (!ok) { failures++; console.log(`FAIL ${what}\n  got:  [${got}]\n  want: [${want}]`); }
}

// Tempo -> 16th-note interval.
expectTrue('96 BPM = 156.25ms', A.stepIntervalMs(96) === 156.25);
expectTrue('60 BPM = 250ms', A.stepIntervalMs(60) === 250);
expectTrue('200 BPM = 75ms', A.stepIntervalMs(200) === 75);
expectTrue('tempo clamps low', A.stepIntervalMs(30) === A.stepIntervalMs(60));
expectTrue('tempo clamps high', A.stepIntervalMs(300) === A.stepIntervalMs(200));

// One pass only: finite sequences, no cycling.
expectSeq('up one pass', A.createSequence(4, 'up'), [0, 1, 2, 3]);
expectSeq('down one pass', A.createSequence(4, 'down'), [3, 2, 1, 0]);
expectSeq('up-down one pass', A.createSequence(4, 'up-down'), [0, 1, 2, 3, 2, 1]);
expectSeq('up-down 2 notes', A.createSequence(2, 'up-down'), [0, 1]);
expectSeq('up-down 3 notes', A.createSequence(3, 'up-down'), [0, 1, 2, 1]);
for (const p of A.PATTERNS) expectSeq('single note: ' + p, A.createSequence(1, p), [0]);

// Random: deterministic for a seeded rng, one pass of chord length,
// never the same index twice in a row.
expectTrue('random deterministic with seed',
  JSON.stringify(A.createSequence(4, 'random', A.mulberry32(42))) ===
  JSON.stringify(A.createSequence(4, 'random', A.mulberry32(42))));
expectTrue('different seeds differ',
  JSON.stringify(A.createSequence(8, 'random', A.mulberry32(7))) !==
  JSON.stringify(A.createSequence(8, 'random', A.mulberry32(42))));
for (let seed = 0; seed < 200; seed++) {
  for (const n of [2, 3, 4, 5]) {
    const seq = A.createSequence(n, 'random', A.mulberry32(seed));
    expectTrue(`random seed ${seed} n=${n} length`, seq.length === n);
    expectTrue(`random seed ${seed} n=${n} in range`, seq.every((v) => v >= 0 && v < n));
    expectTrue(`random seed ${seed} n=${n} no consecutive duplicates`,
      seq.every((v, i) => i === 0 || v !== seq[i - 1]));
  }
}

// Strum: ascending, spanning 10..30 ms.
expectTrue('strum single = 0', A.strumDelayMs(0, 1) === 0);
{
  const d = [0, 1, 2, 3].map((i) => A.strumDelayMs(i, 4));
  expectTrue('strum first = 10', d[0] === 10);
  expectTrue('strum last = 30', d[3] === 30);
  expectTrue('strum ascending', d.every((v, i) => i === 0 || v > d[i - 1]));
}

// Release decision: a running arpeggiate pass must survive an early
// release; ordinary triggers are stopped on release.
expectTrue('release during arp pass does not cancel', A.releaseCancels(true) === false);
expectTrue('release of normal trigger cancels', A.releaseCancels(false) === true);

if (failures) { console.log(`\n${failures} test(s) failed`); process.exit(1); }
console.log('all arp tests passed');
