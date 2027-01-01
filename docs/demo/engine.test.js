'use strict';
// Node self-test: port of representative cases from tests/chord_engine_test.cpp.
// Run: node docs/demo/engine.test.js
const E = require('./engine.js');
const { ScaleFamily: SF, Voicing: V, BorrowDir: B, NO_BORROW } = E;

let failures = 0;
function mask(offsets) { let m = 0; for (const o of offsets) m |= 1 << (o % 12); return m; }
function expectTrue(what, cond) {
  if (!cond) { failures++; console.log('FAIL ' + what); }
}
function expectChord(what, got, want) {
  const ok = got.count === want.length && want.every((n, i) => got.notes[i] === n);
  if (!ok) { failures++; console.log(`FAIL ${what}\n  got:  [${got.notes}] count ${got.count}\n  want: [${want}]`); }
}
function expectSelection(what, got, family, keyPc) {
  const ok = got && got.family === family && got.keyPc === keyPc;
  if (!ok) { failures++; console.log(`FAIL ${what}\n  got: ${JSON.stringify(got)}\n  want: family ${family} key ${keyPc}`); }
}

// --- tables ---
expectTrue('major 6th scale', E.scalePitchClasses(SF.Major6) === mask([0, 2, 4, 5, 7, 8, 9, 11]));
expectTrue('minor 6th scale', E.scalePitchClasses(SF.Minor6) === mask([0, 2, 3, 5, 7, 8, 9, 11]));
expectTrue('7th scale', E.scalePitchClasses(SF.Seven) === mask([0, 2, 4, 5, 7, 8, 10, 11]));
expectTrue('7b5 scale', E.scalePitchClasses(SF.SevenB5) === mask([0, 2, 4, 5, 6, 8, 10, 11]));
expectTrue('combination scale', E.scalePitchClasses(SF.DimComb) === mask([0, 1, 3, 4, 6, 7, 9, 10]));
expectTrue('major 6th named', E.namedChordPitchClasses(SF.Major6) === mask([0, 4, 7, 9]));
expectTrue('minor 6th named', E.namedChordPitchClasses(SF.Minor6) === mask([0, 3, 7, 9]));
expectTrue('7th named', E.namedChordPitchClasses(SF.Seven) === mask([0, 4, 7, 10]));
expectTrue('7b5 named', E.namedChordPitchClasses(SF.SevenB5) === mask([0, 4, 6, 10]));
expectTrue('dim chord @2', E.dimChordPitchClasses(2) === mask([2, 5, 8, 11]));
expectTrue('dim chord wraps @11', E.dimChordPitchClasses(11) === mask([11, 2, 5, 8]));

// --- scale selection ---
expectSelection('CEGA -> C major 6th', E.selectScale(mask([0, 4, 7, 9])), SF.Major6, 0);
expectSelection('CEbGA -> C minor 6th', E.selectScale(mask([0, 3, 7, 9])), SF.Minor6, 0);
expectSelection('CEF#A -> A minor 6th', E.selectScale(mask([0, 4, 6, 9])), SF.Minor6, 9);
expectSelection('CEGBb -> C 7th', E.selectScale(mask([0, 4, 7, 10])), SF.Seven, 0);
expectSelection('CEGbBb -> C 7b5', E.selectScale(mask([0, 4, 6, 10])), SF.SevenB5, 0);
expectTrue('dim alone selects nothing', E.selectScale(mask([2, 5, 8, 11])) === null);
expectSelection('Cdim+C# -> combination', E.selectScale(mask([0, 3, 6, 9, 1])), SF.DimComb, 0);
expectSelection('Cdim+E+G -> combination', E.selectScale(mask([0, 3, 6, 9, 4, 7])), SF.DimComb, 0);
expectSelection('Cdim+D -> combination key 2', E.selectScale(mask([0, 3, 6, 9, 2])), SF.DimComb, 2);
expectTrue('Cdim+D+G incompatible', E.selectScale(mask([0, 3, 6, 9, 2, 7])) === null);
expectTrue('all twelve selects nothing', E.selectScale(mask([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11])) === null);
expectSelection('Cdim+E outranks named', E.selectScale(mask([0, 3, 4, 6, 9])), SF.DimComb, 0);
expectSelection('C alone -> major 6th', E.selectScale(mask([0])), SF.Major6, 0);
expectSelection('C+Eb -> minor 6th', E.selectScale(mask([0, 3])), SF.Minor6, 0);
expectSelection('E+G -> E minor 6th', E.selectScale(mask([4, 7])), SF.Minor6, 4);
expectTrue('C+B matches nothing', E.selectScale(mask([0, 11])) === null);
expectTrue('empty mask matches nothing', E.selectScale(0) === null);

