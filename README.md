# bh-lab

An Audio Unit note effect based on Barry Harris's stacked diminished scales.

Hold notes to select a scale, press keys above to play the stacked chords of that scale.
See `design.md` and `chord-to-scale-uniqueness.md` for the theory and decision rules.

A **custom scale** can be recorded instead of the auto-resolved family: switch to Custom
mode, press the Record button, and play eight distinct notes in the control zone --
the 8th press latches the scale. The recorded scale is remembered with the project.

## How it plays

- **Auto mode** — **Control octave**: held notes here select the scale family and key.
  - A full diminished chord plus extras in exactly one other dim chord selects the combination of the two, shown as e.g. `Cdim+C#dim combination`; a full dim chord alone selects nothing (no fallback).
  - Ambiguous notes prefer `6dim > m6dim > 7dim > 7♭5dim`.
  - Nothing held → pass-through (keys sound untouched).
- **Custom mode** — the control octave is where an armed record listens, and the gate for the recorded scale.
  - Record button → press 8 distinct notes in the control zone (pressing an already-recorded class is ignored); the 8th press latches the scale. The scale persists with the project.
  - Nothing held → pass-through, same rule as auto mode.
- **Trigger zone** — keys at and above the trigger zone start the scale's stacked chord with the pressed note on top.
  - The zones may overlap: the control zone wins where they overlap, so when the trigger start is set below the control root, keys from the trigger start up to the control root are trigger keys and the trigger zone extends below the control zone.
  - Example: C major 6th, press E4 → G3 A3 C4 E4.
  - Chords go through borrowing → inversion → voicing before the trigger check.
  - Out-of-scale trigger keys pass through untouched.
- **Borrowing** — each voice can be borrowed from the chord above or below in the scale (see parameters below).
  - While a borrowed chord is held, canceling back to its un-borrowed top note reverts the borrow in place.
- **Voicing** — close, drop2, drop3, or drop2&4.

## Parameters

| id | name | range | default |
|----|------|-------|---------|
| 0 | Voicing | Close, Drop2, Drop3, Drop2&4 | Close |
| 1 | Control Zone Root | C-2 .. G5 | C2 |
| 2 | Trigger Zone Start | C-1 .. G9 | C3 |
| 3 | Borrow Top | None, Prev, Next | None |
| 4 | Borrow 2nd | None, Prev, Next | None |
| 5 | Borrow 3rd | None, Prev, Next | None |
| 6 | Contrary Motion | Off, On | Off |
| 7 | Velocity 4th | 0..200% | 100% |
| 8 | Velocity 3rd | 0..200% | 100% |
| 9 | Velocity 2nd | 0..200% | 100% |
| 10 | Velocity Top | 0..200% | 100% |
| 11 | Velocity Contrary | 0..200% | 100% |
| 12 | Borrow 4th | None, Prev, Next | None |
| 13 | Inversion | Root, 1st, 2nd, 3rd | Root |
| 14 | Channel 4th | Follow, 1..16 | Follow |
| 15 | Channel 3rd | Follow, 1..16 | Follow |
| 16 | Channel 2nd | Follow, 1..16 | Follow |
| 17 | Channel Top | Follow, 1..16 | Follow |
| 18 | Channel Contrary | Follow, 1..16 | Follow |

The channel parameters are named the way the Drop voicing names are — counted from the
top, so Channel 4th is the bottom note and Channel Contrary is the contrary motion's
extra note. Parameter ids are never inserted or reused; 12, 13 and 14..18 were appended.
The velocity parameters (ids 7..11) scale each generated note's velocity relative to the
trigger note's velocity (100% = unchanged; above 100% amplifies, clamped to the host's
maximum); their labels also count from the top, so Velocity 4th is the bottom note.

In the GUI the follow state reads as a dash, the glyph the borrow matrix uses for None,
and the host's parameter list spells it out as `Follow` (a number reads as `Ch 5`).

## Routing the chord voices to different tracks

Each generated note can leave on a channel of its own, so one trigger can feed several
instruments. **Follow** (the default, and what every version before these did) sends the
note on the channel of the key that triggered the chord; a number sends it on that fixed
channel. Only generated notes move — a pass-through note, and the control-zone notes,
keep the channel they arrived on.

In Logic Pro 11 or newer, use **Internal MIDI In** (Logic Pro User Guide: *Route MIDI
internally to software instrument tracks*):

1. On the sending track, set the bh-lab MIDI FX slot to **Record MIDI to Track Here**
   (that taps the output after the MIDI FX chain).
2. On each receiving track, open **Internal MIDI In** in the Track inspector and pick
   the sending track.
3. On each receiving track, set **MIDI In Channel** to the channel you assigned that
   voice, and set the sending track's own instrument to the channel the pressed keys
   should play on.

## Pad control (directional switches)

`tools/bh-lab-pad-cycle.js` is a Logic Pro Scripter (MIDI FX) script that drives the
Borrow Top/2nd/3rd/4th and Voicing switches from hardware pads in pairs — one pad
steps the control down/left, the other up/right, clamped at the ends (no wrapping);
the borrow axis runs Prev ← None → Next, with None in the middle — and toggles
Contrary Motion with a single pad. Insert Scripter before bh-lab, learn
the six targets via the script's "Learn Plug-in Parameter" menu, and point eleven pads
(e.g. a Launchkey custom mode in Novation Components) at notes 36–46 on channel 16.
The script header has full setup steps.

The velocity faders need no script: assign them in Logic instead. Give each Launchkey
encoder an absolute CC in a Components encoder custom mode, then use Logic's controller
assignment (learn) on bh-lab's Velocity knob and turn the encoder.

## Building

```sh
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build
```

The AUv2 `.component` is copied to `~/Library/Audio/Plug-Ins/Components` after each build.

Useful tools for testing without Logic:

- `./build/gui-preview preview.png playing` — render the UI to an image
- `./build/dev-host` — run the plugin core + UI in a window, driven by the computer keyboard
- `./build/au-midi-probe` — drive the installed `.component` like a host

## Credits

Plugin structure, UI, and tools based on [zzfutang/r-chord](https://github.com/zzfutang/r-chord).
