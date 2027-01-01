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

  // Returns a function yielding the next chord-note index, cycling forever.
  // `count` is the number of notes in the stacked chord. `rng` defaults to
  // Math.random and is only used by the 'random' pattern.
  function createSequence(count, pattern, rng) {
    const n = Math.max(1, Math.floor(count) || 1);
    const rand = typeof rng === 'function' ? rng : Math.random;
    if (n === 1 || !PATTERNS.includes(pattern)) return () => 0;
    if (pattern === 'up') {
      let i = 0; return () => { const v = i; i = (i + 1) % n; return v; };
    }
    if (pattern === 'down') {
      let i = n - 1; return () => { const v = i; i = (i - 1 + n) % n; return v; };
    }
    if (pattern === 'up-down') {
      let i = 0, dir = 1;
      return () => {
        const v = i;
        if (n > 1) {
          i += dir;
          if (i >= n - 1) { i = n - 1; dir = -1; }
          else if (i <= 0) { i = 0; dir = 1; }
        }
        return v;
      };
    }
    // random
    return () => Math.floor(rand() * n);
  }

  return { PATTERNS, stepIntervalMs, strumDelayMs, mulberry32, createSequence };
});
