Based on Barry Harris's diminished scale, the plugin triggers a chord

## what's Barry's stacked diminished scale

- There are 4 diminished scale family plus the combination of two diminished chords
  * Major 6th diminished scale
  * Minor 6th diminished scale
  * 7th diminished scale
  * 7th b5 diminished scale
  * Combination of diminished (two adjacent dim7 chords; the even degrees hold the
    dim chord at the key, the odd degrees the dim chord one semitone above)
- All of them have 8 notes, and when we play stacked 3 notes by skipping one note from any scale note, all of them follow the same pattern:
  * alternate 2 chords, with inversions
  * Major 6th diminished scale:
    * Notes: C D E F G Ab A B
    * Stacked (harmonized) scale:
      - C E G A (C major 6th)
      - D F Ab B (D diminished)
      - E G A C (C major 6th with E root)
      ...
  * Minor 6th diminished scale:
    * Notes: C D Eb F G Ab A B
    * Stacked (harmonized) scale:
      - C Eb G A (C minor 6th)
      - D F Ab B (D diminished)
      - Eb G A C (C minor 6th with Eb root)
      ...
  * 7th diminished scale:
    * Notes: C D E F G Ab Bb B
    * Stacked (harmonized) scale:
      - C E G Bb (C7)
      - D F Ab A (D diminished)
      - E G Bb C (C7 with E root)
      ...
  * 7th b5 diminished scale:
    * Notes: C D E F Gb Ab Bb B
    * Stacked (harmonized) scale:
      - C E Gb Bb (C7b5)
      - D F Ab B (D diminished)
      - E Gb Bb C (C7b5 with E root)
      ...
  * Combination of diminished (key C):
    * Notes: C C# Eb E F G A Bb
    * Stacked (harmonized) scale:
      - C Eb F A (C diminished)
      - C# E G Bb (C# diminished)
      - Eb F A C (C diminished with Eb root)
      ...

## custom scale

- The plugin can be switched between **auto** mode (the held notes identify the scale,
  as below) and **custom** mode (a recorded scale is used instead).
- In custom mode the control zone is still required, but for a different purpose: it is
  where an empty-armed record listens for notes, and the activation/gate for the
  recorded scale.
- The custom scale is recorded by pressing eight distinct notes in the control zone;
  the 8th press latches the scale. A record starts by discarding the previous scale in
  force. Duplicates are ignored. Recording can be cancelled; the recorded notes from
  before the start are gone from the recording.
- The recorded scale is exactly the 8 pitch classes pressed, with no root ceremony:
  the scale's root is the lowest recorded class (the same convention auto mode uses
  for a named chord). The chords, borrowing, inversion, voicing, contrary motion and
  the trigger-key rule are all unchanged; they just run against this 8-note scale.
- The scale is remembered by the plugin in the same state blob that remembers the
  latched selection and parameters (the host's project file and presets); the
  custom-mode flag and the 8-note mask ride in that blob. The recording progress and
  held keys are transient and never serialized.

## control zone

- Depending on the pressed notes, it will select the key and the scale type
  * If a full diminished chord plus one or more extra notes is pressed:
    - the extras must all belong to exactly one of the other two diminished chords;
      then the combination of the two (one of the three possible combinations) is
      selected uniquely
    - if no extra note is pressed, or the extras span more than one other dim chord,
      nothing is selected and the last valid selection is kept -- the old behavior of
      falling back to a family when a dim chord is pressed is gone
  * If C E G A is pressed,
    - it means the scale is C major 6th diminished scale
      * scale selection uniqueness is guaranteed. See chord-to-scale-uniqueness.md for more details.
  * If C E F# A is pressed,
    - it means the scale is A minor 6th diminished scale
  * If ambiguous notes are pressed, prefer major 6th > minor 6th > 7th > 7th b5
    * if only C is pressed, it falls into major 6th diminished scale
    * if C and Eb are pressed, it falls into minor 6th diminished scale
    * ...
- When no note is held in the control zone, the plugin is in pass-through mode: trigger
  keys pass through untouched instead of sounding the last selected scale's stack

## trigger zone

- When a note is pressed in this zone, it will trigger a chord based on the selected scale around the pressed note
  * How chord stacked is based on voicing type, described below
  * The chord is determined by the pipeline borrowing → inversion → voicing (described below), and the pressed note must match the transformed chord's top note
- If a note that is not in the scale is pressed, it will be passed through without any change

## voicing type
- This is a selectable for how the chord is stacked
- The options are close position and drop voicings, all with the pressed note as the top note of the chord
  * close: the close-position stack
    * i.e. If the scale is C major 6th diminished scale, and the pressed note is E4, the chord will be G3 A3 C4 E4
  * drop2: the same stack with the second note from the top moved down an octave (G2 A3 C4 E4)
  * drop3: the third note from the top moved down an octave (G3 A2 C4 E4)
  * drop2&4: the second and fourth notes from the top moved down an octave (G2 C3 A3 E4)

## Inversion
- Inversion re-rotates the borrowed chord within its octave, by which of its four voices (counted from the root, NOT a scale degree) becomes the new root:
  * root position: 1 2 3 4
  * 1st inversion: 2 3 4 1 (1 moves up an octave)
  * 2nd inversion: 3 4 1 2 (1, 2 move up an octave)
  * 3rd inversion: 4 1 2 3 (1, 2, 3 move up an octave)
- It is applied to the borrowed chord (borrowing first, voicing after), so the pipeline that determines the triggered chord is:
  * borrowing transforms the scale's stacked chords (described below)
  * inversion rotates each transformed chord within its octave
  * voicing is applied to the inverted chord
- The trigger rule is the same, but against the inverted chords: the pressed note must match the inverted chord's top note, which is the voice `(4 - inversion)` from the root of the borrowed chord (e.g. with 2nd inversion, pressing E4 in C major 6th triggers degree 0's C E G A stack -- G3 A3 C4 E4 -- because E is its 2nd voice).

