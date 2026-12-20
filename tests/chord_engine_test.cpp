// Unit tests for the chord engine. No framework -- plain asserts keep the build tiny.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "chord_engine.h"

using namespace bhl;

namespace
{

int failures = 0;

// A 12-bit pitch class mask from semitone offsets.
uint16_t mask(std::initializer_list<int> offsets)
{
  uint16_t m = 0;
  for (int o : offsets) m |= 1u << (o % 12);
  return m;
}

void expectChord(const char *what, const Chord &got, const int want[], int wantCount)
{
  bool ok = got.count == wantCount;
  for (int i = 0; ok && i < got.count; ++i) ok = got.notes[i] == want[i];

  if (ok) return;

  ++failures;
  printf("FAIL %s\n  got: ", what);
  for (int i = 0; i < got.count; ++i) printf("%d ", got.notes[i]);
  printf("\n  want: ");
  for (int i = 0; i < wantCount; ++i) printf("%d ", want[i]);
  printf("\n");
}

void expectTrue(const char *what, bool cond)
{
  if (cond) return;
  ++failures;
  printf("FAIL %s\n", what);
}

void expectSelection(const char *what, const ScaleSelection &got, ScaleFamily family, int keyPc)
{
  if (got.family == family && got.keyPc == keyPc) return;
  ++failures;
  printf("FAIL %s\n  got: family %d key %d, want family %d key %d\n", what,
         static_cast<int>(got.family), got.keyPc, static_cast<int>(family), keyPc);
}

}  // namespace

