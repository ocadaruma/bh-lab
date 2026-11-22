// bh-lab core: the format-agnostic plugin logic.
//
// Everything the plugin does -- zone classification, scale identification, chord
// triggering, borrowing/override/contrary-motion bookkeeping, voice pooling,
// parameter handling, state, and the GUI state the view draws -- lives here, free
// of any plugin format. A format adapter (CLAP for the macOS AUv2, AUv3 for
// iPad, the dev host) converts its host's events into bhl::Event, hands them to
// bhlProcess with a bhl::Sink, and pushes whatever the Sink reports back out.
//
// Thread discipline: bhlProcess/bhlFlush/bhlReset run on the audio thread;
// bhlSaveState/bhlLoadState/bhlSetParam on the main thread. Parameters are atomics;
// the GUI state is documented in bhl_gui.h.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "bhl_gui.h"
#include "chord_engine.h"

namespace bhl
{

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------

constexpr int kNumParams = 14;

struct ParamDef
{
  uint32_t id;
  const char *name;
  double min;
  double max;
  double def;
  bool stepped;
};

// The table; ids are frozen (the host's automation handle) and never inserted or
// reused. The abandoned chord quality feature never shipped, so its tentative ids
// were never assigned; kParamInversion is unrelated to it.
extern const ParamDef kParamDefs[kNumParams];

// Clamp/round a value into the parameter's domain. Every route into a parameter --
// host automation, saved state, the UI -- goes through here, so no path can leave a
// value the rest of the code would have to defend against.
double sanitizeParam(uint32_t id, double value);

// Human forms for host UIs (parameter text fields, value displays).
bool paramValueToText(uint32_t id, double value, char *out, size_t cap);
bool paramTextToValue(uint32_t id, const char *text, double *out);

// MIDI note 0 is C-2 in the octave numbering Logic uses.
void formatNoteName(int key, char *out, size_t cap);

// The latched scale, encoded as family * 12 + key pitch class.
int encodeSelection(const ScaleSelection &sel);
ScaleSelection decodeSelection(int encoded);

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

// One host event in or out. The fields in force depend on the kind:
//   Note*           time, noteId, channel, key, velocity, flags
//   Param           time, paramId, paramValue
//   NoteExpression  time, noteId, channel, key, expressionId, expressionValue
//   RawMidi         time, midi, midiSize (3 for CLAP MIDI1, 16 for MIDI2)
//   Sysex           time, midi, midiSize
enum class EventKind
{
  NoteOn,
  NoteOff,
  NoteChoke,
  Param,
  RawMidi,
  NoteExpression,
  Sysex,
};

struct Event
{
  EventKind kind = EventKind::NoteOn;
  uint32_t time = 0;
  int32_t noteId = -1;
  int16_t channel = -1;
  int16_t key = -1;
  double velocity = 0.0;
  uint32_t paramId = 0;
  double paramValue = 0.0;
  int32_t expressionId = 0;
  double expressionValue = 0.0;
  const uint8_t *midi = nullptr;
  uint32_t midiSize = 0;
  // Host event flags (e.g. CLAP_EVENT_IS_LIVE), carried through on pass-through.
  uint32_t flags = 0;
};

// Where the core's output events go. Every method returns whether the host took the
// event; a false return means the host's queue is full and the core keeps or drops
// the event the way it did before (note-offs are held for the next block).
struct Sink
{
  virtual ~Sink() = default;
  virtual bool noteOn(uint32_t time, int32_t noteId, int16_t channel, int16_t key,
                      double velocity, uint32_t flags) = 0;
  virtual bool noteOff(uint32_t time, int32_t noteId, int16_t channel, int16_t key,
                       double velocity, uint32_t flags) = 0;
  virtual bool noteChoke(uint32_t time, int32_t noteId, int16_t channel, int16_t key,
                         double velocity, uint32_t flags) = 0;
  // A parameter change the host should treat as a user gesture (begin/value/end).
  virtual bool paramGesture(uint32_t time, uint32_t paramId, double value) = 0;
  virtual bool noteExpression(uint32_t time, int32_t noteId, int16_t channel, int16_t key,
                              int32_t expressionId, double value) = 0;
  virtual bool rawMidi(uint32_t time, const uint8_t *data, uint32_t size) = 0;
};

// ---------------------------------------------------------------------------
// The core
// ---------------------------------------------------------------------------

struct Bhl;

// Lifecycle (main thread).
Bhl *bhlCreate();
void bhlDestroy(Bhl *rc);
void bhlActivate(Bhl *rc, double sampleRate);

// Host callbacks. requestFlush asks the host to run the plugin even when the
// transport is idle (so a GUI click lands immediately); requestRescan asks the
// host to re-read every parameter, on the main thread. Both may be null.
void bhlSetHostCallbacks(Bhl *rc, void (*requestFlush)(void *),
                         void (*requestRescan)(void *), void *context);

// Audio thread. in may be empty.
bool bhlProcess(Bhl *rc, Sink *sink, const Event *in, uint32_t count);
// The host's parameter flush: store flushed values (no gesture) and drain the GUI
// request queue.
bool bhlFlush(Bhl *rc, Sink *sink, const Event *in, uint32_t count);
// The timeline jumped; forget every voice the host is now responsible for.
void bhlReset(Bhl *rc);

// Parameters (main thread reads; the audio thread reads through atomics).
double bhlParamValue(Bhl *rc, uint32_t id);
void bhlSetParam(Bhl *rc, uint32_t id, double value);  // sanitized, no gesture
// Copy the parameters into the GUI state (the view reads the mirror, not the params).
void bhlPublishToGui(Bhl *rc);

// State (main thread).
bool bhlSaveState(Bhl *rc, std::vector<uint8_t> *out);
bool bhlLoadState(Bhl *rc, const uint8_t *data, size_t size);

// The GUI state the view draws; owned by the core.
GuiState *bhlGuiState(Bhl *rc);

}  // namespace bhl
