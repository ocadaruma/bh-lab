// The basics of the plugin, checked from the outside: scale selection in the control
// octave, stacked chords in the trigger zone, and pass-through of out-of-scale notes.

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "bhl_gui.h"
#include "chord_engine.h"
#include "clap_test_host.h"

using namespace bhl_test;
using namespace bhl;

namespace
{

// Sets the plugin to a known state: close voicing, no borrowing, default zones (C
// major 6th is the built-in default selection).
void reset(const clap_plugin_t *plugin, Timeline *timeline)
{
  InputEvents setup;
  setup.addParam(kVoicing, 0);
  setup.addParam(kControlRoot, 48);   // C2
  setup.addParam(kTriggerStart, 60);  // C3
  setup.addParam(kBorrowTop, 0);      // None
  setup.addParam(kBorrowSecond, 0);   // None
  setup.addParam(kBorrowThird, 0);    // None
  setup.addParam(kBorrowFourth, 0);   // None
  setup.addParam(kInversion, 0);      // Root
  setup.addParam(kContraryMotion, 0); // Off
  setup.addParam(kVelBottom, 1.0);
  setup.addParam(kVelSecond, 1.0);
  setup.addParam(kVelThird, 1.0);
  setup.addParam(kVelTop, 1.0);
  setup.addParam(kVelContrary, 1.0);
  setup.addParam(kChanBottom, 0);  // Follow
  setup.addParam(kChanSecond, 0);
  setup.addParam(kChanThird, 0);
  setup.addParam(kChanTop, 0);
  setup.addParam(kChanContrary, 0);
  (void)plugin;
  timeline->run(&setup);
  timeline->runFor(2);
  g_emitted.clear();
}

// Holds the given control-zone notes, so the scale they identify is in force.
void holdControl(Timeline *timeline, std::initializer_list<int> keys)
{
  InputEvents press;
  for (int k : keys) press.addNote(CLAP_EVENT_NOTE_ON, 0, static_cast<int16_t>(k), 0.8);
  timeline->run(&press);
}

std::string describe(const std::vector<Emitted> &events)
{
  std::string text;
  for (const auto &e : events)
  {
    if (!text.empty()) text += " ";
    text += (e.on ? "on:" : "off:") + std::to_string(e.key);
  }
  return text;
}

// describe, with each event's velocity in percent, for the velocity checks.
std::string describeVel(const std::vector<Emitted> &events)
{
  std::string text;
  for (const auto &e : events)
  {
    if (!text.empty()) text += " ";
    text += std::string(e.on ? "on" : "off") + ":" + std::to_string(e.key) + "@"
            + std::to_string((int)std::lround(e.velocity * 100.0));
  }
  return text;
}

// describe, with each event's MIDI channel (0-based, as the event carries it).
std::string describeChan(const std::vector<Emitted> &events)
{
  std::string text;
  for (const auto &e : events)
  {
    if (!text.empty()) text += " ";
    text += (e.on ? "on:" : "off:") + std::to_string(e.key) + "@ch" + std::to_string(e.channel);
  }
  return text;
}

// The (key, channel) pairs of a note-on list, in emission order.
std::string describeOnChan(const std::vector<Emitted> &events)
{
  std::string text;
  for (const auto &e : events)
  {
    if (!e.on) continue;
    if (!text.empty()) text += " ";
    text += std::to_string(e.key) + "@ch" + std::to_string(e.channel);
  }
  return text;
}

std::vector<int> onKeys()
{
  std::vector<int> keys;
  for (const auto &e : noteOns()) keys.push_back(e.key);
  std::sort(keys.begin(), keys.end());
  return keys;
}

}  // namespace