// --- stacked chords ---
const c6 = { family: SF.Major6, keyPc: 0 };
const am6 = { family: SF.Minor6, keyPc: 9 };
expectChord('E4 on top of C6', E.buildStackedChord(c6, 64, V.Close), [55, 57, 60, 64]);
expectChord('D3 on top of C6 (dim)', E.buildStackedChord(c6, 50, V.Close), [41, 44, 47, 50]);
expectChord('C3 on top of C6', E.buildStackedChord(c6, 60, V.Close), [52, 55, 57, 60]);
expectChord('C4 on top of Am6', E.buildStackedChord(am6, 60, V.Close), [52, 54, 57, 60]);
expectChord('C4 drop2 on top of C6', E.buildStackedChord(c6, 60, V.Drop2), [45, 52, 55, 60]);
expectChord('E4 drop2 on top of C6', E.buildStackedChord(c6, 64, V.Drop2), [48, 55, 57, 64]);
expectChord('D3 drop2 on top of C6 (dim)', E.buildStackedChord(c6, 50, V.Drop2), [35, 41, 44, 50]);
expectChord('drop2 below range loses a voice', E.buildStackedChord(c6, 12, V.Drop2), [4, 7, 12]);
expectChord('C4 drop3 on top of C6', E.buildStackedChord(c6, 60, V.Drop3), [43, 52, 57, 60]);
expectChord('E4 drop3 on top of C6', E.buildStackedChord(c6, 64, V.Drop3), [45, 55, 60, 64]);
expectChord('D3 drop3 on top of C6 (dim)', E.buildStackedChord(c6, 50, V.Drop3), [32, 41, 47, 50]);
expectChord('C4 drop2&4 on top of C6', E.buildStackedChord(c6, 60, V.Drop2_4), [40, 45, 55, 60]);
expectChord('E4 drop2&4 on top of C6', E.buildStackedChord(c6, 64, V.Drop2_4), [43, 48, 57, 64]);
expectChord('D3 drop2&4 on top of C6 (dim)', E.buildStackedChord(c6, 50, V.Drop2_4), [29, 35, 44, 50]);
expectTrue('Bb is not in C6 (pass-through)', E.buildStackedChord(c6, 70, V.Close).count === 0);
expectTrue('root out of range (-1)', E.buildStackedChord(c6, -1, V.Close).count === 0);
expectTrue('root past range (128)', E.buildStackedChord(c6, 128, V.Close).count === 0);
const dc = { family: SF.DimComb, keyPc: 0 };
expectChord('A4 on top of combination', E.buildStackedChord(dc, 69, V.Close), [60, 63, 66, 69]);
expectChord('Bb4 on top of combination', E.buildStackedChord(dc, 70, V.Close), [61, 64, 67, 70]);

// --- borrowing (port of the borrowing section of tests/chord_engine_test.cpp) ---
// BorrowSettings fields are labelled from the top: top, second, third, fourth.
const topNext = { top: B.Next };
const topPrev = { top: B.Prev };
const topSecondNext = { top: B.Next, second: B.Next };
const fourthNext = { fourth: B.Next };
const fourthPrev = { fourth: B.Prev };
const coincident = { third: B.Prev, second: B.Next, top: B.Prev };

expectTrue('no borrow equals buildStackedChord',
  JSON.stringify(E.buildBorrowedChord(c6, 64, V.Close, NO_BORROW).notes) === JSON.stringify([55, 57, 60, 64]));
expectTrue('undefined borrow equals no borrow',
  JSON.stringify(E.buildBorrowedChord(c6, 64, V.Close).notes) === JSON.stringify([55, 57, 60, 64]));
// borrowedChordClasses: degree 0 of C6 is C E G A; top Next takes degree 1's top (B).
expectTrue('borrowedChordClasses top Next', JSON.stringify(E.borrowedChordClasses(c6, 0, topNext)) === JSON.stringify([0, 4, 7, 11]));
expectTrue('borrowedChordClasses no borrow', JSON.stringify(E.borrowedChordClasses(c6, 0, NO_BORROW)) === JSON.stringify([0, 4, 7, 9]));
// Top borrowed Next: B4 triggers C E G B instead of the dim chord.
expectChord('top borrowed next: B4 on top of C6', E.buildBorrowedChord(c6, 71, V.Close, topNext), [60, 64, 67, 71]);
expectTrue('top borrowed next: degree 0', E.buildBorrowedChord(c6, 71, V.Close, topNext).degree === 0);
expectChord('top borrowed next + drop2: B4 on top of C6', E.buildBorrowedChord(c6, 71, V.Drop2, topNext), [55, 60, 64, 71]);
expectTrue('top borrowed next: C#4 passes through', E.buildBorrowedChord(c6, 61, V.Close, topNext).count === 0);
// Top borrowed Prev: the A4 chord becomes D F Ab A.
expectChord('top borrowed prev: A4 on top of C6', E.buildBorrowedChord(c6, 69, V.Close, topPrev), [62, 65, 68, 69]);
// Top and 2nd borrowed Next.
expectChord('top+2nd borrowed next: B4 on top of C6', E.buildBorrowedChord(c6, 71, V.Close, topSecondNext), [60, 64, 68, 71]);
expectChord('top+2nd borrowed next: A4 on top of C6', E.buildBorrowedChord(c6, 69, V.Close, topSecondNext), [59, 62, 67, 69]);
// 4th borrowed Next: A4 stack's bottom becomes D; trigger keys unchanged.
expectChord('4th borrowed next: A4 on top of C6', E.buildBorrowedChord(c6, 69, V.Close, fourthNext), [62, 64, 67, 69]);
expectChord('4th borrowed next: B4 on top of C6', E.buildBorrowedChord(c6, 71, V.Close, fourthNext), [64, 65, 68, 71]);
expectChord('4th borrowed prev: A4 on top of C6', E.buildBorrowedChord(c6, 69, V.Close, fourthPrev), [59, 64, 67, 69]);
// A borrowed voice can coincide with the top (two voices on one key).
expectChord('coincident 2nd stays on top: close', E.buildBorrowedChord(c6, 72, V.Close, coincident), [65, 67, 72, 72]);
expectChord('coincident 2nd stays on top: drop2', E.buildBorrowedChord(c6, 72, V.Drop2, coincident), [60, 65, 67, 72]);
// Borrowing on the combination of diminished.
expectChord('combo: top borrowed next: Bb4', E.buildBorrowedChord(dc, 70, V.Close, topNext), [60, 63, 66, 70]);

if (failures) { console.log(`\n${failures} test(s) failed`); process.exit(1); }
console.log('all chord engine tests passed');
