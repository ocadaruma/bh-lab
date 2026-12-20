#include "chord_engine.h"

#include <algorithm>

namespace bhl
{

namespace
{

struct FamilyDef
{
  const char *name;
  const char *shortName;
  int offsets[kScaleNoteCount];
  int named[kStackedChordNotes];  // The even-degree chord, as intervals from the key.
};

// The built-in families' C-root chord scales. The first four are the Barry Harris
// method (see design.md); `named` is the 4-note chord that belongs to the family, and
// the odd degrees hold the diminished chord rooted two semitones above the key (one
// semitone in DimComb's case). The last is the combination of two diminished chords:
// its even degrees hold the dim chord at the key, its odd degrees the dim chord one
// semitone above, so keys 0, 1 and 2 give the three distinct combinations.
// The built-in families are indices 0..DimComb; the custom family (ScaleFamily::Custom)
// is deliberately not in this table.
constexpr FamilyDef kFamilies[static_cast<int>(ScaleFamily::Custom)] = {
    {"major 6th dim", "6dim",    {0, 2, 4, 5, 7, 8, 9, 11},  {0, 4, 7, 9}},
    {"minor 6th dim", "m6dim",   {0, 2, 3, 5, 7, 8, 9, 11},  {0, 3, 7, 9}},
    {"7th dim",       "7dim",    {0, 2, 4, 5, 7, 8, 10, 11}, {0, 4, 7, 10}},
    {"7th ♭5 dim",    "7♭5dim",  {0, 2, 4, 5, 6, 8, 10, 11}, {0, 4, 6, 10}},
    {"combination of diminished", "dim+dim", {0, 1, 3, 4, 6, 7, 9, 10}, {0, 3, 6, 9}},
};

constexpr int kDimIntervals[kStackedChordNotes] = {0, 3, 6, 9};

static_assert(sizeof(kFamilies) / sizeof(kFamilies[0]) == static_cast<size_t>(ScaleFamily::Custom),
              "family table out of sync with the enum");

constexpr const char *kVoicingNames[static_cast<int>(VoicingType::Count)] = {
    "Close", "Drop2", "Drop3", "Drop2&4"};

static_assert(sizeof(kVoicingNames) / sizeof(kVoicingNames[0]) ==
                  static_cast<size_t>(VoicingType::Count),
              "voicing table out of sync with the enum");

constexpr const char *kInversionNames[static_cast<int>(InversionType::Count)] = {
    "Root", "1st", "2nd", "3rd"};

static_assert(sizeof(kInversionNames) / sizeof(kInversionNames[0]) ==
                  static_cast<size_t>(InversionType::Count),
              "inversion table out of sync with the enum");

bool inRange(int v, int count)
{
  return v >= 0 && v < count;
}

// A 12-bit pitch class mask shifted by `by` semitones.
uint16_t rotateMask(uint16_t mask, int by)
{
  by %= 12;
  if (by < 0) by += 12;
  return static_cast<uint16_t>(((mask << by) | (mask >> (12 - by))) & 0xfff);
}

uint16_t maskOfIntervals(const int *intervals, int count)
{
  uint16_t mask = 0;
  for (int i = 0; i < count; ++i) mask |= 1u << (intervals[i] % 12);
  return mask;
}

// The family's 4-note chord at a given root, as a pitch class mask.
// The lowest set class of the mask: the lowest pressed pitch class. 0 for an empty mask.
int lowestClass(uint16_t mask)
{
  for (int p = 0; p < 12; ++p)
    if ((mask >> p) & 1u) return p;
  return 0;
}

// The built-in families are indices 0..DimComb; the custom family lives outside the
// table and is handled separately.
bool isBuiltIn(int f)
{
  return f >= 0 && f <= static_cast<int>(ScaleFamily::DimComb);
}

// The 8 offsets of a custom scale (the recorded pitch classes), ascending, relative
// to the lowest recorded class: the root. Requires exactly 8 bits set.
bool customOffsets(uint16_t mask, int out[kScaleNoteCount])
{
  const uint16_t m = mask & 0xfff;
  int count = 0;
  for (int pc = 0; pc < 12; ++pc)
    if ((m >> pc) & 1u) ++count;
  if (count != kScaleNoteCount) return false;

  const int root = lowestClass(m);
  int i = 0;
  for (int pc = 0; pc < 12; ++pc)
    if ((m >> pc) & 1u) out[i++] = pc - root;
  return true;
}

uint16_t namedMaskAt(ScaleFamily family, int rootPc)
{
  const int f = static_cast<int>(family);
  if (!isBuiltIn(f)) return 0;
  const FamilyDef &def = kFamilies[f];
  return rotateMask(maskOfIntervals(def.named, kStackedChordNotes), rootPc % 12);
}

// True when every pressed class is in the chord.
bool covers(uint16_t mask, uint16_t chord)
{
  return (mask & chord) == mask;
}

}  // namespace

const int *scaleOffsets(ScaleFamily family)
{
  const int f = static_cast<int>(family);
  return isBuiltIn(f) ? kFamilies[f].offsets : nullptr;
}

uint16_t scalePitchClasses(ScaleFamily family)
{
  const int f = static_cast<int>(family);
  return isBuiltIn(f) ? maskOfIntervals(kFamilies[f].offsets, kScaleNoteCount) : 0;
}

bool offsetsFor(const ScaleSelection &sel, int out[kScaleNoteCount])
{
  const int f = static_cast<int>(sel.family);
  if (f == static_cast<int>(ScaleFamily::Custom))
    return customOffsets(sel.customMask, out);
  if (!isBuiltIn(f)) return false;
  for (int i = 0; i < kScaleNoteCount; ++i) out[i] = kFamilies[f].offsets[i];
  return true;
}

int rootPcOf(const ScaleSelection &sel)
{
  const int f = static_cast<int>(sel.family);
  if (f == static_cast<int>(ScaleFamily::Custom))
  {
    const uint16_t m = sel.customMask & 0xfff;
    return m ? lowestClass(m) : 0;
  }
  return isBuiltIn(f) ? sel.keyPc : 0;
}

uint16_t absolutePitchClasses(const ScaleSelection &sel)
{
  const int f = static_cast<int>(sel.family);
  if (f == static_cast<int>(ScaleFamily::Custom)) return sel.customMask & 0xfff;
  if (!isBuiltIn(f)) return 0;
  return rotateMask(maskOfIntervals(kFamilies[f].offsets, kScaleNoteCount), sel.keyPc);
}

uint16_t namedChordPitchClasses(ScaleFamily family)
{
  const int f = static_cast<int>(family);
  return isBuiltIn(f) ? maskOfIntervals(kFamilies[f].named, kStackedChordNotes) : 0;
}

uint16_t dimChordPitchClasses(int rootPc)
{
  return rotateMask(maskOfIntervals(kDimIntervals, kStackedChordNotes), rootPc % 12);
}

bool selectScale(uint16_t pitchClassMask, ScaleSelection *out)
{
  if (!out || !pitchClassMask) return false;

  // 0. The combination of two diminished chords: the held notes contain a full dim
  // chord, plus one or more extras. The three distinct dim chords partition the twelve
  // pitch classes, so every extra belongs to exactly one of them: when all extras
  // belong to one other dim chord, the combination is selected uniquely; a full dim
  // chord alone, or extras spanning two other dim chords, select nothing (no
  // fallback). The key is the unique one of 0..2 whose two chords are the pair.
  {
    const uint16_t dim3[3] = {dimChordPitchClasses(0), dimChordPitchClasses(1),
                              dimChordPitchClasses(2)};
    int full = -1;
    for (int i = 0; i < 3; ++i)
      if ((pitchClassMask & dim3[i]) == dim3[i]) { full = i; break; }
    if (full >= 0)
    {
      const uint16_t extra = static_cast<uint16_t>(pitchClassMask & ~dim3[full]);
      int other = -1;
      if (extra)
        for (int i = 0; i < 3; ++i)
          if (i != full && (extra & dim3[i]) == extra) { other = i; break; }
      if (other < 0) return false;

      out->family = ScaleFamily::DimComb;
      // dim@full and dim@other are adjacent in dim space; the key is the lower of the
      // pair counting in dim space: key = full when other is the next one up.
      out->keyPc = (other == (full + 1) % 3) ? full : other;
      return true;
    }
  }

  // 1. A named chord rooted at the lowest pressed note. The lowest pressed class is
  // the chord's root: a stacked chord is read from its bass note, and a partial press
  // is most informative with the root named. The combination family has no named
  // chord; it is only selected by the rule above. Families are tried in preference
  // order.
  const int minPc = lowestClass(pitchClassMask);
  const int count = static_cast<int>(ScaleFamily::Custom);
  for (int f = 0; f < count; ++f)
  {
    if (f == static_cast<int>(ScaleFamily::DimComb)) continue;
    if (covers(pitchClassMask, namedMaskAt(static_cast<ScaleFamily>(f), minPc)))
    {
      out->family = static_cast<ScaleFamily>(f);
      out->keyPc = minPc;
      return true;
    }
  }

  // 2. A named chord at any key.
  for (int f = 0; f < count; ++f)
  {
    if (f == static_cast<int>(ScaleFamily::DimComb)) continue;
    for (int keyPc = 0; keyPc < 12; ++keyPc)
    {
      if (covers(pitchClassMask, namedMaskAt(static_cast<ScaleFamily>(f), keyPc)))
      {
        out->family = static_cast<ScaleFamily>(f);
        out->keyPc = keyPc;
        return true;
      }
    }
  }

  return false;
}

Chord buildStackedChord(const ScaleSelection &sel, int topKey, VoicingType voicing)
{
  return buildBorrowedChord(sel, topKey, voicing, InversionType::Root, kNoBorrow);
}

// ---------------------------------------------------------------------------
// Borrowing
// ---------------------------------------------------------------------------

namespace
{

// The one-scale-degree shift a borrow direction applies: the adjacent chord in the
// scale, below or above.
int degreeShift(BorrowDir dir)
{
  switch (dir)
  {
    case BorrowDir::Prev: return -1;
    case BorrowDir::Next: return 1;
    default: return 0;
  }
}

// The root-position stack of degree `degree`: the four scale notes the Barry Harris
// stack walks, one note at a time skipping a note between voices -- the degree's own
// scale note, and the next three degrees along the scale, mod 8: [root, 3rd, 5th, 7th].
// The whole pipeline (borrowing, inversion, voicing, contrary motion) builds on these
// classes, so they are shared by the built-in families and the recorded custom scale.
void rootPositionStack(const ScaleSelection &sel, int degree, int classes[4])
{
  if (!inRange(degree, kScaleNoteCount))
  {
    classes[0] = classes[1] = classes[2] = classes[3] = 0;
    return;
  }
  int off[kScaleNoteCount];
  if (!offsetsFor(sel, off))
  {
    classes[0] = classes[1] = classes[2] = classes[3] = 0;
    return;
  }
  const int root = rootPcOf(sel);
  classes[0] = (root + off[degree]) % 12;
  classes[1] = (root + off[(degree + 2) % kScaleNoteCount]) % 12;
  classes[2] = (root + off[(degree + 4) % kScaleNoteCount]) % 12;
  classes[3] = (root + off[(degree + 6) % kScaleNoteCount]) % 12;
}

void applyDropVoicing(int voices[], int &count, VoicingType voicing);

// The stack built from four pitch classes with `topKey` on top and the requested
// voicing applied. Any voice sharing topKey's pitch class sounds on topKey itself: a
// borrowed voice may coincide with the top, in which case two voices sit on one key
// (the plugin's voice pool ref-counts the single physical note) and a drop voicing
// moves one of them like any other voice.
Chord stackWithVoicing(const int classes[4], int topKey, VoicingType voicing)
{
  Chord chord;
  if (topKey < 0 || topKey > 127) return chord;
  const int pc = topKey % 12;

  int voices[kStackedChordNotes] = {};
  int count = 0;
  for (int j = 0; j < kStackedChordNotes; ++j)
  {
    const int c = classes[j] % 12;
    const int voice = (c == pc) ? topKey : topKey - ((pc - c + 12) % 12);
    if (voice < 0 || voice > 127) continue;
    voices[count++] = voice;
  }

  applyDropVoicing(voices, count, voicing);

  std::sort(voices, voices + count);
  for (int i = 0; i < count; ++i) chord.notes[i] = voices[i];
  chord.count = count;
  return chord;
}

// Drop voicings move specific voices, counted from the top, down an octave. When the
// stack sits low, a moved voice falls below key 0 and is dropped rather than wrapped.
void applyDropVoicing(int voices[], int &count, VoicingType voicing)
{
  if (voicing == VoicingType::Close || count < 2) return;

  // Voice indices ordered by pitch, highest first.
  int order[kStackedChordNotes] = {};
  for (int i = 0; i < count; ++i) order[i] = i;
  std::sort(order, order + count,
            [&](int a, int b) { return voices[a] > voices[b]; });

  int dropPos[kStackedChordNotes] = {0, 1, 2, 3};
  int dropCount = 0;
  switch (voicing)
  {
    case VoicingType::Drop2:
      dropPos[0] = 1;
      dropCount = 1;
      break;  // 2nd from the top
    case VoicingType::Drop3: dropPos[0] = 2; dropCount = 1; break;  // 3rd from the top
    case VoicingType::Drop2_4:
      dropPos[0] = 1;
      dropPos[1] = 3;
      dropCount = 2;
      break;  // 2nd and 4th
    default: break;
  }

  bool removed[kStackedChordNotes] = {};
  for (int i = 0; i < dropCount; ++i)
  {
    const int idx = order[dropPos[i]];
    if (voices[idx] - 12 < 0)
      removed[idx] = true;
    else
      voices[idx] -= 12;
  }
  int kept = 0;
  for (int i = 0; i < count; ++i)
    if (!removed[i]) voices[kept++] = voices[i];
  count = kept;
}

}  // namespace

void rootPositionChordClasses(const ScaleSelection &sel, int degree, int classes[4])
{
  rootPositionStack(sel, degree, classes);
}

void borrowedChordClasses(const ScaleSelection &sel, int degree, const BorrowSettings &borrow,
                          int classes[4])
{
  // Zero-fill on every failure, matching rootPositionStack: callers such as
  // invertedChordClasses and buildDegreeChord read all four entries, so a
  // partial or stale result would leak into a chord. An out-of-range degree
  // is zero-filled too (not clamped to degree 0, as before): buildDegreeChord
  // rejects out-of-range degrees and rootPositionStack zero-fills them, so
  // clamping here would make the borrowed form silently disagree with both.
  classes[0] = classes[1] = classes[2] = classes[3] = 0;
  if (!inRange(degree, kScaleNoteCount)) return;
  int off[kScaleNoteCount];
  if (!offsetsFor(sel, off)) return;
  const int d = degree;

  int rootPos[kScaleNoteCount][kStackedChordNotes];
  for (int i = 0; i < kScaleNoteCount; ++i) rootPositionStack(sel, i, rootPos[i]);

  // Voice j (0..3 from the root) is taken from the chord one scale degree away when
  // its switch is set: the adjacent chord's voice in the same stack position.
  const int shift[kStackedChordNotes] = {degreeShift(borrow.fourth),
                                         degreeShift(borrow.third),
                                         degreeShift(borrow.second),
                                         degreeShift(borrow.top)};
  for (int j = 0; j < kStackedChordNotes; ++j)
    classes[j] = rootPos[(d + shift[j] + kScaleNoteCount) % kScaleNoteCount][j];
}

void invertedChordClasses(const ScaleSelection &sel, int degree, const BorrowSettings &borrow,
                          InversionType inversion, int classes[4])
{
  int borrowed[kStackedChordNotes] = {};
  borrowedChordClasses(sel, degree, borrow, borrowed);

  // Rotate the borrowed stack within its octave: the inverted stack's root is the
  // borrowed voice `inversion` (0 = root), the later voices wrap up an octave.
  const int inv =
      inRange(static_cast<int>(inversion), static_cast<int>(InversionType::Count))
          ? static_cast<int>(inversion)
          : 0;
  for (int j = 0; j < kStackedChordNotes; ++j)
    classes[j] = borrowed[(inv + j) % kStackedChordNotes];
}

Chord buildDegreeChord(const ScaleSelection &sel, int degree, int topKey, VoicingType voicing,
                       const BorrowSettings &borrow)
{
  if (!inRange(degree, kScaleNoteCount)) return Chord();

  int classes[kStackedChordNotes];
  borrowedChordClasses(sel, degree, borrow, classes);
  return stackWithVoicing(classes, topKey, voicing);
}

Chord buildBorrowedChord(const ScaleSelection &sel, int topKey, VoicingType voicing,
                         InversionType inversion, const BorrowSettings &borrow, int *outDegree)
{
  if (outDegree) *outDegree = -1;

  int off[kScaleNoteCount];
  if (!offsetsFor(sel, off)) return Chord();
  if (topKey < 0 || topKey > 127) return Chord();
  const int pc = topKey % 12;

  // The degree whose inverted top note is the pressed class. The eight inverted tops
  // are eight distinct pitch classes, so at most one named and one diminished degree
  // can match; the named one wins, mirroring selectScale's named-over-dim tiers.
  for (int parity = 0; parity < 2; ++parity)
    for (int d = parity; d < kScaleNoteCount; d += 2)
    {
      int classes[kStackedChordNotes];
      invertedChordClasses(sel, d, borrow, inversion, classes);
      if (classes[kStackedChordNotes - 1] % 12 == pc)
      {
        if (outDegree) *outDegree = d;
        return stackWithVoicing(classes, topKey, voicing);
      }
    }

  return Chord();  // Outside the scale: the trigger key passes through.
}

Chord buildOverrideChord(const ScaleSelection &sel, int degree, int triggerKey, int pressKey,
                         VoicingType voicing, InversionType inversion)
{
  Chord chord;

  if (!inRange(degree, kScaleNoteCount)) return chord;
  if (triggerKey < 0 || triggerKey > 127 || pressKey < 0 || pressKey > 127) return chord;

  int u[kStackedChordNotes];
  rootPositionStack(sel, degree, u);

  const int T = triggerKey % 12;
  const int l = pressKey % 12;

  // The pressed note selects the revert; it must be one of the degree's un-borrowed
  // voices. The chord itself is re-voiced in place, as the un-borrowed stack --
  // inverted the same way as the borrowed one was -- at the trigger key's octave:
  // each voice sits where the borrowed form had it, and the inverted top goes to the
  // side of the trigger key it belongs to (below for a next borrow of the inverted
  // top, above for a previous one). The pressed key's own octave is not
  // moved to -- the chord keeps the octave it was triggered in. When the press sits in
  // that octave, its note is the chord's own voice.
  int pressedSlot = -1;
  for (int j = 0; j < kStackedChordNotes; ++j)
    if (u[j] % 12 == l) pressedSlot = j;
  if (pressedSlot < 0) return chord;  // Not an un-borrowed voice of this degree.

  // The un-borrowed stack rotated within its octave, voice `inversion` as the new root.
  const int inv =
      inRange(static_cast<int>(inversion), static_cast<int>(InversionType::Count))
          ? static_cast<int>(inversion)
          : 0;
  int v[kStackedChordNotes];
  for (int j = 0; j < kStackedChordNotes; ++j) v[j] = u[(inv + j) % kStackedChordNotes];

  int voices[kStackedChordNotes] = {};
  int count = 0;
  for (int j = 0; j < kStackedChordNotes; ++j)
  {
    int key;
    if (j == kStackedChordNotes - 1)
    {
      const int d = ((v[j] - T) % 12 + 12) % 12;
      key = triggerKey + (d > 6 ? d - 12 : d);
    }
    else if (v[j] % 12 == T)
      key = triggerKey - 12;
    else
      key = triggerKey - ((T - v[j] + 12) % 12);
    if (key < 0 || key > 127) continue;
    voices[count++] = key;
  }

  applyDropVoicing(voices, count, voicing);

  std::sort(voices, voices + count);
  for (int i = 0; i < count; ++i) chord.notes[i] = voices[i];
  chord.count = count;
  return chord;
}

bool isCancelledBorrowVoice(const ScaleSelection &sel, int degree, int pc,
                            const BorrowSettings &borrow)
{
  if (!inRange(degree, kScaleNoteCount)) return false;

  int classes[kStackedChordNotes];
  rootPositionStack(sel, degree, classes);

  const BorrowDir dir[kStackedChordNotes] = {borrow.fourth, borrow.third, borrow.second,
                                             borrow.top};
  for (int j = 0; j < kStackedChordNotes; ++j)
    if (dir[j] != BorrowDir::None && classes[j] % 12 == pc) return true;

  return false;
}

int contraryNote(const ScaleSelection &sel, int sessionKey, int bottomKey, int pressKey)
{
  const uint16_t pcs = absolutePitchClasses(sel);
  if (!pcs) return -1;
  if (sessionKey < 0 || sessionKey > 127 || bottomKey < 0 || bottomKey > 127 ||
      pressKey < 0 || pressKey > 127)
    return -1;
  if (pressKey <= sessionKey) return -1;

  auto inScale = [&](int key) { return (pcs >> (key % 12)) & 1u; };
  if (!inScale(sessionKey) || !inScale(pressKey)) return -1;

  // The offset: the scale steps between the session key and the pressed key,
  // walking the scale up. The loop always terminates at pressKey, an in-scale note.
  int steps = 0;
  for (int k = sessionKey; k < pressKey;)
  {
    int next = k + 1;
    while (!inScale(next)) ++next;
    k = next;
    if (++steps > 128) return -1;  // Safety: eight scale notes per octave.
  }

  // Walk `steps` down the scale from the session chord's bottom note. Only scale
  // notes are ever visited, so the contrary note is always in the scale.
  int note = bottomKey;
  for (int i = 0; i < steps; ++i)
  {
    int prev = note - 1;
    while (prev >= 0 && !inScale(prev)) --prev;
    if (prev < 0) return -1;  // Below the bottom of the keyboard: no contrary note.
    note = prev;
  }
  return note;
}

const char *borrowDirName(BorrowDir dir)
{
  static const char *names[static_cast<int>(BorrowDir::Count)] = {"None", "Prev", "Next"};
  const int d = static_cast<int>(dir);
  return inRange(d, static_cast<int>(BorrowDir::Count)) ? names[d] : "?";
}

const char *inversionTypeName(InversionType inversion)
{
  const int v = static_cast<int>(inversion);
  return inRange(v, static_cast<int>(InversionType::Count)) ? kInversionNames[v] : "?";
}

const char *scaleFamilyName(ScaleFamily family)
{
  const int f = static_cast<int>(family);
  return isBuiltIn(f) ? kFamilies[f].name : "custom scale";
}

const char *scaleFamilyShortName(ScaleFamily family)
{
  const int f = static_cast<int>(family);
  return isBuiltIn(f) ? kFamilies[f].shortName : "custom";
}

const char *dimCombPairName(int keyPc)
{
  static const char *pairs[3] = {"Cdim+C#dim", "C#dim+Ddim", "Cdim+Ddim"};
  return pairs[((keyPc % 3) + 3) % 3];
}

const char *voicingTypeName(VoicingType voicing)
{
  const int v = static_cast<int>(voicing);
  return inRange(v, static_cast<int>(VoicingType::Count)) ? kVoicingNames[v] : "?";
}

}  // namespace bhl
