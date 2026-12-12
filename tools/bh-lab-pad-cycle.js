/*
 * bh-lab pad control — directional control from hardware pads.
 *
 * Each borrow/voicing control gets a pair of pads: one moves the parameter
 * down/left one step, the other moves it up/right one step. Steps are clamped
 * at the ends (no wrapping). Contrary Motion keeps a single toggle pad.
 *
 * Setup:
 *   1. Insert Scripter (MIDI FX) BEFORE bh-lab on the same channel strip.
 *   2. Open the Script Editor, paste this script, and save the setting.
 *   3. For each of the six targets below, use "Learn Plug-in Parameter"
 *      (menu in the Script Editor) and click the matching bh-lab knob.
 *      The assignments are saved with the Scripter setting.
 *
 * Pads (e.g. a Launchkey custom mode in Novation Components):
 *   Message: Note, channel 16, Momentary:
 *     36 / 37 -> Borrow Top      down / up
 *     38 / 39 -> Borrow 2nd      down / up
 *     40 / 41 -> Borrow 3rd      down / up
 *     42 / 43 -> Borrow 4th      down / up
 *     44 / 45 -> Voicing         down / up  (Close -> Drop 2 -> Drop 3 -> Drop 2&4)
 *     46      -> Contrary Motion toggle     (Off <-> On)
 *   The borrow axis is Prev <- None -> Next: up steps toward Next (bound at
 *   Next), down steps toward Prev (bound at Prev), None in the middle.
 *   Pad messages are swallowed, so nothing sounds.
 *
 * Caveat: the script tracks its own state. If a knob is changed in bh-lab's
 * UI, the next pad press still moves from the script's state.
 */

var PluginParameters = [
  { name: "Borrow Top", type: "target" },
  { name: "Borrow 2nd", type: "target" },
  { name: "Borrow 3rd", type: "target" },
  { name: "Borrow 4th", type: "target" },
  { name: "Voicing", type: "target" },
  { name: "Contrary Motion", type: "target" }
];

var PAD_CHANNEL = 16;

// Set to true while debugging: prints what the script sees to the Script
// Editor's trace console. Set back to false once everything works.
var DEBUG = true;

// Per control: the normalized value (0.0-1.0) sent for each state index, and
// the state index the script starts in (matching bh-lab's defaults).
// Borrow: the axis is Prev <- None -> Next (None in the middle), so state
//   order maps to parameter values Prev, None, Next (bh-lab ids 1, 0, 2).
// Voicing: Close -> Drop 2 -> Drop 3 -> Drop 2&4 over the 0..3 range.
// Contrary: Off <-> On over the 0..1 range.
var CONTROLS = [
  { values: [0.5, 0.0, 1.0], start: 1 },  // Borrow Top
  { values: [0.5, 0.0, 1.0], start: 1 },  // Borrow 2nd
  { values: [0.5, 0.0, 1.0], start: 1 },  // Borrow 3rd
  { values: [0.5, 0.0, 1.0], start: 1 },  // Borrow 4th
  { values: [0.0, 1 / 3, 2 / 3, 1.0], start: 0 },  // Voicing
  { values: [0.0, 1.0], start: 0 }                 // Contrary Motion
];

// Pad note -> [control index, direction]. +1 up/right, -1 down/left, 0 toggle.
var PADS = {
  36: [0, -1], 37: [0, 1],
  38: [1, -1], 39: [1, 1],
  40: [2, -1], 41: [2, 1],
  42: [3, -1], 43: [3, 1],
  44: [4, -1], 45: [4, 1],
  46: [5, 0]
};

// Current state index per control (from CONTROLS' start values).
var state = [1, 1, 1, 1, 0, 0];

function HandleMIDI(event)
{
  var pad = PADS[event.pitch];
  if (event.channel == PAD_CHANNEL && pad &&
      (event instanceof NoteOn || event instanceof NoteOff))
  {
    if (event instanceof NoteOn)
    {
      var idx = pad[0];
      var steps = CONTROLS[idx].values.length;
      state[idx] = pad[1] === 0
        ? (state[idx] + 1) % steps
        : Math.min(steps - 1, Math.max(0, state[idx] + pad[1]));
      var target = new TargetEvent();
      target.target = PluginParameters[idx].name;
      target.value = CONTROLS[idx].values[state[idx]];
      target.send();
      if (DEBUG) Trace("pad note=" + event.pitch + " ch=" + event.channel + " -> " +
                       PluginParameters[idx].name + " state=" + state[idx]);
    }
    // Swallow the pad message: it is a control, not a note.
  }
  else
  {
    event.send();
  }
}