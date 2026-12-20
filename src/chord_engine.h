// Barry Harris's stacked diminished scales plus the combination-of-diminished scale.
//
// Free of any plugin API types so it can be unit tested on its own.
#pragma once

#include <cstdint>

namespace bhl
{

// The chord scales of the Barry Harris method, plus the combination of two diminished
// chords and a recorded custom scale. Each is an eight-note scale; stacked one note at
// a time (skipping a note between voices) it yields 4-note chords. The combined and
// custom scales follow the same rule: the degrees are the eight scale notes, the stack
// at degree d is the degrees d, d+2, d+4, d+6 mod 8 (the Barry Harris stack). For the
// built-in families and DimComb the built-in table carries the family's offsets; the
// custom scale carries its 8 pitch classes in ScaleSelection (the root is the lowest
// recorded class).
enum class ScaleFamily : int
{
  Major6 = 0,
  Minor6,
  Seven,
  SevenB5,
  DimComb,
  Custom,  // Recorded 8-note scale; the pitch classes ride in ScaleSelection.
  Count
};

// How a trigger chord is stacked. `Close` is close position with the pressed note
// as the top note of the chord. The drop voicings use the same stack but move
// specific voices, counted from the top, down an octave: `Drop2` moves the second
// voice, `Drop3` the third, `Drop2_4` the second and fourth.
enum class VoicingType : int
{
  Close = 0,
  Drop2 = 1,
  Drop3 = 2,
  Drop2_4 = 3,
  Count
};

// How a stacked chord is rotated within its octave, by which of its four voices, the
// order of the voices counting from the root (NOT a scale degree), becomes the new
// root: Root is root position (1 2 3 4), First makes the 2nd voice the new root
// (2 3 4 1, the 1st an octave up), and so on. Inversion is applied to the borrowed
// chord, before voicing: the trigger key then matches the inverted chord's top note.
enum class InversionType : int
{
  Root = 0,
  First = 1,
  Second = 2,
  Third = 3,
  Count
};

static constexpr int kScaleNoteCount = 8;
static constexpr int kStackedChordNotes = 4;

struct Chord
{
  int notes[kStackedChordNotes] = {};
  int count = 0;
};

// Semitone offsets of the family's eight-note scale, relative to its root.
const int *scaleOffsets(ScaleFamily family);


// The eight pitch classes of the family's scale, as a 12-bit mask relative to pc 0 (C).
uint16_t scalePitchClasses(ScaleFamily family);

// The 4-note chord that belongs to the family, as pitch classes relative to its root
// (e.g. {0, 4, 7, 9} for major 6th). For the combination family the even-degree chord,
// which is itself a diminished chord.
uint16_t namedChordPitchClasses(ScaleFamily family);

// The diminished chord shared by all four families, as pitch classes relative to its
// own root: {0, 3, 6, 9}.
uint16_t dimChordPitchClasses(int rootPc);

// The scale that a set of pressed notes identifies. DimComb selections always use key
// pitch classes 0..2 (the three distinct combinations).
struct ScaleSelection
{
  ScaleFamily family = ScaleFamily::Major6;
  int keyPc = 0;  // Pitch class of the family root.
  // Pitch classes of the recorded scale (8 bits set) for ScaleFamily::Custom; ignored
  // for the built-in families, and 0 when the custom scale is not yet recorded.
  uint16_t customMask = 0;
};

// The eight offsets of the selection's scale (ascending, relative to the key) for
// `out`, or false when the selection cannot be stacked -- an empty custom mask in
// particular. Built-in families copy the static table; custom scales derive the
// offsets from the recorded mask (root = the lowest recorded class).
bool offsetsFor(const ScaleSelection &sel, int out[kScaleNoteCount]);

// The scale's absolute pitch classes as a 12-bit mask (the family rotated by its key;
// the recorded mask as-is for a custom scale).
uint16_t absolutePitchClasses(const ScaleSelection &sel);

// The scale's key (root) pitch class: the family key for built-in scales, the lowest
// recorded class for a custom scale.
int rootPcOf(const ScaleSelection &sel);

// Identifies the scale from a 12-bit mask of held pitch classes.
//
// Matching is tiered. First, a full diminished chord plus one or more extra notes:
// when the extras all belong to exactly one of the other two diminished chords, the
// combination of the two (ScaleFamily::DimComb) is selected uniquely; a full dim chord
// alone, or extras spanning more than one other dim chord, select nothing. Second, a
// named chord rooted at the lowest pressed class; third, a named chord at any key --
// families in preference order (major 6th > minor 6th > 7th > 7th ♭5) within each
// tier. Returns false when the mask matches no scale; in that case *out is left as it
// was, so the caller keeps the last valid selection.
bool selectScale(uint16_t pitchClassMask, ScaleSelection *out);

// The stacked chord of the selected scale in the requested voicing, with `topKey`
// as its top note and no borrowing or inversion: the equivalent of
// buildBorrowedChord with kNoBorrow and InversionType::Root. Returns a chord of
// count 0 if the note is not in the scale; voices that fall outside 0..127 are
// dropped rather than wrapped.
Chord buildStackedChord(const ScaleSelection &sel, int topKey, VoicingType voicing);

// "major 6th dim", "combination of diminished", for the interface.
const char *scaleFamilyName(ScaleFamily family);
// "Cdim+C#dim", "C#dim+Ddim", "Cdim+Ddim": the two dim chords of a combination
// selection, named in ascending root order (key mod 3 picks the pair).
const char *dimCombPairName(int keyPc);
// "6dim", "m6dim", "7dim", "7♭5dim", "dim+dim", for a button.
const char *scaleFamilyShortName(ScaleFamily family);
// "Close", "Drop2", "Drop3", "Drop2&4", for a voicing button.
const char *voicingTypeName(VoicingType voicing);

// One borrow switch's state: a voice of the chord is replaced by the corresponding
// voice of the adjacent chord in the scale, one scale degree below (Prev) or above
// (Next) it. None leaves the voice as is.
enum class BorrowDir : int
{
  None = 0,
  Prev = 1,
  Next = 2,
  Count
};

// The borrow switches for the four voices of a chord. Borrowing transforms the
// stacked chords of a scale into new chords; the trigger rules then apply against
// the transformed chords.
struct BorrowSettings
{
  BorrowDir third = BorrowDir::None;   // Third voice from the top.
  BorrowDir second = BorrowDir::None;  // Second voice from the top.
  BorrowDir top = BorrowDir::None;     // Top voice.
  BorrowDir fourth = BorrowDir::None;  // Fourth voice from the top (the bottom).
};

static constexpr BorrowSettings kNoBorrow = BorrowSettings();

// The root-position stack of degree `degree` of the selection's scale (degree 0 is
// the scale's root), as pitch classes ascending: [root, 3rd, 5th, 7th], the 7th being
// the chord's top note. Even degrees are the family's chord in inversion; odd degrees
// are the diminished chord in inversion.
void rootPositionChordClasses(const ScaleSelection &sel, int degree, int classes[4]);

// The root-position stack of degree `degree` after the borrow switches are applied,
// in the same layout. A borrowed voice may share a pitch class with another voice.
// Like rootPositionChordClasses, an out-of-range degree or a selection with no
// offsets (e.g. an empty custom mask) zero-fills all four entries.
void borrowedChordClasses(const ScaleSelection &sel, int degree, const BorrowSettings &borrow,
                          int classes[4]);

// The borrowed stack of degree `degree` after the inversion is applied: the voices
// are rotated within the octave so that voice `inversion` (0 = root) becomes the new
// root. The last class is the inverted chord's top note, what the trigger key
// matches.
void invertedChordClasses(const ScaleSelection &sel, int degree, const BorrowSettings &borrow,
                          InversionType inversion, int classes[4]);

// The chord the trigger key `topKey` sounds: the degree whose inverted top note has
// topKey's pitch class (the named chord's degrees are preferred over the diminished
// chord's), stacked with topKey on top and voiced. *outDegree, when non-null,
// receives that degree; -1 when nothing matched (chord count 0).
Chord buildBorrowedChord(const ScaleSelection &sel, int topKey, VoicingType voicing,
                         InversionType inversion, const BorrowSettings &borrow,
                         int *outDegree = nullptr);

// The chord of a fixed degree with `topKey` as its top note: the degree's root-position
// stack, borrowed and voiced. The degree's own top class sits on topKey when it equals
// topKey's pitch class, as it does for a freshly triggered chord; otherwise all four
// classes sit strictly below, which is how a held chord is re-voiced when the user
// releases the note that cancelled its borrowing.
Chord buildDegreeChord(const ScaleSelection &sel, int degree, int topKey, VoicingType voicing,
                       const BorrowSettings &borrow);

// The un-borrowed form of a held chord, re-voiced in place. `triggerKey` is the chord's
// top as it was triggered (its pitch class is the borrowed, inverted top's) and
// `pressKey` is an un-borrowed note of the degree that the user pressed. The pressed
// note only selects the revert: the chord becomes the un-borrowed stack, inverted the
// same way, at the trigger key's octave -- every voice where the borrowed form had it,
// the inverted top on the side it belongs to -- so the chord keeps the octave it was
// triggered in. Returns a chord of count 0 when the pressed note is not one of the
// degree's un-borrowed voices; judging the pressed note's position relative to the
// chord's top is the caller's job.
Chord buildOverrideChord(const ScaleSelection &sel, int degree, int triggerKey, int pressKey,
                         VoicingType voicing, InversionType inversion);

// True when pc is one of degree `degree`'s un-borrowed classes, for a voice whose
// borrow switch is active -- pressing that note cancels the chord's borrowing.
bool isCancelledBorrowVoice(const ScaleSelection &sel, int degree, int pc,
                            const BorrowSettings &borrow);

// Contrary motion: the additional note to sound when `pressKey` is pressed above the
// key that started the contrary-motion session (`sessionKey`). The offset is the
// number of scale steps between the session key and the pressed key, in the
// selection's scale (the family's offsets at its key); the note is found by walking
// that many steps down that scale from `bottomKey`, the session chord's bottom note
// (its dropped bottom for drop voicings). Walking the scale guarantees the result is
// always an in-scale note. Returns -1 when no contrary note is produced: either key
// outside 0..127, either not in the scale, the press not above the session key, or
// the walk running below key 0.
int contraryNote(const ScaleSelection &sel, int sessionKey, int bottomKey, int pressKey);

// "None", "Prev", "Next", for a borrow button.
const char *borrowDirName(BorrowDir dir);
// "Root", "1st", "2nd", "3rd", for an inversion button.
const char *inversionTypeName(InversionType inversion);

}  // namespace bhl