int main()
{
  // --- the tables -------------------------------------------------------------
  expectTrue("major 6th scale",
             scalePitchClasses(ScaleFamily::Major6) == mask({0, 2, 4, 5, 7, 8, 9, 11}));
  expectTrue("minor 6th scale",
             scalePitchClasses(ScaleFamily::Minor6) == mask({0, 2, 3, 5, 7, 8, 9, 11}));
  expectTrue("7th scale", scalePitchClasses(ScaleFamily::Seven) == mask({0, 2, 4, 5, 7, 8, 10, 11}));
  expectTrue("7♭5 scale", scalePitchClasses(ScaleFamily::SevenB5) == mask({0, 2, 4, 5, 6, 8, 10, 11}));
  expectTrue("combination of diminished scale",
             scalePitchClasses(ScaleFamily::DimComb) == mask({0, 1, 3, 4, 6, 7, 9, 10}));
  expectTrue("major 6th named chord", namedChordPitchClasses(ScaleFamily::Major6) == mask({0, 4, 7, 9}));
  expectTrue("minor 6th named chord", namedChordPitchClasses(ScaleFamily::Minor6) == mask({0, 3, 7, 9}));
  expectTrue("7th named chord", namedChordPitchClasses(ScaleFamily::Seven) == mask({0, 4, 7, 10}));
  expectTrue("7♭5 named chord", namedChordPitchClasses(ScaleFamily::SevenB5) == mask({0, 4, 6, 10}));
  expectTrue("dim chord", dimChordPitchClasses(2) == mask({2, 5, 8, 11}));
  expectTrue("dim chord wraps", dimChordPitchClasses(11) == mask({11, 2, 5, 8}));
  expectTrue("dim combo pair name 0", strcmp(dimCombPairName(0), "Cdim+C#dim") == 0);
  expectTrue("dim combo pair name 1", strcmp(dimCombPairName(1), "C#dim+Ddim") == 0);
  expectTrue("dim combo pair name 2", strcmp(dimCombPairName(2), "Cdim+Ddim") == 0);

  // --- scale selection ---------------------------------------------------------
  // A full named chord identifies its scale unambiguously (see chord-to-scale-uniqueness.md).
  {
    ScaleSelection sel;
    expectTrue("CEGA -> C major 6th", selectScale(mask({0, 4, 7, 9}), &sel));
    expectSelection("CEGA selection", sel, ScaleFamily::Major6, 0);
  }
  {
    ScaleSelection sel;
    expectTrue("EGAC is the same set", selectScale(mask({4, 7, 9, 0}), &sel));
    expectSelection("EGAC selection", sel, ScaleFamily::Major6, 0);
  }
  {
    ScaleSelection sel;
    expectTrue("CEbGA -> C minor 6th", selectScale(mask({0, 3, 7, 9}), &sel));
    expectSelection("CEbGA selection", sel, ScaleFamily::Minor6, 0);
  }
  {
    ScaleSelection sel;
    expectTrue("CEF#A -> A minor 6th", selectScale(mask({0, 4, 6, 9}), &sel));
    expectSelection("CEF#A selection", sel, ScaleFamily::Minor6, 9);
  }
  {
    ScaleSelection sel;
    expectTrue("CEGBb -> C 7th", selectScale(mask({0, 4, 7, 10}), &sel));
    expectSelection("CEGBb selection", sel, ScaleFamily::Seven, 0);
  }
  {
    ScaleSelection sel;
    expectTrue("CEGbBb -> C 7♭5", selectScale(mask({0, 4, 6, 10}), &sel));
    expectSelection("CEGbBb selection", sel, ScaleFamily::SevenB5, 0);
  }

  // The dim chord alone selects nothing: the old dim fallback is gone, and the
  // previous selection is kept.
  {
    ScaleSelection sel = {ScaleFamily::Seven, 4};
    expectTrue("DFAbB alone matches nothing", !selectScale(mask({2, 5, 8, 11}), &sel));
    expectSelection("dim alone keeps the selection", sel, ScaleFamily::Seven, 4);
  }

  // The combination of two diminished chords: a full dim chord plus extras that all
  // belong to exactly one other dim chord. Cdim is {0, 3, 6, 9}, C#dim {1, 4, 7, 10},
  // Ddim {2, 5, 8, 11}.
  {
    ScaleSelection sel;
    expectTrue("Cdim+C# -> combination", selectScale(mask({0, 3, 6, 9, 1}), &sel));
    expectSelection("Cdim+C# selection", sel, ScaleFamily::DimComb, 0);
  }
  {
    ScaleSelection sel;
    expectTrue("Cdim+E+G -> combination", selectScale(mask({0, 3, 6, 9, 4, 7}), &sel));
    expectSelection("Cdim+E+G selection", sel, ScaleFamily::DimComb, 0);
  }
  {
    ScaleSelection sel;
    expectTrue("Cdim+D -> other combination", selectScale(mask({0, 3, 6, 9, 2}), &sel));
    expectSelection("Cdim+D selection", sel, ScaleFamily::DimComb, 2);
  }
  {
    ScaleSelection sel;
    expectTrue("Cdim+D+F -> other combination", selectScale(mask({0, 3, 6, 9, 2, 5}), &sel));
    expectSelection("Cdim+D+F selection", sel, ScaleFamily::DimComb, 2);
  }
  {
    ScaleSelection sel = {ScaleFamily::Major6, 0};
    expectTrue("Cdim+D+G is incompatible", !selectScale(mask({0, 3, 6, 9, 2, 7}), &sel));
    expectSelection("incompatible keeps the selection", sel, ScaleFamily::Major6, 0);
  }
  {
    ScaleSelection sel = {ScaleFamily::Major6, 0};
    expectTrue("all twelve classes select nothing", !selectScale(mask({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}), &sel));
  }
  {
    // Cdim+E also covers the A minor 6th chord {A C E F}; the combination wins.
    ScaleSelection sel;
    expectTrue("Cdim+E outranks a named chord", selectScale(mask({0, 3, 4, 6, 9}), &sel));
    expectSelection("Cdim+E outranks selection", sel, ScaleFamily::DimComb, 0);
  }

  // Partial presses.
  {
    ScaleSelection sel;
    expectTrue("C alone -> major 6th", selectScale(mask({0}), &sel));
    expectSelection("C selection", sel, ScaleFamily::Major6, 0);
  }
  {
    ScaleSelection sel;
    expectTrue("C+Eb -> minor 6th", selectScale(mask({0, 3}), &sel));
    expectSelection("C+Eb selection", sel, ScaleFamily::Minor6, 0);
  }
  {
    // E and G: the root-named E minor 6th chord {E G B C} covers them.
    ScaleSelection sel;
    expectTrue("E+G -> E minor 6th", selectScale(mask({4, 7}), &sel));
    expectSelection("E+G selection", sel, ScaleFamily::Minor6, 4);
  }
  {
    // C and B match no stacked chord: the previous selection is kept.
    ScaleSelection sel = {ScaleFamily::Seven, 4};
    expectTrue("C+B matches nothing", !selectScale(mask({0, 11}), &sel));
    expectSelection("kept selection", sel, ScaleFamily::Seven, 4);
  }
  {
    ScaleSelection sel;
    expectTrue("empty mask matches nothing", !selectScale(0, &sel));
  }

  // --- stacked chords ------------------------------------------------------------
  const ScaleSelection c6 = {ScaleFamily::Major6, 0};
  const ScaleSelection am6 = {ScaleFamily::Minor6, 9};

  // design.md's example: C major 6th, E4 on top -> G3 A3 C4 E4.
  expectChord("E4 on top of C6", buildStackedChord(c6, 64, VoicingType::Close),
              (const int[]){55, 57, 60, 64}, 4);
  // D3 on top: the dim chord, F2 Ab2 B2 D3.
  expectChord("D3 on top of C6", buildStackedChord(c6, 50, VoicingType::Close),
              (const int[]){41, 44, 47, 50}, 4);
  // C3 on top: the named chord root position, E3 G3 A3 C3.
  expectChord("C3 on top of C6", buildStackedChord(c6, 60, VoicingType::Close),
              (const int[]){52, 55, 57, 60}, 4);
  // Am6 with C4 on top: E3 F#3 A3 C4.
  expectChord("C4 on top of Am6", buildStackedChord(am6, 60, VoicingType::Close),
              (const int[]){52, 54, 57, 60}, 4);

  // Drop2: the same stacks, but the second note from the top moves down an octave.
  // C4 on top of C6: E3 G3 A3 C4 -> A2 E3 G3 C4.
  expectChord("C4 drop2 on top of C6", buildStackedChord(c6, 60, VoicingType::Drop2),
              (const int[]){45, 52, 55, 60}, 4);
  // E4 on top of C6: G3 A3 C4 E4 -> C3 G3 A3 E4.
  expectChord("E4 drop2 on top of C6", buildStackedChord(c6, 64, VoicingType::Drop2),
              (const int[]){48, 55, 57, 64}, 4);
  // D3 on top of C6 (the dim chord): F2 Ab2 B2 D3 -> B1 F2 Ab2 D3.
  expectChord("D3 drop2 on top of C6", buildStackedChord(c6, 50, VoicingType::Drop2),
              (const int[]){35, 41, 44, 50}, 4);
  // When the moved note falls below key 0 it is dropped, not wrapped: C2 on top of
  // C6 is E1 G1 A1 C2, and dropping A1 leaves E1 G1 C2.
  expectChord("drop2 below range loses a voice", buildStackedChord(c6, 12, VoicingType::Drop2),
              (const int[]){4, 7, 12}, 3);

  // Drop3: the third note from the top moves down an octave.
  // C4 on top of C6: E3 G3 A3 C4 -> E3 G2 A3 C4.
  expectChord("C4 drop3 on top of C6", buildStackedChord(c6, 60, VoicingType::Drop3),
              (const int[]){43, 52, 57, 60}, 4);
  // E4 on top of C6: G3 A3 C4 E4 -> A2 G3 C4 E4.
  expectChord("E4 drop3 on top of C6", buildStackedChord(c6, 64, VoicingType::Drop3),
              (const int[]){45, 55, 60, 64}, 4);
  // D3 on top of C6 (the dim chord): F2 Ab2 B2 D3 -> Ab1 F2 B2 D3.
  expectChord("D3 drop3 on top of C6", buildStackedChord(c6, 50, VoicingType::Drop3),
              (const int[]){32, 41, 47, 50}, 4);
  // G1 on top of C2 falls below key 0 and is dropped: E1 G1 A1 C2 -> E1 A1 C2.
  expectChord("drop3 below range loses a voice", buildStackedChord(c6, 12, VoicingType::Drop3),
              (const int[]){4, 9, 12}, 3);

  // Drop2&4: the second and fourth notes from the top move down an octave.
  // C4 on top of C6: E3 G3 A3 C4 -> E2 A2 G3 C4.
  expectChord("C4 drop2&4 on top of C6", buildStackedChord(c6, 60, VoicingType::Drop2_4),
              (const int[]){40, 45, 55, 60}, 4);
  // E4 on top of C6: G3 A3 C4 E4 -> G2 C3 A3 E4.
  expectChord("E4 drop2&4 on top of C6", buildStackedChord(c6, 64, VoicingType::Drop2_4),
              (const int[]){43, 48, 57, 64}, 4);
  // D3 on top of C6 (the dim chord): F2 Ab2 B2 D3 -> F1 B1 Ab2 D3.
  expectChord("D3 drop2&4 on top of C6", buildStackedChord(c6, 50, VoicingType::Drop2_4),
              (const int[]){29, 35, 44, 50}, 4);
  // A1 and E1 on top of C2 fall below key 0 and are dropped: G1 C2 remains.
  expectChord("drop2&4 below range loses two voices", buildStackedChord(c6, 12, VoicingType::Drop2_4),
              (const int[]){7, 12}, 2);

  // A note outside the scale produces nothing.
  expectTrue("Bb is not in C6", buildStackedChord(c6, 70, VoicingType::Close).count == 0);
  expectTrue("root out of range", buildStackedChord(c6, -1, VoicingType::Close).count == 0);
  expectTrue("root past range", buildStackedChord(c6, 128, VoicingType::Close).count == 0);

  // The combination of two diminished chords: degree 0 is the dim at the key (Cdim,
  // C Eb F A), degree 1 the dim one semitone up (C#dim, C# E G Bb).
  const ScaleSelection dc = {ScaleFamily::DimComb, 0};
  expectChord("A4 on top of the combination", buildStackedChord(dc, 69, VoicingType::Close),
              (const int[]){60, 63, 66, 69}, 4);
  expectChord("Bb4 on top of the combination", buildStackedChord(dc, 70, VoicingType::Close),
              (const int[]){61, 64, 67, 70}, 4);

  // --- borrowing ---------------------------------------------------------------
  // B4 on top of C6 with no borrowing is the dim chord, D4 F4 Ab4 B4.
  expectChord("no borrow: B4 on top of C6", buildBorrowedChord(c6, 71, VoicingType::Close, InversionType::Root, kNoBorrow),
              (const int[]){62, 65, 68, 71}, 4);

  // Borrow the top note from the next chord: the C E G A stack becomes C E G B, so B4
  // now triggers C4 E4 G4 B4 instead of the dim chord.
  {
    const BorrowSettings topNext = {BorrowDir::None, BorrowDir::None, BorrowDir::Next};
    int degree = -1;
    expectChord("top borrowed next: B4 on top of C6",
                buildBorrowedChord(c6, 71, VoicingType::Close, InversionType::Root, topNext, &degree),
                (const int[]){60, 64, 67, 71}, 4);
    expectTrue("top borrowed next: named degree wins", degree == 0);

    // The same stack with drop2: B4 G4 E4 C4 -> B4 G3 E4 C4.
    expectChord("top borrowed next + drop2: B4 on top of C6",
                buildBorrowedChord(c6, 71, VoicingType::Drop2, InversionType::Root, topNext),
                (const int[]){55, 60, 64, 71}, 4);

    // C# is not a borrowed top of any stack and passes through.
    expectTrue("top borrowed next: C#4 is outside",
               buildBorrowedChord(c6, 61, VoicingType::Close, InversionType::Root, topNext).count == 0);
  }

  // Borrow the top and the second note from the next: C E G A becomes C E Ab B, and the
  // B D F Ab stack becomes B D G A.
  {
    const BorrowSettings topSecondNext = {BorrowDir::None, BorrowDir::Next, BorrowDir::Next};
    expectChord("top and 2nd borrowed next: B4 on top of C6",
                buildBorrowedChord(c6, 71, VoicingType::Close, InversionType::Root, topSecondNext),
                (const int[]){60, 64, 68, 71}, 4);
    // A4 now triggers the borrowed B D F Ab stack, B3 D4 G4 A4.
    expectChord("top and 2nd borrowed next: A4 on top of C6",
                buildBorrowedChord(c6, 69, VoicingType::Close, InversionType::Root, topSecondNext),
                (const int[]){59, 62, 67, 69}, 4);

    // The cancel rule: pressing one of the degree's own un-borrowed top notes (A or G,
    // not E or C, whose switches are off) cancels the borrowing.
    expectTrue("A cancels the borrow", isCancelledBorrowVoice(c6, 0, 9, topSecondNext));
    expectTrue("G cancels the borrow", isCancelledBorrowVoice(c6, 0, 7, topSecondNext));
    expectTrue("E does not cancel", !isCancelledBorrowVoice(c6, 0, 4, topSecondNext));
    expectTrue("C does not cancel", !isCancelledBorrowVoice(c6, 0, 0, topSecondNext));
  }

  // Borrow the top note from the previous chord: the D F Ab B stack becomes D F Ab A, so
  // A4 triggers D4 F4 Ab4 A4.
  {
    const BorrowSettings topPrev = {BorrowDir::None, BorrowDir::None, BorrowDir::Prev};
    expectChord("top borrowed prev: A4 on top of C6",
                buildBorrowedChord(c6, 69, VoicingType::Close, InversionType::Root, topPrev),
                (const int[]){62, 65, 68, 69}, 4);
  }

  // Borrow the 4th voice from the next chord: C E G A becomes D E G A, so A4 on top of
  // degree 0 sounds D4 E4 G4 A4. Triggers match the borrowed tops only, so a 4th borrow
  // changes no trigger key: B4 still triggers the dim chord, its 4th now the E of
  // degree 2 -- E4 F4 Ab4 B4.
  {
    const BorrowSettings fourthNext = {BorrowDir::None, BorrowDir::None, BorrowDir::None,
                                       BorrowDir::Next};
    int degree = -1;
    expectChord("4th borrowed next: A4 on top of C6",
                buildBorrowedChord(c6, 69, VoicingType::Close, InversionType::Root, fourthNext, &degree),
                (const int[]){62, 64, 67, 69}, 4);
    expectTrue("4th borrowed next: A still triggers degree 0", degree == 0);
    expectChord("4th borrowed next: B4 on top of C6",
                buildBorrowedChord(c6, 71, VoicingType::Close, InversionType::Root, fourthNext),
                (const int[]){64, 65, 68, 71}, 4);
    // The cancel rule: pressing the un-borrowed 4th (C) cancels the borrowing; the
    // borrowed 4th (D) does not, nor do the other voices whose switches are off.
    expectTrue("C cancels the 4th borrow", isCancelledBorrowVoice(c6, 0, 0, fourthNext));
    expectTrue("D does not cancel", !isCancelledBorrowVoice(c6, 0, 2, fourthNext));
    expectTrue("E does not cancel", !isCancelledBorrowVoice(c6, 0, 4, fourthNext));
  }

  // Borrow the 4th voice from the previous chord: degree 0's root becomes the root of
  // degree 7 (B), so A4 on top of degree 0 sounds B3 E4 G4 A4.
  {
    const BorrowSettings fourthPrev = {BorrowDir::None, BorrowDir::None, BorrowDir::None,
                                       BorrowDir::Prev};
    expectChord("4th borrowed prev: A4 on top of C6",
                buildBorrowedChord(c6, 69, VoicingType::Close, InversionType::Root, fourthPrev),
                (const int[]){59, 64, 67, 69}, 4);
  }

  // Borrowing works the same way on the combination: degree 0 (C Eb F A) with the top
  // borrowed from degree 1 becomes C Eb F Bb, so Bb4 triggers C4 Eb4 F4 Bb4.
  {
    const BorrowSettings topNextDc = {BorrowDir::None, BorrowDir::None, BorrowDir::Next};
    int degree = -1;
    expectChord("combo: top borrowed next: Bb4",
                buildBorrowedChord(dc, 70, VoicingType::Close, InversionType::Root, topNextDc,
                                   &degree),
                (const int[]){60, 63, 66, 70}, 4);
    expectTrue("combo: top borrowed next: degree 0", degree == 0);
  }

  // A borrowed voice can coincide with the top: borrowing top prev, 2nd next and 3rd
  // prev of degree 3 (F G A C) gives F G C C. The coincident 2nd stays on the pressed
  // key -- two logical voices, one physical note -- and a drop voicing moves one of
  // them like any other voice.
  {
    const BorrowSettings coincide = {BorrowDir::Prev, BorrowDir::Next, BorrowDir::Prev,
                                     BorrowDir::None};
    expectChord("coincident 2nd stays on top: close",
                buildBorrowedChord(c6, 72, VoicingType::Close, InversionType::Root, coincide),
                (const int[]){65, 67, 72, 72}, 4);
    expectChord("coincident 2nd stays on top: drop2",
                buildBorrowedChord(c6, 72, VoicingType::Drop2, InversionType::Root, coincide),
                (const int[]){60, 65, 67, 72}, 4);
    expectChord("coincident 2nd stays on top: drop2&4",
                buildBorrowedChord(c6, 72, VoicingType::Drop2_4, InversionType::Root, coincide),
                (const int[]){53, 60, 67, 72}, 4);
  }

  // buildDegreeChord re-voices a fixed degree with the pressed note on top: degree 0 of
  // C6 (C E G A) with A4 on top is C4 E4 G4 A4, with no re-derivation of the degree.
  expectChord("degree chord: A4 on degree 0 of C6",
              buildDegreeChord(c6, 0, 69, VoicingType::Close, kNoBorrow),
              (const int[]){60, 64, 67, 69}, 4);
  expectChord("degree chord: borrowed degree 0 with B4 on top",
              buildDegreeChord(c6, 0, 71, VoicingType::Close,
                               (BorrowSettings){BorrowDir::None, BorrowDir::Next,
                                                BorrowDir::Next}),
              (const int[]){60, 64, 68, 71}, 4);

  // --- the override (revert) ------------------------------------------------------------
  // Borrow the 3rd top note of C E G A from the previous chord: E becomes D, so A4 on
  // top of degree 0 sounds C4 D4 G4 A4.
  {
    const BorrowSettings thirdPrev = {BorrowDir::Prev, BorrowDir::None, BorrowDir::None};
    expectChord("3rd borrowed prev: A4 on top of C6",
                buildBorrowedChord(c6, 69, VoicingType::Close, InversionType::Root, thirdPrev),
                (const int[]){60, 62, 67, 69}, 4);
  }

  // buildOverrideChord swaps the borrowed voices back in place: pressing E4 (the
  // un-borrowed 3rd-top note) while A4 is the top gives C4 E4 G4 A4 -- only D4 moves.
  expectChord("override: E4 under A4 on degree 0",
              buildOverrideChord(c6, 0, 69, 64, VoicingType::Close, InversionType::Root),
              (const int[]){60, 64, 67, 69}, 4);
  // The 4th voice reverts in place too: pressing C4 (the un-borrowed 4th) under A4
  // with the 4th borrowed next swaps the borrowed D4 back to C4.
  expectChord("override: C4 under A4 on degree 0 (4th borrowed next)",
              buildOverrideChord(c6, 0, 69, 60, VoicingType::Close, InversionType::Root),
              (const int[]){60, 64, 67, 69}, 4);
  // Pressing the un-borrowed top (A4 under the borrowed top B4) takes the top itself.
  expectChord("override: A4 under B4 on degree 0",
              buildOverrideChord(c6, 0, 71, 69, VoicingType::Close, InversionType::Root),
              (const int[]){60, 64, 67, 69}, 4);
  // The override is in place: a cancel note struck an octave away reverts the chord
  // where it was triggered, not where the note was struck.
  expectChord("override: A3 under B4 reverts in place",
              buildOverrideChord(c6, 0, 71, 57, VoicingType::Close, InversionType::Root),
              (const int[]){60, 64, 67, 69}, 4);
  // Same for a prev-borrowed top: the un-borrowed top lands above the borrowed one,
  // wherever the cancel note was struck.
  expectChord("override: C4 over B4 on degree 2 reverts in place",
              buildOverrideChord(c6, 2, 71, 60, VoicingType::Close, InversionType::Root),
              (const int[]){64, 67, 69, 72}, 4);
  // Pressing the un-borrowed 2nd-top note (G4) under the borrowed top: G4 stays put, the
  // borrowed top B4 lands on A4.
  expectChord("override: G4 under B4 on degree 0",
              buildOverrideChord(c6, 0, 71, 67, VoicingType::Close, InversionType::Root),
              (const int[]){60, 64, 67, 69}, 4);
  // The voicing in force at trigger time applies to the override too.
  expectChord("override with drop2",
              buildOverrideChord(c6, 0, 69, 64, VoicingType::Drop2, InversionType::Root),
              (const int[]){55, 60, 64, 69}, 4);
  // A press that is not an un-borrowed voice of the degree, or not below the top, reverts
  // nothing.
  expectTrue("override: F# is not an un-borrowed voice",
             buildOverrideChord(c6, 0, 69, 65, VoicingType::Close, InversionType::Root).count == 0);
  expectTrue("override: press not below the top",
             buildOverrideChord(c6, 0, 69, 71, VoicingType::Close, InversionType::Root).count == 0);

  // When the top is borrowed from the previous chord, the un-borrowed top sits ABOVE
  // the borrowed one: pressing it over the trigger key reverts the borrow too.
  // Degree 2 of C6 is E G A C; with the top borrowed prev its top is B, so B4
  // triggers E4 G4 A4 B4 and pressing C5 over it reverts to E4 G4 A4 C5.
  expectChord("override above the top: C5 over B4 on degree 2",
              buildOverrideChord(c6, 2, 71, 72, VoicingType::Close, InversionType::Root),
              (const int[]){64, 67, 69, 72}, 4);
  expectTrue("override: press at the trigger key reverts nothing",
             buildOverrideChord(c6, 2, 71, 71, VoicingType::Close, InversionType::Root).count == 0);
  // A middle un-borrowed voice above the trigger key is not a cancel note.
  // The engine does not judge the pressed note's position relative to the chord's top
  // (the plugin does): it still reverts in place.
  expectChord("override: in place even when the press is above the top",
              buildOverrideChord(c6, 2, 71, 79, VoicingType::Close, InversionType::Root),
              (const int[]){64, 67, 69, 72}, 4);

  // --- inversion ---------------------------------------------------------------
  // Inversion re-rotates the borrowed chord within its octave (root position is
  // 1 2 3 4, 1st is 2 3 4 1, ...), and the trigger key then matches the inverted
  // chord's top note. C major 6th, no borrow: degree 0 is C E G A.
  expectChord("inversion root: A4 on top of degree 0",
              buildBorrowedChord(c6, 69, VoicingType::Close, InversionType::Root, kNoBorrow),
              (const int[]){60, 64, 67, 69}, 4);
  // 1st inversion: the root (C) is the new top, so C4 now triggers the degree: E3 G3 A3 C4.
  {
    int degree = -1;
    expectChord("inversion 1st: C4 on top of degree 0",
                buildBorrowedChord(c6, 60, VoicingType::Close, InversionType::First, kNoBorrow,
                                   &degree),
                (const int[]){52, 55, 57, 60}, 4);
    expectTrue("inversion 1st: degree 0 from its own root", degree == 0);
  }
  // 2nd inversion: the 2nd (E) is the new top: G3 A3 C4 E4.
  expectChord("inversion 2nd: E4 on top of degree 0",
              buildBorrowedChord(c6, 64, VoicingType::Close, InversionType::Second, kNoBorrow),
              (const int[]){55, 57, 60, 64}, 4);
  // 3rd inversion: the 3rd (G) is the new top: A3 C4 E4 G4.
  expectChord("inversion 3rd: G4 on top of degree 0",
              buildBorrowedChord(c6, 67, VoicingType::Close, InversionType::Third, kNoBorrow),
              (const int[]){57, 60, 64, 67}, 4);
  // The old trigger keys hit other degrees: root position, A4 triggered degree 0;
  // in 1st inversion A4 triggers degree 6, whose root-position stack is A C E G:
  // C4 E4 G4 A4.
  {
    int degree = -1;
    expectChord("inversion 1st: A4 now triggers degree 6",
                buildBorrowedChord(c6, 69, VoicingType::Close, InversionType::First, kNoBorrow,
                                   &degree),
                (const int[]){60, 64, 67, 69}, 4);
    expectTrue("inversion 1st: A4 is degree 6", degree == 6);
  }

  // The design.md example: C major 6th, top borrowed from the next, drop2, 2nd
  // inversion. Degree 0 borrowed is C E G B; inverted it is G B C E, so E5
  // triggers it -- G3 B4 C5 E5, and drop2 moves the C5 down: C4 G4 B4 E5.
  {
    const BorrowSettings topNext = {BorrowDir::None, BorrowDir::None, BorrowDir::Next};
    expectChord("2nd inversion + top borrowed next + drop2: E5",
                buildBorrowedChord(c6, 76, VoicingType::Drop2, InversionType::Second, topNext),
                (const int[]){60, 67, 71, 76}, 4);
    // The same press in root position triggers degree 3's borrowed stack
    // (F Ab B E, the top borrowed from degree 4): F4 Ab4 B4 E5.
    expectChord("root position + top borrowed next: E5 triggers degree 3",
                buildBorrowedChord(c6, 76, VoicingType::Close, InversionType::Root, topNext),
                (const int[]){65, 68, 71, 76}, 4);
  }

  // The override follows the inversion in force: borrow the top from the next
  // (C E G B), 2nd inversion, triggered on E5 (G4 B4 C5 E5). Pressing A4 (the
  // un-borrowed top) reverts to the un-borrowed stack inverted the same way, at the
  // trigger key's octave: G4 A4 C5 E5.
  {
    expectChord("override 2nd inversion: A4 under E5 on degree 0",
                buildOverrideChord(c6, 0, 76, 69, VoicingType::Close, InversionType::Second),
                (const int[]){67, 69, 72, 76}, 4);
    // Root inversion triggers the degree from its borrowed top (B4); the same cancel
    // press reverts in the root position, the un-borrowed top A landing on top: the
    // classic in-place revert C4 E4 G4 A4.
    expectChord("override root inversion: A4 under B4 on degree 0",
                buildOverrideChord(c6, 0, 71, 69, VoicingType::Close, InversionType::Root),
                (const int[]){60, 64, 67, 69}, 4);
  }

  // --- contrary motion ---------------------------------------------------------
  // The contrary note walks down the scale by the number of scale steps between the
  // session key and the pressed key, starting from the session chord's bottom note,
  // so it is always an in-scale note.

  // The combination, key 0: C C# Eb E F G A Bb. A4's chord is C4 Eb4 F4 A4, bottom
  // C4; Bb4 is one scale step up, so the contrary note is Bb3.
  {
    expectTrue("contrary combo: Bb4 over A4 session", contraryNote(dc, 69, 60, 70) == 58);
    // A4 -> E5 is five scale steps (A Bb C C# Eb E): five down from C4 is E3.
    expectTrue("contrary combo: E5 over A4 session", contraryNote(dc, 69, 60, 76) == 52);
  }

  // C major 6th dim, close voicing, no borrow: A4's chord is C4 E4 G4 A4, bottom C4.
  // The scale is C D E F G Ab A B: A4 -> B4 is one scale step (A, B), and one step
  // down from C4 is B3, so pressing B4 over the session adds B3 below the chord.
  {
    expectTrue("contrary: B4 over A4 session", contraryNote(c6, 81, 72, 83) == 71);
    // A4 -> C5 is two scale steps (A, B, C): two steps down from C4 is A3.
    expectTrue("contrary: C5 over A4 session", contraryNote(c6, 81, 72, 84) == 69);
    // A4 -> A5 is a full cycle of eight steps: the bottom note an octave down.
    expectTrue("contrary: A5 over A4 session is a full cycle", contraryNote(c6, 81, 72, 93) == 60);
  }

  // The same session in Drop2&4: A4's chord is C3 G3 E4 A4, bottom C3 (the dropped C).
  {
    expectTrue("contrary drop: B4 over A4 session", contraryNote(c6, 81, 60, 83) == 59);
    expectTrue("contrary drop: C5 over A4 session", contraryNote(c6, 81, 60, 84) == 57);
  }

  // With the top and 2nd borrowed from the next, A4's chord is B2 G3 D4 A4, bottom B2.
  {
    // A4 -> C5 is two steps down from B2: A2, Ab2.
    expectTrue("contrary borrowed: C5 over A4 session", contraryNote(c6, 81, 59, 84) == 56);
    // A4 -> D5 is three steps down from B2: A2, Ab2, G2.
    expectTrue("contrary borrowed: D5 over A4 session", contraryNote(c6, 81, 59, 86) == 55);
  }

  // No contrary note without one.
  {
    expectTrue("contrary: press at the session key", contraryNote(c6, 81, 72, 81) == -1);
    expectTrue("contrary: press below the session key", contraryNote(c6, 81, 72, 79) == -1);
    expectTrue("contrary: out-of-scale press", contraryNote(c6, 81, 72, 85) == -1);
    expectTrue("contrary: out-of-scale session key", contraryNote(c6, 85, 72, 88) == -1);
    expectTrue("contrary: keys out of range", contraryNote(c6, 128, 72, 83) == -1);
    expectTrue("contrary: walk runs below key 0", contraryNote(c6, 69, 2, 72) == -1);
  }

  // The walk follows the selection's scale: A minor 6th (A B C D E F F# G#), A4's
  // stack is C4 E4 G#4 A4, bottom C4. A4 -> C5 is two scale steps (A, B, C): two
  // steps down from C4 in this scale (B3, then A3) is A3.
  {
    expectTrue("contrary: follows the scale (minor 6th)", contraryNote(am6, 81, 72, 84) == 69);
  }

  // The walk also follows the selection's key, not the family's C-rooted scale:
  // D major 6th (D E F# G A Bb B C), D4's stack is F#3 A3 B3 D4, bottom F#3.
  // D4 -> E4 is one scale step; one step down from F#3 in THIS scale is E3 (F is
  // out of the D scale, even though it is in the C-rooted one).
  const ScaleSelection d6 = {ScaleFamily::Major6, 2};
  {
    expectTrue("contrary: follows the key (D major 6th, E4)", contraryNote(d6, 62, 54, 64) == 52);
    // D4 -> G4 is three scale steps (D, E, F#, G): three down from F#3 is E3, D3, C2.
    expectTrue("contrary: follows the key (D major 6th, G4)", contraryNote(d6, 62, 54, 67) == 49);
    // F is out of the D scale: no contrary note.
    expectTrue("contrary: out-of-scale press (D major 6th, F4)", contraryNote(d6, 62, 54, 65) == -1);
  }

  // --- the recorded custom scale -------------------------------------------------
  // A Lydian-ish scale: C D D# E F G G# B (the 8 pitch classes in the mask).
  const uint16_t lydianMask = mask({0, 2, 3, 4, 5, 7, 8, 11});
  const ScaleSelection custom = {ScaleFamily::Custom, 0, lydianMask};

  expectTrue("custom: root is the lowest recorded class", rootPcOf(custom) == 0);
  expectTrue("custom: offsets are ascending",
             ([&] {
                int off[kScaleNoteCount];
                if (!offsetsFor(custom, off)) return false;
                for (int i = 0; i + 1 < kScaleNoteCount; ++i)
                  if (off[i] >= off[i + 1]) return false;
                return true;
              })());
  expectTrue("custom: absolute pitch classes",
             absolutePitchClasses(custom) == lydianMask);
  expectTrue("custom: 8 offsets",
             ([&] {
                int off[kScaleNoteCount];
                return offsetsFor(custom, off) && off[0] == 0 && off[7] == 11;
              })());

  // Degrees 0 and 2 stack exactly like the built-in skip-2 rule: degree 0 is
  // C D# F G#, degree 2 the same notes with the degree-2 root on top.
  {
    int classes[kStackedChordNotes];
    rootPositionChordClasses(custom, 0, classes);
    expectTrue("custom: degree 0 stack = C D# F G#",
               classes[0] == 0 && classes[1] == 3 && classes[2] == 5 && classes[3] == 8);
    rootPositionChordClasses(custom, 2, classes);
    expectTrue("custom: degree 2 stack = D# F G# C",
               classes[0] == 3 && classes[1] == 5 && classes[2] == 8 && classes[3] == 0);
  }

  // Trigger at E4 (pc 4): which degree matches? Its top class is 4: degree 4. The
  // stack is E G G# C -- voiced E4 on top: G#3 B3? -- so check the top and the set.
  {
    int degree = -1;
    const Chord chord =
        buildBorrowedChord(custom, 64, VoicingType::Close, InversionType::Root, kNoBorrow, &degree);
    expectTrue("custom: E4 triggers", degree == 5 && chord.count == 4);
    expectTrue("custom: E4 on top",
               chord.count == 4 && chord.notes[0] == 55 && chord.notes[1] == 59 &&
                   chord.notes[2] == 62 && chord.notes[3] == 64);
  }

  // Out-of-scale trigger: Bb4 (pc 10, not in the scale) passes through.
  {
    int degree = -1;
    const Chord chord =
        buildBorrowedChord(custom, 70, VoicingType::Close, InversionType::Root, kNoBorrow, &degree);
    expectTrue("custom: Bb4 passes through", chord.count == 0);
  }

  // Building from an empty mask: nothing stacks.
  {
    const ScaleSelection empty = {ScaleFamily::Custom, 0, 0};
    expectTrue("custom: empty mask -- offsets fail", ([&] {
      int off[kScaleNoteCount];
      return !offsetsFor(empty, off);
    })());
    expectTrue("custom: empty mask -- chord fails",
               buildStackedChord(empty, 60, VoicingType::Close).count == 0);
    // borrowedChordClasses must zero-fill (not return uninitialised entries)
    // when offsetsFor fails, and likewise for out-of-range degrees.
    int classes[kStackedChordNotes] = {99, 99, 99, 99};
    borrowedChordClasses(empty, 0, kNoBorrow, classes);
    expectTrue("borrowed: empty custom mask zero-fills",
               classes[0] == 0 && classes[1] == 0 && classes[2] == 0 && classes[3] == 0);
    const ScaleSelection c6 = {ScaleFamily::Major6, 0, 0};
    classes[0] = classes[1] = classes[2] = classes[3] = 99;
    borrowedChordClasses(c6, 8, kNoBorrow, classes);
    expectTrue("borrowed: degree 8 zero-fills (no clamp to degree 0)",
               classes[0] == 0 && classes[1] == 0 && classes[2] == 0 && classes[3] == 0);
    classes[0] = classes[1] = classes[2] = classes[3] = 99;
    borrowedChordClasses(c6, -1, kNoBorrow, classes);
    expectTrue("borrowed: degree -1 zero-fills", classes[0] == 0 && classes[3] == 0);
    // invertedChordClasses propagates the zero-fill instead of stale values.
    int inv[kStackedChordNotes] = {99, 99, 99, 99};
    invertedChordClasses(empty, 0, kNoBorrow, InversionType::Root, inv);
    expectTrue("inverted: empty custom mask zero-fills", inv[0] == 0 && inv[3] == 0);
    // A valid degree agrees with rootPositionChordClasses when no borrow is set.
    int borrowed[kStackedChordNotes], root[kStackedChordNotes];
    borrowedChordClasses(c6, 2, kNoBorrow, borrowed);
    rootPositionChordClasses(c6, 2, root);
    expectTrue("borrowed: no borrow matches root position",
               borrowed[0] == root[0] && borrowed[1] == root[1] && borrowed[2] == root[2] &&
                   borrowed[3] == root[3]);
  }

  // Contrary motion runs against the recorded scale: session C4 (60), bottom C3 (48),
  // press C5 (72). C4 up to C5 is 8 scale steps, so the walk from the bottom goes
  // 8 scale notes down: C3 -> B2 -> G#2 -> G2 -> F2 -> E2 -> D#2 -> D2 -> C2 (36).
  {
    const int n = contraryNote(custom, 60, 48, 72);
    expectTrue("custom: contrary note walks the recorded scale (C2)", n == 36);
  }

  if (failures)
  {
    printf("\n%d test(s) failed\n", failures);
    return 1;
  }
  printf("all chord engine tests passed\n");
  return 0;
}
