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
  - Record button → press 8 distinct notes in the control zone (pressing an already-recorded class is ignored); the 8th press latches the scale. The name and scale persist with the project.
  - Nothing held → pass-through, same rule as auto mode.
- **Trigger zone** — keys at and above the trigger zone start the scale's stacked chord with the pressed note on top.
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
| 13 | Inversion | Root, 1st, 2nd, 3rd | Root |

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