## Borrowing
- Borrowing is a concept to substitute a part of the chord with a note from next or previous chord in the scale, to make the chord sound more interesting.
  * e.g. Assuming C major 6th diminished scale is selected
    - For chord C E G A, if we "borrow" a note for A from next, it will become C E G B
    - Similarly, if we borrow notes for G and A from next, it will become C E Ab B
    - Borrowing is allowed for all four voices of the chord (top through the 4th, the bottom), and borrow direction is either from next or previous chord in the scale
- In this plugin, this is implemented by below:
  * Add 4 "borrow" switches for the four voices (top, 2nd, 3rd, 4th), each switch has 3 states: borrow from previous, no borrowing, borrow from next
    * Borrowing will transform the stacked chords to new chords
    * If a borrowed note lands on the same pitch as another note (usually the top), it sounds on the same key: the chord holds two logical voices on one note, and a drop voicing can move it down an octave like any other note
  * The trigger rule is same, but it against the new transformed chords. e.g.
    * Assume C major 6th diminished scale, and close voicing
    * Originally, when we press B, it will trigger D F Ab B
    * But if we set "borrow top note from next", C E G B will be triggered instead of D F Ab B
  * Also, when any borrow switch is changed, trigger-zone behavior changes a bit:
    * When any borrow switch is set and borrowed not is pressed, if (below-top) non borrow note is additionally pressed, all (already triggered) borrowed notes will be released, and the chord will be triggered with the non-borrow notes instead
    * The revert is in place: the chord becomes the un-borrowed stack at the octave it was triggered
    * The cancel note works only from the trigger zone; presses in the control zone or below the trigger zone never revert a held borrowed chord
    * e.g. Assume C major 6th diminished scale, and close voicing
      - If we set "borrow top and 2nd-top notes from next", and press B, it will trigger C E Ab B first
      - In the middle of holding B, if we additionally press A, it will release Ab B, and trigger G and A instead

## Note velocities
- Each note a trigger generates sounds at the pressed (trigger) note's velocity times its own percentage, clamped to the 0..1 range:
  * The four chord notes, bottom to top: each has its own percentage (Velocity 4th / 3rd / 2nd / Top, the numbers counting from the top as in the Drop voicing names)
  * The contrary motion's extra note: its own percentage (Velocity Contrary)
- The default is 100% for every note. Percentages above 100% amplify; the result tops out at full velocity (e.g. a press at 80% with a 150% note comes out at 100%). 0% silences the note without changing what it plays
- In the GUI each percentage steps by 5% on the arrow areas; clicking the readout itself opens an inline editor for direct number input (typed as a percentage, e.g. "150" or "75%")

## Contrary motion
- Contrary motion is a note movement where the right/left hands go in opposite directions: while the right hand moves up, the left hand moves down.
- It is an on/off switch. When on, the borrow revert behavior (above) is disabled.
- The first in-scale trigger-zone press starts a contrary-motion session, which lives until that key is released. While the session is held, in-scale presses above the session key trigger their own chord, plus an additional "contrary" note below, and the session's original chord yields (its notes are released):
  * The offset is the number of scale steps between the session key and the pressed key
  * The contrary note is found by walking the scale down by that offset from the session chord's bottom note (its dropped bottom for drop voicings); walking the scale guarantees the contrary note is always in-scale
  * The contrary note is released together with the pressed key, at the pressed key's velocity; the session itself keeps running against the original trigger key until it is released
  * Out-of-scale presses pass through without a contrary note, and do not disturb the session or its chord
- e.g. Assume C major 6th diminished scale, close voicing, no borrow
  - Press A => C4 E4 G4 A4 (the session starts; bottom note C4)
  - Press B while A is held => B3, plus B's own chord D4 F4 Ab4 B4 (A->B is one scale step; one step down from C4 is B)
  - Press C while A is held => A3, plus C's own chord E3 G3 A3 C5 (A->C is two scale steps; two steps down from C4 is A)

## Output channels
- Each note a trigger generates can leave on a MIDI channel of its own, so one trigger can
  feed several instruments; a host that filters by channel (Logic's per-track MIDI In
  Channel, together with Internal MIDI In) can then route the voices of one chord to
  different tracks.
  * The four chord notes, bottom to top, and the contrary motion's extra note: each has
    its own channel parameter (Channel 4th / 3rd / 2nd / Top / Contrary), named the way
    the Drop voicing names are -- counted from the top, so Channel 4th is the bottom note
  * The value is Follow (0, the default) or a channel 1..16. Follow sends the note on the
    channel of the key that triggered the chord, which is what every version before these
    parameters did. In the GUI a cell reads as a dash when it follows (the glyph the
    borrow matrix uses for None) and as the channel number otherwise
- Only generated notes are affected. A pass-through note, and the control-zone notes, are
  forwarded on the channel they arrived on, untouched
- The channel is a property of the voice, remembered by the held chord when it is
  triggered: the note-off, the expression events, and the borrow revert (which rewrites a
  held chord's voices in place) all use the channel the voice actually sounds on, not the
  channel of the key that triggered it
- In the GUI the channel sits beside each velocity fader, in the same five-row list; the
  cell opens a dropdown (FOLLOW plus the 16 channels) rather than stepping. The cell keeps
  one fixed width whatever it reads, so the five rows hold the same columns
- The cells and the dropdown's items highlight under the pointer; a cell under an open
  dropdown does not, since the dropdown covers it
