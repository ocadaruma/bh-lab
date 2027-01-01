'use strict';
/*
 * JS port of src/chord_engine.cpp for the browser demo (no build step).
 *
 * Ported faithfully (MVP scope):
 *   - kFamilies offsets and named chords, kDimIntervals {0,3,6,9}
 *   - selectScale(): DimComb tier first (full dim chord + extras in exactly
 *     one other dim chord; full dim alone or extras in two others -> no match),
 *     then named chord at the lowest pressed class, then named chord at any key,
 *     families in preference order 6dim > m6dim > 7dim > 7b5dim.
 *     Like the C++ original, a non-match returns null and the caller keeps the
 *     last valid selection; an empty mask also matches nothing.
 *   - buildStackedChord(): skip-one stacking (degrees d, d+2, d+4, d+6 mod 8),
 *     named (even) degrees tried before diminished (odd) degrees, then
 *     Close / Drop2 / Drop3 / Drop2&4 voicing. Voices below key 0 are dropped.
 *     Out-of-scale / out-of-range triggers return an empty chord.
 *   - Borrowing: buildBorrowedChord() applies borrowedChordClasses() before
 *     the trigger check, exactly as in the C++ engine (root inversion only).
 *
 * Deliberately NOT ported (documented on the page): inversion, borrow
 * revert-on-release (buildOverrideChord / isCancelledBorrowVoice), contrary
 * motion, custom/recorded scales, per-voice velocity and MIDI channel
 * routing. Those sit on top of the pipeline above in the plugin.
 * This module is a plain script: it loads in the browser (global BhlEngine)
 * and in Node (module.exports) so engine.test.js can run it unchanged.
 */
