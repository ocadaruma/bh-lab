'use strict';
/*
 * Arpeggiator pattern / sequencing logic for the browser demo only.
 * Presentation layer: nothing here touches the chord engine. Loads in the
 * browser (global BhlArp) and in Node (module.exports) so arp.test.js can
 * run it unchanged. Random uses an injectable rng for determinism tests.
 */
(function (root, factory) {
  const api = factory();
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  root.BhlArp = api;
})(typeof self !== 'undefined' ? self : this, function () {
  const PATTERNS = ['up', 'down', 'up-down', 'random'];

  // 16th-note step length in ms at the given tempo.
  function stepIntervalMs(bpm) {
    const b = Math.min(200, Math.max(60, Number(bpm) || 96));
    return 60000 / (b * 4);
  }

  // Strum/humanize delay (ms) for note `index` of `count` notes: ascending,
  // spanning 10..30 ms. A single note gets no delay.
  function strumDelayMs(index, count) {
    if (!count || count <= 1) return 0;
    return 10 + (index * 20) / (count - 1);
  }

  // Deterministic PRNG (mulberry32) for the Random pattern.
  function mulberry32(seed) {
    let a = seed >>> 0;
    return function () {
      a |= 0; a = (a + 0x6D2B79F5) | 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }

  // One pass only: returns the array of chord-note indices for exactly one
  // pass of the pattern (the caller plays it once and stops, even if the
  // key is released early). `count` is the
  // number of notes in the stacked chord; `rng` defaults to Math.random and
  // is only used by the 'random' pattern.
  //   up:      0,1,2,3
  //   down:    3,2,1,0
  //   up-down: 0,1,2,3,2,1  (ping-pong, endpoints not repeated)
  //   random:  `count` indices, never the same index twice in a row.
  function createSequence(count, pattern, rng) {
    const n = Math.max(1, Math.floor(count) || 1);
    if (n === 1 || !PATTERNS.includes(pattern)) return [0];
    if (pattern === 'up') return Array.from({ length: n }, (_, i) => i);
    if (pattern === 'down') return Array.from({ length: n }, (_, i) => n - 1 - i);
    if (pattern === 'up-down') {
      const seq = [];
      for (let i = 0; i < n; i++) seq.push(i);
      for (let i = n - 2; i >= 1; i--) seq.push(i);
      return seq;
    }
    // random: pick uniformly among indices other than the previous one,
    // so consecutive notes are never the same (pitch class) note.
    const rand = typeof rng === 'function' ? rng : Math.random;
    const seq = [];
    for (let i = 0; i < n; i++) {
      const choices = Array.from({ length: n }, (_, k) => k).filter((k) => k !== seq[i - 1]);
      seq.push(choices[Math.floor(rand() * choices.length)]);
    }
    return seq;
  }

  // Scheduling decision for key release: an arpeggiate pass that is still
  // running must NOT be cancelled by an early release (the pass plays to
  // completion); ordinary (non-arp) triggers are stopped on release.
  function releaseCancels(arpPass) { return !arpPass; }

  return { PATTERNS, stepIntervalMs, strumDelayMs, mulberry32, createSequence, releaseCancels };
});