int main()
{
  const clap_plugin_t *plugin = makePlugin();
  Timeline timeline(plugin);

  // --- stacked chords of the default scale ------------------------------------
  // The default selection is C major 6th diminished; C2 held keeps it in force. C3 on
  // top -> E3 G3 A3 C3.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});  // C2
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool chord = first.size() == 4 && first[0].key == 52 && first[1].key == 55 &&
                       first[2].key == 57 && first[3].key == 60 &&
                       first[0].on && first[1].on && first[2].on && first[3].on;
    expect("C3 sounds the C6 stack", chord, describe(first));
  }

  // design.md's example: E4 on top of C major 6th -> G3 A3 C4 E4.
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    timeline.run(&release);
  }
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 64, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool top = keys.size() == 4 && keys[0] == 55 && keys[1] == 57 && keys[2] == 60 &&
                     keys[3] == 64;
    expect("E4 sounds G3 A3 C4 E4", top, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 64, 0.0);
    timeline.run(&release);
  }
  expect("releasing E4 stops the chord", !g_emitted.empty(), describe(g_emitted));
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }

  // A note outside the selected scale passes through untouched.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});  // C2: C major 6th in force
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 70, 0.7);  // Bb3, not in C major 6th
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    expect("an out-of-scale note passes through",
           first.size() == 1 && first[0].on && first[0].key == 70, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 70, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    expect("its note-off passes through too",
           first.size() == 1 && !first[0].on && first[0].key == 70, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }

  // With nothing held in the control zone the plugin is in pass-through mode: a
  // trigger key sounds nothing, even though a scale was latched before.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the last control release is silent", g_emitted.empty(), describe(g_emitted));
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    expect("with nothing held, C3 passes through untouched",
           first.size() == 1 && first[0].on && first[0].key == 60, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    expect("its note-off passes through too",
           first.size() == 1 && !first[0].on && first[0].key == 60, describe(first));
  }

  // Drop2 voicing: the second note from the top moves down an octave. C4 on top of
  // C major 6th is E3 G3 A3 C4, so drop2 sounds A2 E3 G3 C4.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kVoicing, 1);  // Drop2
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool drop2 = first.size() == 4 && first[0].key == 45 && first[1].key == 52 &&
                       first[2].key == 55 && first[3].key == 60;
    expect("drop2 moves the second note from the top down an octave", drop2, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }

  // Inversion: the trigger key matches the inverted chord's top note. With the top
  // borrowed from the next, degree 0 is C E G B: root position, B4 triggers it
  // (C4 E4 G4 B4). In 2nd inversion the 2nd voice (E) is the top, so E5 triggers
  // it instead: G4 B4 C5 E5.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool rootPos = keys.size() == 4 && keys[0] == 60 && keys[1] == 64 && keys[2] == 67 &&
                         keys[3] == 71;
    expect("root position: B4 triggers C4 E4 G4 B4", rootPos, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    InputEvents setup;
    setup.addParam(kInversion, 2);  // 2nd
    timeline.run(&setup);
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 76, 0.8);  // E5
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool second = keys.size() == 4 && keys[0] == 67 && keys[1] == 71 && keys[2] == 72 &&
                        keys[3] == 76;
    expect("2nd inversion: E5 triggers G4 B4 C5 E5", second, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 76, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }

  // --- scale selection from the control octave ---------------------------------
  // C E G A identifies C major 6th (it is the default already, but the press must not
  // disturb it).
  reset(plugin, &timeline);
  holdControl(&timeline, {48, 52, 55, 57});  // C2 E2 G2 A2
  expect("control notes are silent", g_emitted.empty(), describe(g_emitted));
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 64, 0.8);  // E4
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool c6 = keys.size() == 4 && keys[0] == 55 && keys[1] == 57 && keys[2] == 60 &&
                    keys[3] == 64;
    expect("CEGA identifies C major 6th", c6, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 64, 0.0);
    timeline.run(&release);
  }
  expect("releasing E4 stops the chord", onKeys().empty() && g_emitted.size() == 4,
         describe(g_emitted));
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 52, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 55, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 57, 0.0);
    timeline.run(&release);
  }
  expect("control note-offs are silent too", g_emitted.empty(), describe(g_emitted));

  // C and Eb identify C minor 6th; its named chord with A4 on top is C4 Eb4 G4 A4.
  reset(plugin, &timeline);
  holdControl(&timeline, {48, 51});  // C2 Eb2
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool m6 = keys.size() == 4 && keys[0] == 60 && keys[1] == 63 && keys[2] == 67 &&
                    keys[3] == 69;
    expect("C+Eb identifies C minor 6th", m6, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 51, 0.0);
    timeline.run(&release);
  }

  // With the control octave moved to A2, A C E F# identifies A minor 6th.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kControlRoot, 57);  // A2
    setup.addParam(kTriggerStart, 72);  // C4
    timeline.run(&setup);
  }
  holdControl(&timeline, {57, 60, 64, 66});  // A2 C3 E3 F#3
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 72, 0.8);  // C4
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool am6 = keys.size() == 4 && keys[0] == 64 && keys[1] == 66 && keys[2] == 69 &&
                     keys[3] == 72;
    expect("A C E F# identifies A minor 6th", am6, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 72, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 66, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 57, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 64, 0.0);
    timeline.run(&release);
  }

  // The selection follows the held notes live: design.md's example, C alone selects
  // major 6th, and adding Eb switches to minor 6th while the notes are still held.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});  // C2
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool c6 = keys.size() == 4 && keys[0] == 60 && keys[1] == 64 && keys[2] == 67 &&
                    keys[3] == 69;
    expect("C alone selects C major 6th", c6, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    timeline.run(&release);
  }
  holdControl(&timeline, {51});  // now holding C2 Eb2
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool m6 = keys.size() == 4 && keys[0] == 60 && keys[1] == 63 && keys[2] == 67 &&
                    keys[3] == 69;
    expect("adding Eb switches to C minor 6th", m6, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 51, 0.0);
    timeline.run(&release);
  }

  // --- chord handling ----------------------------------------------------------
  // Each scenario presses C2 in the control zone first, so the selection is C major
  // 6th rather than whatever the previous scenario latched.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  // Holding the key must produce nothing further.
  g_emitted.clear();
  timeline.runFor(200);
  expect("holding the key sounds nothing more", g_emitted.empty(), describe(g_emitted));

  // A second chord while the first is held: shared keys are not re-triggered, only the
  // genuinely new note sounds.
  {
    InputEvents second;
    second.addNote(CLAP_EVENT_NOTE_ON, 0, 64, 0.8);
    timeline.run(&second);
  }
  {
    const bool shared = g_emitted.size() == 1 && g_emitted[0].on && g_emitted[0].key == 64;
    expect("a second key adds only its new note", shared, describe(g_emitted));
  }

  // Releasing one of two overlapping chords: the shared keys keep sounding, owned by
  // the chord that is still held. C3's stack is E3 G3 A3 C3; E3's is G3 A3 C3 E3.
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    timeline.run(&release);
  }
  {
    const bool sharedHeld = g_emitted.size() == 1 && !g_emitted[0].on && g_emitted[0].key == 52;
    expect("releasing C3 keeps the shared keys ringing", sharedHeld, describe(g_emitted));
  }

  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 64, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("the last chord release stops the shared keys too", offs == 4, describe(g_emitted));
  }
  g_emitted.clear();

  // Re-triggering a held key restarts its chord without leaking notes.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents again;
    again.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.9);
    timeline.run(&again);
  }
  {
    int offs = 0, ons = 0;
    for (const auto &e : g_emitted)
      (e.on ? ons : offs)++;
    expect("re-triggering replaces the chord cleanly", offs == 4 && ons == 4,
           std::to_string(offs) + " off, " + std::to_string(ons) + " on");
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }

  // The selection changes while a chord is held: re-triggering picks up the new scale.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4, C major 6th
    timeline.run(&press);
  }
  g_emitted.clear();
  holdControl(&timeline, {51});  // C2 Eb2 -> C minor 6th
  {
    InputEvents again;
    again.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);
    timeline.run(&again);
  }
  {
    int offs = 0, ons = 0;
    for (const auto &e : g_emitted)
      (e.on ? ons : offs)++;
    const bool swapped = offs == 4 && ons == 4 && onKeys().size() == 4 &&
                         onKeys()[0] == 60 && onKeys()[1] == 63 && onKeys()[2] == 67 &&
                         onKeys()[3] == 69;
    expect("re-triggering uses the new selection", swapped, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 51, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("the chord and control notes release cleanly", offs == 4, describe(g_emitted));
  }

  // A choke also stops the chord.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents choke;
    choke.addNote(CLAP_EVENT_NOTE_CHOKE, 0, 60, 0.0);
    timeline.run(&choke);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("a choke releases the chord", offs == 4, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }

  // Moving the trigger zone moves what triggers.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kControlRoot, 36);
    setup.addParam(kTriggerStart, 48);
    timeline.run(&setup);
  }
  holdControl(&timeline, {36});  // C1 -> C major 6th
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 48, 0.8);  // C2
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool c2 = keys.size() == 4 && keys[0] == 40 && keys[1] == 43 && keys[2] == 45 &&
                    keys[3] == 48;
    expect("the trigger zone start decides what triggers", c2, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 36, 0.0);
    timeline.run(&release);
  }

  // --- borrowing ----------------------------------------------------------------
  // design.md's example: C major 6th, top and 2nd borrowed from the next. B4 sounds
  // C4 E4 Ab4 B4 instead of the dim chord; pressing A4 (the chord's own un-borrowed top
  // note) releases the borrowed Ab4 B4 and sounds G4 A4 instead.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);     // Next
    setup.addParam(kBorrowSecond, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});  // C2: C major 6th in force
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 60 && first[1].key == 64 &&
                          first[2].key == 68 && first[3].key == 71;
    expect("borrowed chord sounds C4 E4 Ab4 B4", borrowed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4, the un-borrowed top note
    timeline.run(&press);
  }
  {
    int ons = 0, offs = 0;
    for (const auto &e : g_emitted) (e.on ? ons : offs)++;
    const std::vector<Emitted> first = g_emitted;
    const bool cancelled = ons == 2 && offs == 2 &&
                           first[0].on == false && first[0].key == 68 &&
                           first[1].on == false && first[1].key == 71 &&
                           first[2].on && first[2].key == 67 && first[3].on && first[3].key == 69;
    expect("pressing A4 cancels the borrow (Ab4 B4 off, G4 A4 on)", cancelled,
           describe(first));
  }

  // Releasing the cancel note must not re-trigger the borrowed chord: a key release
  // sounds no new notes. Only G4 A4 go quiet; C4 E4 keep ringing (the later B4 release
  // releasing them proves the claim).
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool silentRestore = first.size() == 2 && !first[0].on && !first[1].on &&
                               first[0].key == 67 && first[1].key == 69;
    expect("releasing A4 sounds no notes (only G4 A4 go quiet)", silentRestore,
           describe(first));
  }

  // The session's single revert is spent: pressing the cancel note again passes
  // through rather than re-entering the un-borrowed form.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 69;
    expect("pressing A4 again passes through (the revert is used up)", passed,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && !first[0].on && first[0].key == 69;
    expect("the pass-through note-off passes through too", passed, describe(first));
  }

  // Releasing the trigger key stops whatever the chord still sounds.
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool done = first.size() == 2 && !first[0].on && !first[1].on &&
                      first[0].key == 60 && first[1].key == 64;
    expect("releasing B4 stops C4 E4", done, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: the cancel note takes over the chord ----------------------------
  // While the chord is in its un-borrowed form, releasing the original trigger key does
  // not stop it: the cancel key, still pressed, takes over ownership. The notes keep
  // sounding until that key is released.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);     // Next
    setup.addParam(kBorrowSecond, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4 -> C4 E4 Ab4 B4
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4 cancels the borrow
    timeline.run(&press);
  }
  {
    int ons = 0, offs = 0;
    for (const auto &e : g_emitted) (e.on ? ons : offs)++;
    expect("A4 cancels the borrow", ons == 2 && offs == 2, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);  // B4, the trigger key
    timeline.run(&release);
  }
  expect("releasing B4 keeps the chord while A4 is held", g_emitted.empty(),
         describe(g_emitted));
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);  // A4, now the owner
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing A4 stops the whole chord", offs == 4, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: keys below a borrowed top pass through --------------------------
  // With the top borrowed from the next, B4 sounds C4 E4 G4 B4. While it is held, any
  // key below B4 that does not cancel the borrow passes through untouched -- in-scale
  // or not. Only the cancel note (A) reverts the chord.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4 -> C4 E4 G4 B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 60 && first[1].key == 64 &&
                          first[2].key == 67 && first[3].key == 71;
    expect("borrowed chord sounds C4 E4 G4 B4", borrowed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 65, 0.8);  // F4, in-scale, below B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 65;
    expect("F4 below the borrowed top passes through", passed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 70, 0.8);  // Bb3, out of scale, below B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 70;
    expect("an out-of-scale key below the borrowed top passes through too", passed,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4 cancels the borrow
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool cancelled = first.size() == 2 && !first[0].on && first[0].key == 71 &&
                           first[1].on && first[1].key == 69;
    expect("A4 below the borrowed top still cancels", cancelled, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool silent = first.size() == 1 && !first[0].on && first[0].key == 69;
    expect("releasing A4 sounds no notes (B4 stays silent)", silent, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 65, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 70, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("the passed-through note-offs pass through too", offs == 2, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing B4 stops C4 E4 G4", offs == 3, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: revert works for any switch, not only the top ----------------------
  // Borrow the 3rd top note from the previous: E becomes D, so A4 on top of degree 0
  // sounds C4 D4 G4 A4. Pressing E4 (the un-borrowed 3rd-top note) reverts the chord in
  // place: only D4 moves, and the pressed note sounds at its own key.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowThird, 1);  // Prev
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4 -> C4 D4 G4 A4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 60 && first[1].key == 62 &&
                          first[2].key == 67 && first[3].key == 69;
    expect("3rd borrowed prev: A4 sounds C4 D4 G4 A4", borrowed, describe(first));
  }

  // Suppression does not depend on the top being borrowed: with any borrow switch on,
  // keys below the top pass through. D4 is the borrowed 3rd-top note itself, so it is
  // not a cancel and does not trigger a chord either. The chord already sounds D4, so
  // the press also takes a claim on that shared voice: its release drops the claim
  // while the forwarded note-off goes through.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 62, 0.8);  // D4, below A4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 62;
    expect("D4 below the top passes through (top not borrowed)", passed,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 62, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && !first[0].on && first[0].key == 62;
    expect("its note-off passes through too", passed, describe(first));
  }

  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 64, 0.8);  // E4, the un-borrowed 3rd-top note
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool reverted = first.size() == 2 && !first[0].on && first[0].key == 62 &&
                          first[1].on && first[1].key == 64;
    expect("pressing E4 reverts the chord in place (D4 off, E4 on)", reverted,
           describe(first));
  }

  // The original trigger key is still the user's: releasing it transfers the chord to
  // the cancel key (E4) instead of stopping it.
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    timeline.run(&release);
  }
  expect("releasing A4 keeps the chord while E4 is held", g_emitted.empty(),
         describe(g_emitted));
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 64, 0.0);  // E4, now the owner
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing E4 stops the whole chord", offs == 4, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: with the top borrowed from the previous, revert comes from above --
  // Borrow the top from the previous: degree 2's stack E G A C becomes E G A B, so B4
  // sounds E4 G4 A4 B4. The un-borrowed top (C) now sits ABOVE the borrowed one: the
  // only way to revert the chord is to press it over the trigger key.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 1);  // Prev
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 64 && first[1].key == 67 &&
                          first[2].key == 69 && first[3].key == 71;
    expect("top borrowed prev: B4 sounds E4 G4 A4 B4", borrowed, describe(first));
  }
  // The whole space above the top belongs to the session: any note over B4 passes
  // through rather than triggering another chord, in-scale or not.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 74, 0.8);  // D5, above B4, in-scale
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 74;
    expect("D5 above the prev-borrowed top passes through", passed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 76, 0.8);  // E5, above B4, out of scale
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 76;
    expect("an out-of-scale note above the prev-borrowed top passes through too",
           passed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 74, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 76, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("the pass-through note-offs pass through too", offs == 2, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 72, 0.8);  // C5, the un-borrowed top, above B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool reverted = first.size() == 2 && !first[0].on && first[0].key == 71 &&
                          first[1].on && first[1].key == 72;
    expect("pressing C5 over B4 reverts the chord in place (B4 off, C5 on)", reverted,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 72, 0.0);
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool silent = first.size() == 1 && !first[0].on && first[0].key == 72;
    expect("releasing C5 sounds no notes (B4 stays silent)", silent, describe(first));
  }
  // The revert is used up: pressing C5 again passes through, and releasing B4 stops
  // whatever the chord still sounds.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 72, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 72;
    expect("pressing C5 again passes through (the revert is used up)", passed,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 72, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("the pass-through off plus releasing B4 stops E4 G4 A4 (4 offs)", offs == 4,
           describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: a pass-through press of a chord note survives the chord --------------
  // With the top and second borrowed from the next, B4 sounds C4 E4 Ab4 B4. Pressing E4
  // while it is held does not re-sound the note: the press joins the chord's shared
  // voice, so releasing the trigger key cannot stop a note the press still holds, and
  // the note dies only with the press.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);     // Next
    setup.addParam(kBorrowSecond, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4 -> C4 E4 Ab4 B4
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 64, 0.8);  // E4, already sounded by the chord
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 64;
    expect("E4 below the borrowed top passes through (and joins the chord's voice)",
           passed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);  // B4, the trigger key
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool e4Kept = first.size() == 3 && !first[0].on && !first[1].on && !first[2].on &&
                        first[0].key != 64 && first[1].key != 64 && first[2].key != 64;
    expect("releasing B4 keeps E4 sounding while the press is held", e4Kept,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 64, 0.0);  // E4, the press
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool e4Off = first.size() == 2 && !first[0].on && !first[1].on &&
                       first[0].key == 64 && first[1].key == 64;
    expect("releasing the E4 press stops the note", e4Off, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // The other order: the press predates the chord. In pass-through mode E4 sounds as a
  // plain note; when the control octave is held and B4 is triggered, the chord claims
  // the note the press already sounds instead of re-sounding it, and the press's
  // release stops it even though the chord still holds it.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);     // Next
    setup.addParam(kBorrowSecond, 2);  // Next
    timeline.run(&setup);
  }
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 64, 0.8);  // E4, nothing held in control
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 64;
    expect("E4 passes through in pass-through mode", passed, describe(first));
  }
  holdControl(&timeline, {48});
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4 -> C4 E4 Ab4 B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool noDup = first.size() == 3 && first[0].key == 60 && first[1].key == 68 &&
                       first[2].key == 71;
    expect("B4 claims the E4 the press already sounds (no duplicate note)", noDup,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 64, 0.0);  // E4, the press
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool e4Off = first.size() == 1 && !first[0].on && first[0].key == 64;
    expect("releasing the E4 press stops the note while B4 is held", e4Off,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);  // B4
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing B4 stops C4 Ab4 B4 (3 offs, E4 already gone)", offs == 3,
           describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: the revert keeps the chord's octave -----------------------------------
  // The override is in place: the chord reverts to its un-borrowed stack at the octave
  // it was triggered, no matter where the cancel note was struck. Trigger B5 (C5 E5
  // Ab5 B5) and press A4: the revert lands G5 A5 in place, not an octave below.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);     // Next
    setup.addParam(kBorrowSecond, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 83, 0.8);  // B5 -> C5 E5 Ab5 B5
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 72 && first[1].key == 76 &&
                          first[2].key == 80 && first[3].key == 83;
    expect("borrowed chord sounds C5 E5 Ab5 B5", borrowed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4, the un-borrowed top
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool reverted = first.size() == 4 && !first[0].on && first[0].key == 80 &&
                          !first[1].on && first[1].key == 83 && first[2].on &&
                          first[2].key == 79 && first[3].on && first[3].key == 81;
    expect("A4 reverts the borrow in place (Ab5 B5 off, G5 A5 on; C5 E5 stay)", reverted,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);  // A4
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool restored = first.size() == 2 && !first[0].on && !first[1].on &&
                          first[0].key == 79 && first[1].key == 81;
    expect("releasing A4 goes quiet (G5 A5 off, C5 E5 stay silent)", restored,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 83, 0.0);  // B5
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing B5 stops C5 E5 (2 offs)", offs == 2, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: the cancel note fires only from the trigger zone ------------------
  // A3 sits in the control octave (C2 root), below the trigger zone. It does NOT
  // cancel the held borrowed chord: the press is treated as an ordinary control
  // press -- silent, and the borrowed chord keeps sounding.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4 -> C4 E4 G4 B4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 60 && first[1].key == 64 &&
                          first[2].key == 67 && first[3].key == 71;
    expect("borrowed chord sounds C4 E4 G4 B4", borrowed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 57, 0.8);  // A3, the un-borrowed top, in C2
    timeline.run(&press);
  }
  expect("A3 in the control zone does not revert the borrow (silent)", g_emitted.empty(),
         describe(g_emitted));
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 57, 0.0);  // A3
    timeline.run(&release);
  }
  expect("releasing A3 is silent (the borrowed chord keeps sounding)", g_emitted.empty(),
         describe(g_emitted));
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);  // B4
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing B4 stops C4 E4 G4 B4 (4 offs)", offs == 4, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- borrowing: the 4th voice (the bottom) borrows too --------------------------
  // C major 6th, the 4th borrowed from the next: A4 on top of degree 0 sounds
  // D4 E4 G4 A4 instead of C4 E4 G4 A4. Pressing C4 (the chord's own un-borrowed 4th,
  // below the top) reverts the chord in place: D4 goes off, C4 on.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowFourth, 2);  // Next
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});  // C2: C major 6th in force
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 62 && first[1].key == 64 &&
                          first[2].key == 67 && first[3].key == 69;
    expect("4th borrowed next: A4 sounds D4 E4 G4 A4", borrowed, describe(first));
  }
  // With a borrow switch on, keys below the top pass through rather than triggering
  // their own chord: F4 is in-scale but neither a cancel note nor the top.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 65, 0.8);  // F4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 65;
    expect("F4 below the borrowed chord passes through", passed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 65, 0.0);  // F4
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && !first[0].on && first[0].key == 65;
    expect("the F4 pass-through note-off passes through too", passed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);  // C4, the un-borrowed 4th
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool cancelled = first.size() == 2 && !first[0].on && first[0].key == 62 &&
                           first[1].on && first[1].key == 60;
    expect("pressing C4 reverts the 4th borrow (D4 off, C4 on)", cancelled,
           describe(first));
  }
  // Releasing the cancel note ends the un-borrowed form: C4 goes quiet, the borrowed
  // D4 stays silent (a release sounds no new notes).
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);  // C4
    timeline.run(&release);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool silentRestore = first.size() == 1 && !first[0].on && first[0].key == 60;
    expect("releasing C4 goes quiet (C4 off, D4 stays silent)", silentRestore,
           describe(first));
  }
  // Releasing the trigger key stops whatever the chord still sounds.
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);  // A4
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing A4 stops E4 G4 A4 (3 offs)", offs == 3, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- contrary motion -----------------------------------------------------------
  // C major 6th, close voicing, no borrow: A4 sounds C4 E4 G4 A4, bottom C4. With
  // contrary motion on, an in-scale press above the session key sounds its own chord
  // plus the contrary note (the scale walked down from the bottom by the steps
  // between the keys), and the session's original chord yields: its notes go off.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kContraryMotion, 1);  // On
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});  // C2: C major 6th in force
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4 -> C4 E4 G4 A4, session starts
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool chord = first.size() == 4 && first[0].key == 60 && first[1].key == 64 &&
                       first[2].key == 67 && first[3].key == 69;
    expect("contrary on: A4 sounds C4 E4 G4 A4", chord, describe(first));
  }
  // B4 is one scale step above A4 (A, B): one step down from C4 is B3, added to B4's
  // own chord D4 F4 Ab4 B4. The session's chord yields: C4 E4 G4 A4 go off.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);
    timeline.run(&press);
  }
  {
    int ons = 0, offs = 0;
    for (const auto &e : g_emitted) (e.on ? ons : offs)++;
    const std::vector<int> keys = onKeys();
    const bool withContrary = ons == 5 && offs == 4 && keys.size() == 5 &&
                              keys[0] == 59 && keys[1] == 62 && keys[2] == 65 &&
                              keys[3] == 68 && keys[4] == 71;
    expect("B4 over the session adds B3 and yields the session chord", withContrary,
           describe(g_emitted));
  }
  // C5 is two scale steps above A4 (A, B, C): two steps down from C4 is A3, added to
  // C5's own chord E3 G3 A4 C5. The session chord is already gone, and A4 is still
  // held, so the session (and its bottom) survive for the walk.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 72, 0.8);
    timeline.run(&press);
  }
  {
    int ons = 0;
    for (const auto &e : g_emitted)
      if (e.on) ++ons;
    const std::vector<int> keys = onKeys();
    const bool newNotes = ons == 5 && keys.size() == 5 && keys[0] == 57 && keys[1] == 64 &&
                          keys[2] == 67 && keys[3] == 69 && keys[4] == 72;
    expect("C5 over the session adds A3 (the walk still runs from C4)", newNotes,
           describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 72, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing C5 stops its chord and A3 (5 offs)", offs == 5, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing B4 stops its chord and B3 (5 offs)", offs == 5, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);  // A4, the session key: ends it
    timeline.run(&release);
  }
  expect("releasing A4 is silent (its chord already yielded)", g_emitted.empty(),
         describe(g_emitted));
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // An out-of-scale press during the session passes through and leaves the session
  // and its chord intact: B4 afterwards still gets its contrary note against A4 and
  // yields the session chord.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kContraryMotion, 1);
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4, session starts
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 73, 0.8);  // C#5, out of scale
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool passed = first.size() == 1 && first[0].on && first[0].key == 73;
    expect("an out-of-scale press passes through (no contrary note)", passed,
           describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4, still over the A4 session
    timeline.run(&press);
  }
  {
    int ons = 0, offs = 0;
    for (const auto &e : g_emitted) (e.on ? ons : offs)++;
    const std::vector<int> keys = onKeys();
    const bool withContrary = ons == 5 && offs == 4 && keys.size() == 5 &&
                              keys[0] == 59 && keys[1] == 62 && keys[2] == 65 &&
                              keys[3] == 68 && keys[4] == 71;
    expect("B4 still gets B3 from the A4 session and yields its chord", withContrary,
           describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 73, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releases stop the pass-through and B4's chord with B3 (6 offs)", offs == 6,
           describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("releasing A4 (chord already yielded) and the control note is silent",
         g_emitted.empty(), describe(g_emitted));
  g_emitted.clear();

  // Contrary motion disables the borrow revert: with the top borrowed from the next,
  // B4 sounds C4 E4 G4 B4, and pressing A4 (the un-borrowed top, below B4) triggers
  // its own chord instead of reverting the borrow.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);  // Next
    setup.addParam(kContraryMotion, 1);
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);  // B4 -> C4 E4 G4 B4, session starts
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool borrowed = first.size() == 4 && first[0].key == 60 && first[1].key == 64 &&
                          first[2].key == 67 && first[3].key == 71;
    expect("borrowed chord sounds C4 E4 G4 B4 (contrary on)", borrowed, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4, the un-borrowed top
    timeline.run(&press);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    const std::vector<Emitted> first = g_emitted;
    // A4's own borrowed chord (degree 7: C# D F A) is B3 D3 F3 A4. It sits below the
    // session key, so no contrary note joins it, and nothing is released -- the
    // revert is off.
    const bool triggered = offs == 0 && first.size() == 4 &&
                           first[0].key == 59 && first[1].key == 62 && first[2].key == 65 &&
                           first[3].key == 69;
    expect("pressing A4 triggers its chord instead of reverting the borrow",
           triggered, describe(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing A4 stops its chord (4 offs)", offs == 4, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing B4 stops C4 E4 G4 B4 (4 offs)", offs == 4, describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("the control release is silent", g_emitted.empty(), describe(g_emitted));

  // --- note velocity scaling ----------------------------------------------------
  // Each note a trigger generates sounds at the trigger note's velocity times its own
  // percentage: here 4th (bottom) 50%, 3rd 100%, 2nd 150% and top 200% (the numbers
  // count from the top, as in the Drop voicing names). A trigger at 0.8
  // therefore comes out at 0.4, 0.8, 1.0 and 1.0 -- the over-100% values amplify and
  // clamp at the top of the velocity range. The contrary note runs at 75%.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kVelBottom, 0.5);
    setup.addParam(kVelSecond, 1.0);
    setup.addParam(kVelThird, 1.5);
    setup.addParam(kVelTop, 2.0);
    setup.addParam(kVelContrary, 0.75);
    setup.addParam(kContraryMotion, 1);  // On
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});  // C2: C major 6th in force
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8);  // A4 -> C4 E4 G4 A4
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool scaled = first.size() == 4 && first[0].key == 60 && first[1].key == 64 &&
                        first[2].key == 67 && first[3].key == 69 &&
                        std::abs(first[0].velocity - 0.4) < 1e-6 &&
                        std::abs(first[1].velocity - 0.8) < 1e-6 &&
                        first[2].velocity == 1.0 && first[3].velocity == 1.0;
    expect("chord notes sound at the trigger velocity times their percentage (clamped to 1.0)",
           scaled, describeVel(first));
  }
  // B4 over the A4 session: B4's own chord D4 F4 Ab4 B4 at the scaled velocities, then
  // the contrary note B3 at 75% of the press (0.6). The session chord yields after.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> first = g_emitted;
    const bool scaled = first.size() == 9 &&
                        first[0].on && first[0].key == 62 &&
                        std::abs(first[0].velocity - 0.4) < 1e-6 &&
                        first[1].on && first[1].key == 65 &&
                        std::abs(first[1].velocity - 0.8) < 1e-6 &&
                        first[2].on && first[2].key == 68 && first[2].velocity == 1.0 &&
                        first[3].on && first[3].key == 71 && first[3].velocity == 1.0 &&
                        first[4].on && first[4].key == 59 &&
                        std::abs(first[4].velocity - 0.6) < 1e-6 &&
                        !first[5].on && !first[6].on && !first[7].on && !first[8].on;
    expect("the contrary note takes its own percentage; the session chord yields",
           scaled, describeVel(first));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0);
    timeline.run(&release);
  }
  {
    int offs = 0;
    for (const auto &e : g_emitted)
      if (!e.on) ++offs;
    expect("releasing B4 stops its chord and the contrary note (5 offs)", offs == 5,
           describe(g_emitted));
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0);  // A4, the session key
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  expect("releasing A4 and the control note is silent (its chord already yielded)",
         g_emitted.empty(), describe(g_emitted));
  g_emitted.clear();

  // --- custom mode and recording ────────────────────────────────────────────────
  // A custom mode: the recorded scale replaces the auto-derived one. The mode switch,
  // Record, and Clear all go through the plugin's own GuiState request path, the way
  // a GUI drives them.
  reset(plugin, &timeline);
  bhl::GuiState *gui = static_cast<bhl::GuiState *>(bhl_dev_gui_state(plugin));
  expect("custom: starts in auto mode", gui->customMode.load(std::memory_order_relaxed) == 0);

  gui->request(bhl::GuiState::Request::ScaleMode, 1.0);
  timeline.runFor(2);
  expect("custom: the mode switch takes effect", gui->customMode.load(std::memory_order_relaxed) == 1);

  // Recording armed with nothing recorded yet: trigger presses pass through even with
  // notes held in the control zone.
  gui->request(bhl::GuiState::Request::RecordStart);
  timeline.runFor(2);
  expect("custom: recording is armed", gui->recording.load(std::memory_order_relaxed) == 1);
  g_emitted.clear();
  holdControl(&timeline, {48, 50, 52});  // C D E (pcs 0, 2, 4)
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> e = g_emitted;
    const bool passThrough = e.size() == 1 && e[0].on && e[0].key == 60;
    expect("custom: pass-through while recording with no recorded scale", passThrough,
           describe(e));
  }
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    timeline.run(&release);
  }
  g_emitted.clear();

  // Finish the recording with 5 more distinct notes (total 8).
  {
    InputEvents more;
    more.addNote(CLAP_EVENT_NOTE_ON, 0, 53, 0.8);  // F: pc 5
    more.addNote(CLAP_EVENT_NOTE_ON, 0, 55, 0.8);  // G: pc 7
    more.addNote(CLAP_EVENT_NOTE_ON, 0, 57, 0.8);  // A: pc 9
    more.addNote(CLAP_EVENT_NOTE_ON, 0, 58, 0.8);  // A#: pc 10
    more.addNote(CLAP_EVENT_NOTE_ON, 0, 59, 0.8);  // B: pc 11
    timeline.run(&more);
  }
  {
    const bool done = gui->recording.load(std::memory_order_relaxed) == 0 &&
                      gui->customMask.load(std::memory_order_relaxed) != 0;
    expect("custom: recording ends on the 8th note and latches the scale", done,
           "mask=" + std::to_string(gui->customMask.load(std::memory_order_relaxed)));
    expect("custom: the recorded mask is the 8 pitch classes",
           (gui->customMask.load(std::memory_order_relaxed) &
            ((1u << 11) | (1u << 10) | (1u << 9) | (1u << 7) | (1u << 5) | (1u << 4) | (1u << 2) | (1u << 0))) ==
               ((1u << 11) | (1u << 10) | (1u << 9) | (1u << 7) | (1u << 5) | (1u << 4) | (1u << 2) | (1u << 0)));
  }

  // The held keys keep the recorded scale in force; C3 stacks the custom chord.
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool chord = keys.size() == 4 && keys[0] == 52 && keys[1] == 55 && keys[2] == 58 && keys[3] == 60;
    expect("custom: C3 plays the recorded scale's chord (E G A# C)", chord, describe(g_emitted));
  }
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    timeline.run(&release);
  }
  g_emitted.clear();

  // Release the held control notes: nothing is in force, the trigger passes through.
  {
    InputEvents rel;
    for (int k : {48, 50, 52, 53, 55, 57, 58, 59}) rel.addNote(CLAP_EVENT_NOTE_OFF, 0, k, 0.0);
    timeline.run(&rel);
  }
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> e = g_emitted;
    const bool passThrough = e.size() == 1 && e[0].on && e[0].key == 60;
    expect("custom: pass-through when nothing is held", passThrough, describe(e));
  }
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    timeline.run(&release);
  }
  g_emitted.clear();

  // Hold C again so the scale is in force for the clear check.
  holdControl(&timeline, {48});
  timeline.runFor(1);
  gui->request(bhl::GuiState::Request::Clear);
  timeline.runFor(2);
  {
    expect("custom: clear discards the scale",
           gui->customMask.load(std::memory_order_relaxed) == 0);
  }
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<Emitted> e = g_emitted;
    const bool passThrough = e.size() == 1 && e[0].on && e[0].key == 60;
    expect("custom: pass-through after clear", passThrough, describe(e));
  }
  {
    InputEvents rel;
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&rel);
  }
  g_emitted.clear();

  // Recording starts by discarding the previous scale in force.
  holdControl(&timeline, {48, 50});
  timeline.runFor(2);
  gui->request(bhl::GuiState::Request::RecordStart);
  timeline.runFor(2);
  expect("custom: recording start discards the scale in force",
         gui->customMask.load(std::memory_order_relaxed) == 0);
  expect("custom: recording is armed again", gui->recording.load(std::memory_order_relaxed) == 1);
  gui->request(bhl::GuiState::Request::RecordCancel);
  timeline.runFor(2);
  expect("custom: cancel leaves the scale discarded but armed state off",
         gui->recording.load(std::memory_order_relaxed) == 0);
  {
    InputEvents rel;
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 50, 0.0);
    timeline.run(&rel);
  }
  g_emitted.clear();

  // --- state save/load: legacy v7 migration ------------------------------------
  {
    // v8 appended the five output channel parameters, so a v7 blob carries fourteen
    // params where v8 carries nineteen. The file's own params load; the new ones keep
    // whatever the plugin already had -- here a channel set before the load, which the
    // file knows nothing about and must not overwrite.
    struct MemCtx3 { std::vector<uint8_t> *bytes; size_t pos = 0; };

    std::vector<uint8_t> v7;
    auto append = [&v7](double d) {
      uint8_t b[8];
      memcpy(b, &d, 8);
      v7.insert(v7.end(), b, b + 8);
    };
    append(7.0);   // version
    append(14.0);  // the parameter count the writing build had
    append(0.0);   // voicing
    append(48.0);  // control root
    append(55.0);  // trigger start -- a value the file is the only source for
    append(0.0);   // borrow top
    append(0.0);   // borrow second
    append(0.0);   // borrow third
    append(0.0);   // contrary
    append(1.0);   // vel bottom
    append(1.0);   // vel second
    append(1.0);   // vel third
    append(1.0);   // vel top
    append(1.0);   // vel contrary
    append(0.0);   // borrow fourth
    append(0.0);   // inversion
    append(0.0);   // selection (C major 6th)
    append(0.0);   // custom mode
    append(0.0);   // custom mask

    MemCtx3 ctx{&v7, 0};
    auto read = [](const clap_istream_t *istream, void *buffer, uint64_t size) -> int64_t {
      auto *ctx = static_cast<MemCtx3 *>(istream->ctx);
      if (ctx->pos + size > ctx->bytes->size()) return 0;
      memcpy(buffer, ctx->bytes->data() + ctx->pos, size);
      ctx->pos += size;
      return (int64_t)size;
    };
    auto *stateExt3 = static_cast<const clap_plugin_state_t *>(
        plugin->get_extension(plugin, CLAP_EXT_STATE));

    // A channel set before the load, which the v7 blob cannot mention.
    {
      InputEvents setup;
      setup.addParam(kChanTop, 6);
      timeline.run(&setup);
    }

    clap_istream_t in = {&ctx, read};
    const bool ok = stateExt3->load(plugin, &in);
    expect("state: v7 blob loads", ok);
    const auto *paramsExt = static_cast<const clap_plugin_params_t *>(
        plugin->get_extension(plugin, CLAP_EXT_PARAMS));
    double triggerStart = 0, chanTop = 0;
    if (paramsExt)
    {
      paramsExt->get_value(plugin, kTriggerStart, &triggerStart);
      paramsExt->get_value(plugin, kChanTop, &chanTop);
    }
    expect("state: v7 restores the parameters it carries", std::lround(triggerStart) == 55,
           "trigger start=" + std::to_string(triggerStart));
    expect("state: v7 leaves the newer parameters alone", std::lround(chanTop) == 6,
           "channel top=" + std::to_string(chanTop));
    expect("state: v7 loads as auto mode", gui->customMode.load(std::memory_order_relaxed) == 0);
  }

  // --- state save/load: legacy v5 migration ─────────────────────────────────────
  {
    // A v5 blob is the same as v7 minus the last two doubles; it loads as auto with
    // an empty custom scale.
    struct MemCtx2 { std::vector<uint8_t> *bytes; size_t pos = 0; };

    std::vector<uint8_t> v5;
    auto append = [&v5](double d) {
      uint8_t b[8];
      memcpy(b, &d, 8);
      v5.insert(v5.end(), b, b + 8);
    };
    append(5.0);  // version
    append(14.0); // kNumParams
    append(0.0);  // voicing
    append(48.0); // control root
    append(60.0); // trigger start
    append(0.0);  // borrow top
    append(0.0);  // borrow second
    append(0.0);  // borrow third
    append(0.0);  // contrary
    append(1.0);  // vel bottom
    append(1.0);  // vel second
    append(1.0);  // vel third
    append(1.0);  // vel top
    append(1.0);  // vel contrary
    append(0.0);  // borrow fourth
    append(0.0);  // inversion
    append(0.0);  // selection (C major 6th)

    MemCtx2 ctx{&v5, 0};
    auto read = [](const clap_istream_t *istream, void *buffer, uint64_t size) -> int64_t {
      auto *ctx = static_cast<MemCtx2 *>(istream->ctx);
      if (ctx->pos + size > ctx->bytes->size()) return 0;
      memcpy(buffer, ctx->bytes->data() + ctx->pos, size);
      ctx->pos += size;
      return (int64_t)size;
    };
    auto *stateExt2 = static_cast<const clap_plugin_state_t *>(
        plugin->get_extension(plugin, CLAP_EXT_STATE));
    clap_istream_t in = {&ctx, read};
    const bool ok = stateExt2->load(plugin, &in);
    expect("state: v5 blob loads", ok);
    expect("state: v5 loads as auto mode", gui->customMode.load(std::memory_order_relaxed) == 0);
    expect("state: v5 loads with an empty custom scale",
           gui->customMask.load(std::memory_order_relaxed) == 0);
  }

  // Switching back to auto mode restores the auto latch; the held notes identify the
  // scale again.
  gui->request(bhl::GuiState::Request::ScaleMode, 0.0);
  holdControl(&timeline, {48});
  timeline.runFor(2);
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
  }
  {
    const std::vector<int> keys = onKeys();
    const bool chord = keys.size() == 4 && keys[0] == 52 && keys[1] == 55 && keys[2] == 57 && keys[3] == 60;
    expect("custom: back to auto -- held notes identify the scale again (C3 stack)", chord,
           describe(g_emitted));
  }
  {
    InputEvents rel;
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&rel);
  }
  g_emitted.clear();

  // --- output channels ----------------------------------------------------------
  // Each generated note can leave on a channel of its own, so a host can route the
  // voices of one chord to different tracks. 0 (the default) means the channel of the
  // key that triggered the chord; 1..16 are fixed channels, labelled 1-based.
  reset(plugin, &timeline);
  holdControl(&timeline, {48});  // C2: C major 6th in force

  // Follow: the whole chord leaves on the channel the key arrived on.
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8, 3);
    timeline.run(&press);
  }
  {
    const std::string got = describeOnChan(g_emitted);
    expect("channel: follow keeps the chord on the pressed key's channel",
           got == "52@ch3 55@ch3 57@ch3 60@ch3", got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0, 3);
    timeline.run(&release);
  }
  g_emitted.clear();

  // A fixed channel moves just that voice: the top note to channel 5 (0-based 4).
  {
    InputEvents setup;
    setup.addParam(kChanTop, 5);
    timeline.run(&setup);
  }
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8, 3);
    timeline.run(&press);
  }
  {
    const std::string got = describeOnChan(g_emitted);
    expect("channel: a fixed channel moves only that voice",
           got == "52@ch3 55@ch3 57@ch3 60@ch4", got);
  }
  // The note-off goes out on the channel the note sounded on, not on the key's.
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0, 3);
    timeline.run(&release);
  }
  {
    const std::string got = describeChan(g_emitted);
    expect("channel: every note-off follows its own note-on's channel",
           got == "off:52@ch3 off:55@ch3 off:57@ch3 off:60@ch4", got);
  }
  g_emitted.clear();

  // All four voices on their own channel. The parameters are labelled from the top --
  // Channel 4th is the bottom note -- while the ids are named from the bottom, as the
  // velocity ids are: kChanBottom is the 4th, kChanSecond the 3rd, kChanThird the 2nd.
  {
    InputEvents setup;
    setup.addParam(kChanBottom, 2);  // the bottom note
    setup.addParam(kChanSecond, 3);
    setup.addParam(kChanThird, 4);
    setup.addParam(kChanTop, 5);     // the top note
    timeline.run(&setup);
  }
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8, 3);
    timeline.run(&press);
  }
  {
    const std::string got = describeOnChan(g_emitted);
    expect("channel: each voice can sit on its own channel",
           got == "52@ch1 55@ch2 57@ch3 60@ch4", got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0, 3);
    timeline.run(&release);
  }
  g_emitted.clear();

  // A re-trigger keeps each voice's channel: the released chord's offs and the new
  // chord's ons both carry the channels their voices were set to.
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8, 3);
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents restrike;
    restrike.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.9, 3);
    timeline.run(&restrike);
  }
  {
    const std::string got = describeChan(g_emitted);
    expect("channel: a re-trigger releases and re-sounds on the same channels",
           got == "off:52@ch1 off:55@ch2 off:57@ch3 off:60@ch4 "
                  "on:52@ch1 on:55@ch2 on:57@ch3 on:60@ch4",
           got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0, 3);
    timeline.run(&release);
  }
  g_emitted.clear();

  // A pass-through note is forwarded with its own channel: only generated notes move.
  // Eb5 is outside C major 6th diminished, so it passes through rather than triggering.
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 75, 0.8, 7);
    timeline.run(&press);
  }
  {
    const std::string got = describeOnChan(g_emitted);
    expect("channel: a pass-through note keeps its own channel", got == "75@ch7", got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 75, 0.0, 7);
    timeline.run(&release);
  }
  g_emitted.clear();
  reset(plugin, &timeline);

  // The contrary note has a channel of its own too.
  {
    InputEvents setup;
    setup.addParam(kContraryMotion, 1);
    setup.addParam(kChanContrary, 9);
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8, 3);  // A4: the session starts
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 71, 0.8, 3);  // B4 over the session
    timeline.run(&press);
  }
  {
    // B4's chord D4 F4 Ab4 B4 follows the key's channel, its contrary note B3 does not.
    const std::string got = describeOnChan(g_emitted);
    expect("channel: the contrary note leaves on its own channel",
           got == "62@ch3 65@ch3 68@ch3 71@ch3 59@ch8", got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 71, 0.0, 3);
    timeline.run(&release);
  }
  {
    const std::string got = describeChan(g_emitted);
    expect("channel: the contrary note-off follows its own channel",
           got.find("off:59@ch8") != std::string::npos, got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0, 3);
    timeline.run(&release);
  }
  g_emitted.clear();

  // --- output channels through the borrow revert ------------------------------------
  // The revert rewrites a held chord's voice list in place, releasing some voices and
  // claiming others; both halves have to keep the channel their voice was set to.
  reset(plugin, &timeline);
  {
    InputEvents setup;
    setup.addParam(kBorrowTop, 2);      // Next
    setup.addParam(kBorrowSecond, 2);   // Next
    // Two voices pinned, the third left following the key: C5 to channel 2, E5 to
    // channel 3, Ab5 follows the press (channel 3), B5 to channel 5.
    setup.addParam(kChanBottom, 2);
    setup.addParam(kChanSecond, 3);
    setup.addParam(kChanTop, 5);
    timeline.run(&setup);
  }
  holdControl(&timeline, {48});
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 83, 0.8, 3);  // B5 -> C5 E5 Ab5 B5
    timeline.run(&press);
  }
  g_emitted.clear();
  {
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 69, 0.8, 3);  // A4 reverts the borrow in place
    timeline.run(&press);
  }
  {
    // Ab5 and B5 go off on the channels their voices were set to; G5 and A5 come in on
    // those same two channels, while C5 and E5 stay untouched.
    const std::string got = describeChan(g_emitted);
    expect("channel: the revert releases and claims on each voice's channel",
           got == "off:80@ch3 off:83@ch4 on:79@ch3 on:81@ch4", got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 69, 0.0, 3);  // A4 ends the un-borrowed form
    timeline.run(&release);
  }
  {
    // The borrowed shape is only re-claimed where it already sounds, so nothing new is
    // sounded; the two un-borrowed notes go quiet on their own channels.
    const std::string got = describeChan(g_emitted);
    expect("channel: ending the un-borrowed form releases on each voice's channel",
           got == "off:79@ch3 off:81@ch4", got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 83, 0.0, 3);  // B5
    timeline.run(&release);
  }
  {
    const std::string got = describeChan(g_emitted);
    expect("channel: releasing the trigger key releases every voice on its channel",
           got == "off:72@ch1 off:76@ch2", got);
  }
  g_emitted.clear();
  {
    InputEvents release;
    release.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&release);
  }
  reset(plugin, &timeline);

  // --- state save/load ──────────────────────────────────────────────────────────
  // The custom scale and the auto latch ride in the state blob;
  // a save followed by a load brings everything back.
  reset(plugin, &timeline);
  {
    auto *stateExt = static_cast<const clap_plugin_state_t *>(
        plugin->get_extension(plugin, CLAP_EXT_STATE));

    // In-memory streams, both ways.
    struct MemStream {
      std::vector<uint8_t> bytes;
      size_t pos = 0;
    };
    struct MemCtx {
      MemStream *s;
    };

    // The save writes the blob.
    MemStream mem{{}, 0};
    MemCtx memCtx{&mem};
    auto write = [](const clap_ostream_t *ostream, const void *buffer, uint64_t size) -> int64_t {
      const auto *ctx = static_cast<const MemCtx *>(ostream->ctx);
      ctx->s->bytes.insert(ctx->s->bytes.end(), static_cast<const uint8_t *>(buffer),
                          static_cast<const uint8_t *>(buffer) + size);
      return (int64_t)size;
    };
    clap_ostream_t outStream = {&memCtx, write};
    const bool saved = stateExt->save(plugin, &outStream);
    expect("state: save succeeds", saved);

    // The blob writes a version we know about.
    expect("state: saved layout is version 8", mem.bytes.size() > 8 &&
                                                 (*reinterpret_cast<const double *>(mem.bytes.data())) == 8.0,
           "bytes=" + std::to_string(mem.bytes.size()));

    // Read back through the plugin's own load on the same instance.
    auto read = [](const clap_istream_t *istream, void *buffer, uint64_t size) -> int64_t {
      const auto *ctx = static_cast<const MemCtx *>(istream->ctx);
      if (ctx->s->pos + size > ctx->s->bytes.size()) return 0;
      memcpy(buffer, ctx->s->bytes.data() + ctx->s->pos, size);
      ctx->s->pos += size;
      return (int64_t)size;
    };
    MemCtx readCtx{&mem};
    clap_istream_t inStream = {&readCtx, read};
    const bool loaded = stateExt->load(plugin, &inStream);
    expect("state: load succeeds", loaded);
    const int latchBefore = gui->selection.load(std::memory_order_relaxed);
    const int latchAfter = gui->selection.load(std::memory_order_relaxed);
    expect("state: the auto latch is restored", latchBefore == latchAfter,
           "before=" + std::to_string(latchBefore) + " after=" + std::to_string(latchAfter));
    expect("state: auto mode is restored", gui->customMode.load(std::memory_order_relaxed) == 0);

    // Set up a custom scale, then round-trip it.
    gui->request(bhl::GuiState::Request::ScaleMode, 1.0);
    gui->request(bhl::GuiState::Request::RecordStart);
    holdControl(&timeline, {48, 50, 52, 53, 55, 57, 58, 59});
    {
      MemStream mem2{{}, 0};
      MemCtx mem2Ctx{&mem2};
      clap_ostream_t out2 = {&mem2Ctx, write};
      const bool saved2 = stateExt->save(plugin, &out2);
      expect("state: custom round trip saves", saved2);

      // Clear the fields and restore.
      gui->request(bhl::GuiState::Request::Clear);
      gui->request(bhl::GuiState::Request::ScaleMode, 1.0);
      timeline.runFor(2);
      expect("state: the scale was cleared before the reload",
             gui->customMask.load(std::memory_order_relaxed) == 0);

      auto read2 = [](const clap_istream_t *istream, void *buffer, uint64_t size) -> int64_t {
        const auto *ctx = static_cast<const MemCtx *>(istream->ctx);
        if (ctx->s->pos + size > ctx->s->bytes.size()) return 0;
        memcpy(buffer, ctx->s->bytes.data() + ctx->s->pos, size);
        ctx->s->pos += size;
        return (int64_t)size;
      };
      MemCtx read2Ctx{&mem2};
      clap_istream_t in2 = {&read2Ctx, read2};
      const bool loaded2 = stateExt->load(plugin, &in2);
      expect("state: custom round trip loads", loaded2);

      expect("state: mode is restored", gui->customMode.load(std::memory_order_relaxed) == 1);
      expect("state: the scale is restored",
             gui->customMask.load(std::memory_order_relaxed) != 0);
    }
    // Tidy up: release the held notes and record again.
    {
      InputEvents rel;
      for (int k : {48, 50, 52, 53, 55, 57, 58, 59}) rel.addNote(CLAP_EVENT_NOTE_OFF, 0, k, 0.0);
      timeline.run(&rel);
    }
    g_emitted.clear();
  }

  // --- state save/load: legacy v6 migration ------------------------------------
  {
    // v6 carries a custom-scale name (33 bytes) after the mask; it must be
    // consumed and discarded, with mode/mask restored like v7+.
    struct MemCtx6 { std::vector<uint8_t> *bytes; size_t pos = 0; };
    std::vector<uint8_t> v6;
    auto append = [&v6](double d) {
      uint8_t b[8];
      memcpy(b, &d, 8);
      v6.insert(v6.end(), b, b + 8);
    };
    append(6.0);   // version
    append(14.0);  // parameter count of the writing build
    append(0.0);   // voicing
    append(48.0);  // control root
    append(55.0);  // trigger start
    append(0.0);   // borrow top
    append(0.0);   // borrow second
    append(0.0);   // borrow third
    append(0.0);   // contrary
    append(1.0);   // vel bottom
    append(1.0);   // vel second
    append(1.0);   // vel third
    append(1.0);   // vel top
    append(1.0);   // vel contrary
    append(0.0);   // borrow fourth
    append(0.0);   // inversion
    append(0.0);   // selection (C major 6th)
    append(1.0);   // custom mode
    append(2997.0);  // custom mask: C D E F G Ab A B (8 bits)
    append(0.0);   // name length (discarded)
    const char name[] = "old name";
    v6.insert(v6.end(), name, name + sizeof(name));  // 9 bytes, padded to 33 below
    v6.insert(v6.end(), 33 - sizeof(name), 0);
    MemCtx6 ctx{&v6, 0};
    auto read = [](const clap_istream_t *istream, void *buffer, uint64_t size) -> int64_t {
      auto *c = static_cast<MemCtx6 *>(istream->ctx);
      if (c->pos + size > c->bytes->size()) return 0;
      memcpy(buffer, c->bytes->data() + c->pos, size);
      c->pos += size;
      return (int64_t)size;
    };
    auto *stateExt6 = static_cast<const clap_plugin_state_t *>(
        plugin->get_extension(plugin, CLAP_EXT_STATE));
    clap_istream_t in = {&ctx, read};
    expect("state: v6 blob loads", stateExt6->load(plugin, &in));
    expect("state: v6 restores custom mode", gui->customMode.load(std::memory_order_relaxed) == 1);
    expect("state: v6 restores custom mask",
           gui->customMask.load(std::memory_order_relaxed) == 2997);

    // Invalid auto selections are rejected wholesale, leaving state untouched:
    // Custom (family 5) as an auto latch, and DimComb with keyPc 5 (> 2).
    const int selBefore = gui->selection.load(std::memory_order_relaxed);
    for (int badSel : {60, 4 * 12 + 5}) {
      std::vector<uint8_t> bad;
      auto app = [&bad](double d) { uint8_t b[8]; memcpy(b, &d, 8); bad.insert(bad.end(), b, b + 8); };
      app(7.0); app(14.0);
      for (int i = 0; i < 14; ++i) app(0.0);
      app((double)badSel); app(0.0); app(0.0);
      MemCtx6 bctx{&bad, 0};
      clap_istream_t bin = {&bctx, read};
      expect("state: invalid selection rejected", !stateExt6->load(plugin, &bin));
    }
    expect("state: rejected load leaves selection untouched",
           gui->selection.load(std::memory_order_relaxed) == selBefore);
  }

  // --- paramsTextToValue: trailing junk is rejected -----------------------------
  {
    auto *paramsExt = static_cast<const clap_plugin_params_t *>(
        plugin->get_extension(plugin, CLAP_EXT_PARAMS));
    double out = -1;
    expect("text: \"75%\" -> 0.75", paramsExt->text_to_value(plugin, kVelBottom, "75%", &out) && out == 0.75);
    expect("text: \"75x\" rejected", !paramsExt->text_to_value(plugin, kVelBottom, "75x", &out));
    expect("text: \"48abc\" rejected", !paramsExt->text_to_value(plugin, kControlRoot, "48abc", &out));
    expect("text: \"48\" -> 48", paramsExt->text_to_value(plugin, kControlRoot, "48", &out) && out == 48);
  }

  // --- zone overlap: trigger start below control root ---------------------------
  {
    reset(plugin, &timeline);
    InputEvents zones;
    zones.addParam(kTriggerStart, 36);  // below control root 48
    timeline.run(&zones);
    holdControl(&timeline, {48});
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 40, 0.8);  // >= 36, < 48: trigger, not control
    timeline.run(&press);
    const std::vector<int> keys = onKeys();
    expect("zone: trigger extends below control root when triggerStart < controlRoot",
           keys.size() == 4 && keys.back() == 40, describe(g_emitted));
    InputEvents rel;
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 40, 0.0);
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&rel);
    g_emitted.clear();
  }

  // --- acquireVoice failure: refused note-ons leave no phantom voices ----------
  {
    reset(plugin, &timeline);
    holdControl(&timeline, {48});
    g_failNoteOnCount = 4;  // refuse all four chord voices
    InputEvents press;
    press.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press);
    expect("acquireVoice: refused note-ons emit nothing", g_emitted.empty(), describe(g_emitted));
    g_emitted.clear();
    InputEvents rel;
    rel.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    timeline.run(&rel);
    expect("acquireVoice: no phantom note-offs after refusal", g_emitted.empty(), describe(g_emitted));
    g_emitted.clear();
    InputEvents press2;
    press2.addNote(CLAP_EVENT_NOTE_ON, 0, 60, 0.8);
    timeline.run(&press2);
    const std::vector<int> keys = onKeys();
    expect("acquireVoice: chord sounds again after refusals (no leaked slots)",
           keys.size() == 4 && keys[0] == 52 && keys[3] == 60, describe(g_emitted));
    InputEvents rel2;
    rel2.addNote(CLAP_EVENT_NOTE_OFF, 0, 60, 0.0);
    rel2.addNote(CLAP_EVENT_NOTE_OFF, 0, 48, 0.0);
    timeline.run(&rel2);
    g_emitted.clear();
  }

  // --- GuiState request queue full: drop must not mirror ------------------------
  {
    reset(plugin, &timeline);
    auto flushFn = gui->requestFlush;
    auto flushCtx = gui->requestFlushContext;
    gui->requestFlush = nullptr;
    for (int i = 0; i < bhl::GuiState::kRequestCapacity; ++i)
      gui->request(bhl::GuiState::Request::Voicing, 1.0);
    gui->request(bhl::GuiState::Request::Voicing, 2.0);  // queue full: dropped
    expect("gui queue: full-queue drop does not mirror",
           gui->voicing.load(std::memory_order_relaxed) == 1);
    gui->requestFlush = flushFn;
    gui->requestFlushContext = flushCtx;
    timeline.runFor(2);
    expect("gui queue: dropped request never applies",
           gui->voicing.load(std::memory_order_relaxed) == 1);
    reset(plugin, &timeline);
  }

  plugin->stop_processing(plugin);
  plugin->destroy(plugin);
  bhl_entry_deinit();

  if (g_failures)
  {
    printf("\n%d basic check(s) failed\n", g_failures);
    return 1;
  }
  printf("\nall basic checks passed\n");
  return 0;
}