(function (root, factory) {
  const api = factory();
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  root.BhlEngine = api;
})(typeof self !== 'undefined' ? self : this, function () {
  const SCALE_NOTE_COUNT = 8;
  const STACKED_CHORD_NOTES = 4;

  // ScaleFamily order as in chord_engine.h.
  const ScaleFamily = { Major6: 0, Minor6: 1, Seven: 2, SevenB5: 3, DimComb: 4, Custom: 5, Count: 6 };
  // VoicingType order as in chord_engine.h.
  const Voicing = { Close: 0, Drop2: 1, Drop3: 2, Drop2_4: 3, Count: 4 };
  // BorrowDir order as in chord_engine.h. BorrowSettings fields are labelled
  // from the top: top, second (2nd from the top), third, fourth (bottom).
  const BorrowDir = { None: 0, Prev: 1, Next: 2, Count: 3 };
  const NO_BORROW = { top: BorrowDir.None, second: BorrowDir.None, third: BorrowDir.None, fourth: BorrowDir.None };
  const BORROW_NAMES = ['None', 'Prev', 'Next'];

  // kFamilies from chord_engine.cpp: {name, shortName, offsets, named chord intervals}
  const FAMILIES = [
    { name: 'major 6th dim', short: '6dim', offsets: [0, 2, 4, 5, 7, 8, 9, 11], named: [0, 4, 7, 9] },
    { name: 'minor 6th dim', short: 'm6dim', offsets: [0, 2, 3, 5, 7, 8, 9, 11], named: [0, 3, 7, 9] },
    { name: '7th dim', short: '7dim', offsets: [0, 2, 4, 5, 7, 8, 10, 11], named: [0, 4, 7, 10] },
    { name: '7th ♭5 dim', short: '7♭5dim', offsets: [0, 2, 4, 5, 6, 8, 10, 11], named: [0, 4, 6, 10] },
    { name: 'combination of diminished', short: 'dim+dim', offsets: [0, 1, 3, 4, 6, 7, 9, 10], named: [0, 3, 6, 9] },
  ];
  const DIM_INTERVALS = [0, 3, 6, 9]; // kDimIntervals
  const VOICING_NAMES = ['Close', 'Drop2', 'Drop3', 'Drop2&4'];
  const PC_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
  const DIM_COMB_PAIRS = ['Cdim+C#dim', 'C#dim+Ddim', 'Cdim+Ddim'];

  const isBuiltIn = (f) => f >= 0 && f < FAMILIES.length;

  function rotateMask(mask, by) {
    by %= 12; if (by < 0) by += 12;
    return ((mask << by) | (mask >> (12 - by))) & 0xfff;
  }
  function maskOfIntervals(intervals) {
    let m = 0; for (const i of intervals) m |= 1 << (i % 12); return m;
  }
  function lowestClass(mask) {
    for (let p = 0; p < 12; p++) if ((mask >> p) & 1) return p;
    return 0;
  }
  function namedMaskAt(family, rootPc) {
    return isBuiltIn(family) ? rotateMask(maskOfIntervals(FAMILIES[family].named), rootPc % 12) : 0;
  }
  function dimChordPitchClasses(rootPc) {
    return rotateMask(maskOfIntervals(DIM_INTERVALS), rootPc % 12);
  }
  function covers(mask, chord) { return (mask & chord) === mask; }

  function scalePitchClasses(family) {
    return isBuiltIn(family) ? maskOfIntervals(FAMILIES[family].offsets) : 0;
  }
  function namedChordPitchClasses(family) {
    return isBuiltIn(family) ? maskOfIntervals(FAMILIES[family].named) : 0;
  }
  function scaleOffsets(family) {
    return isBuiltIn(family) ? FAMILIES[family].offsets.slice() : null;
  }
  function offsetsFor(sel) {
    if (!sel || !isBuiltIn(sel.family)) return null;
    return FAMILIES[sel.family].offsets.slice();
  }
  function rootPcOf(sel) {
    return sel && isBuiltIn(sel.family) ? sel.keyPc : 0;
  }
  function absolutePitchClasses(sel) {
    if (!sel || !isBuiltIn(sel.family)) return 0;
    return rotateMask(maskOfIntervals(FAMILIES[sel.family].offsets), sel.keyPc);
  }
  function scaleFamilyName(family) { return isBuiltIn(family) ? FAMILIES[family].name : 'custom scale'; }
  function scaleFamilyShortName(family) { return isBuiltIn(family) ? FAMILIES[family].short : 'custom'; }
  function dimCombPairName(keyPc) { return DIM_COMB_PAIRS[((keyPc % 3) + 3) % 3]; }
  function voicingTypeName(voicing) { return VOICING_NAMES[voicing] || '?'; }
  function noteName(midi) { return PC_NAMES[((midi % 12) + 12) % 12] + (Math.floor(midi / 12) - 1); }

  // selectScale(): faithful port of chord_engine.cpp. Returns {family, keyPc}
  // or null when nothing matches (caller keeps the last valid selection).
  function selectScale(pitchClassMask) {
    if (!pitchClassMask) return null;

    // Tier 0: combination of two diminished chords.
    const dim3 = [0, 1, 2].map(dimChordPitchClasses);
    let full = -1;
    for (let i = 0; i < 3; i++) if ((pitchClassMask & dim3[i]) === dim3[i]) { full = i; break; }
    if (full >= 0) {
      const extra = pitchClassMask & ~dim3[full];
      let other = -1;
      if (extra) for (let i = 0; i < 3; i++)
        if (i !== full && (extra & dim3[i]) === extra) { other = i; break; }
      if (other < 0) return null; // dim alone, or extras span two other dim chords: no fallback
      return { family: ScaleFamily.DimComb, keyPc: other === (full + 1) % 3 ? full : other };
    }

    // Tier 1: named chord rooted at the lowest pressed class.
    const minPc = lowestClass(pitchClassMask);
    for (let f = 0; f < FAMILIES.length; f++) {
      if (f === ScaleFamily.DimComb) continue;
      if (covers(pitchClassMask, namedMaskAt(f, minPc))) return { family: f, keyPc: minPc };
    }
    // Tier 2: named chord at any key, families in preference order.
    for (let f = 0; f < FAMILIES.length; f++) {
      if (f === ScaleFamily.DimComb) continue;
      for (let keyPc = 0; keyPc < 12; keyPc++)
        if (covers(pitchClassMask, namedMaskAt(f, keyPc))) return { family: f, keyPc };
    }
    return null;
  }

  function rootPositionStack(sel, degree) {
    const off = offsetsFor(sel);
    if (!off || degree < 0 || degree >= SCALE_NOTE_COUNT) return [0, 0, 0, 0];
    const root = rootPcOf(sel);
    return [0, 2, 4, 6].map((step) => (root + off[(degree + step) % SCALE_NOTE_COUNT]) % 12);
  }

  function applyDropVoicing(voices, voicing) {
    if (voicing === Voicing.Close || voices.length < 2) return voices;
    const order = voices.map((_, i) => i).sort((a, b) => voices[b] - voices[a]); // highest first
    const dropPos = voicing === Voicing.Drop2 ? [1] : voicing === Voicing.Drop3 ? [2] : [1, 3];
    const removed = new Set();
    for (const pos of dropPos) {
      const idx = order[pos];
      if (voices[idx] - 12 < 0) removed.add(idx); else voices[idx] -= 12;
    }
    return voices.filter((_, i) => !removed.has(i));
  }

  function stackWithVoicing(classes, topKey, voicing) {
    if (topKey < 0 || topKey > 127) return { notes: [], count: 0 };
    const pc = topKey % 12;
    const voices = [];
    for (const c of classes) {
      const voice = c % 12 === pc ? topKey : topKey - (((pc - c) % 12) + 12) % 12;
      if (voice >= 0 && voice <= 127) voices.push(voice);
    }
    const sorted = applyDropVoicing(voices, voicing).sort((a, b) => a - b);
    return { notes: sorted, count: sorted.length };
  }

  function degreeShift(dir) { return dir === BorrowDir.Prev ? -1 : dir === BorrowDir.Next ? 1 : 0; }
  function normalizeBorrow(borrow) {
    const b = borrow || {};
    const ok = (v) => Number.isInteger(v) && v >= 0 && v < BorrowDir.Count ? v : BorrowDir.None;
    return { top: ok(b.top), second: ok(b.second), third: ok(b.third), fourth: ok(b.fourth) };
  }
  // borrowedChordClasses(): port of chord_engine.cpp. Voice j (0..3, from
  // the root) takes the same stack position from the chord one scale degree
  // below (Prev) or above (Next) when its switch is set.
  function borrowedChordClasses(sel, degree, borrow) {
    const off = offsetsFor(sel);
    if (!off || degree < 0 || degree >= SCALE_NOTE_COUNT) return [0, 0, 0, 0];
    const b = normalizeBorrow(borrow);
    const rootPos = [];
    for (let i = 0; i < SCALE_NOTE_COUNT; i++) rootPos.push(rootPositionStack(sel, i));
    const shifts = [b.fourth, b.third, b.second, b.top]; // indexed by j, from the root
    return shifts.map((dir, j) => rootPos[(degree + degreeShift(dir) + SCALE_NOTE_COUNT) % SCALE_NOTE_COUNT][j]);
  }

  // buildBorrowedChord(): faithful port with InversionType::Root. The degree
  // whose borrowed top matches the pressed class wins (named/even degrees
  // first); voicing is applied after borrowing, as in the plugin.
  // Returns { notes, count, degree } (degree -1 when nothing matches).
  function buildBorrowedChord(sel, topKey, voicing, borrow) {
    if (!offsetsFor(sel) || topKey < 0 || topKey > 127) return { notes: [], count: 0, degree: -1 };
    const pc = ((topKey % 12) + 12) % 12;
    for (let parity = 0; parity < 2; parity++)
      for (let d = parity; d < SCALE_NOTE_COUNT; d += 2) {
        const classes = borrowedChordClasses(sel, d, borrow);
        if (classes[STACKED_CHORD_NOTES - 1] % 12 === pc)
          return Object.assign(stackWithVoicing(classes, topKey, voicing), { degree: d });
      }
    return { notes: [], count: 0, degree: -1 }; // out of borrowed tops: pass through
  }

  // buildStackedChord(): buildBorrowedChord with no borrowing, root inversion.
  function buildStackedChord(sel, topKey, voicing) {
    return buildBorrowedChord(sel, topKey, voicing, NO_BORROW);
  }
  function borrowDirName(dir) { return BORROW_NAMES[dir] || '?'; }

  return {
    SCALE_NOTE_COUNT, STACKED_CHORD_NOTES, ScaleFamily, Voicing, FAMILIES, DIM_INTERVALS,
    VOICING_NAMES, PC_NAMES, noteName, rotateMask, maskOfIntervals, lowestClass,
    scalePitchClasses, namedChordPitchClasses, scaleOffsets, offsetsFor, rootPcOf,
    absolutePitchClasses, dimChordPitchClasses, namedMaskAt, covers,
    selectScale, rootPositionStack, buildStackedChord, buildBorrowedChord, borrowedChordClasses,
    BorrowDir, NO_BORROW, borrowDirName, stackWithVoicing, applyDropVoicing,
    scaleFamilyName, scaleFamilyShortName, dimCombPairName, voicingTypeName,
  };
});
