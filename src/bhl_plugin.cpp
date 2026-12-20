// bh-lab: an AU note effect based on Barry Harris's stacked diminished scales.
//
// Notes held in the control octave identify the scale -- the family (major 6th, minor
// 6th, 7th, 7th ♭5 diminished, or the combination of two diminished chords) and its
// key -- and the identification follows the held notes live. Keys in the trigger zone each sound the stack of the selected
// scale with the pressed note on top, transformed by the pipeline borrowing (a voice
// replaced by the adjacent chord's voice), inversion (the borrowed chord re-rotated
// within its octave) and voicing (the pressed note matching the transformed chord's
// top note); a trigger key outside the scale passes through untouched.
//
// Written against the plain CLAP C API; the AUv2 wrapper turns it into a .component.

#include <clap/clap.h>
#include <clapwrapper/auv2.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>  // strcasecmp
#if defined(__APPLE__)
#include <os/log.h>
#endif

#include "bhl_entry.h"
#include "bhl_gui.h"
#include "chord_engine.h"

using namespace bhl;

namespace
{

// Debugging: every note event in and out is logged to stderr and to the
// unified log (os_log). Hosts like Logic redirect their stderr after startup
// and run AUv2 plugins out-of-process, so os_log is the channel guaranteed
// to survive; a note a host reports as "out of the blue" can be traced to the
// event that caused it (Console.app: search "[bhl]", process
// AUHostingServiceXPC_arrow).
void bhlLog(const char *fmt, ...)
{
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (n > 0)
  {
    fprintf(stderr, "[bhl] %s\n", buf);
    fflush(stderr);
#if defined(__APPLE__)
    os_log(OS_LOG_DEFAULT, "[bhl] %{public}s", buf);
#endif
  }
}

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------

enum ParamId : clap_id
{
  kParamVoicing = 0,
  kParamControlRoot = 1,
  kParamTriggerStart = 2,
  kParamBorrowTop = 3,
  kParamBorrowSecond = 4,
  kParamBorrowThird = 5,
  kParamContraryMotion = 6,
  kParamVelBottom = 7,
  kParamVelSecond = 8,
  kParamVelThird = 9,
  kParamVelTop = 10,
  kParamVelContrary = 11,
  kParamBorrowFourth = 12,
  kParamInversion = 13,
  // Appended at the end (ids 14..18): the output MIDI channel of each generated note.
  kParamChanFourth = 14,
  kParamChanThird = 15,
  kParamChanSecond = 16,
  kParamChanTop = 17,
  kParamChanContrary = 18,
  kNumParams
};

struct ParamDef
{
  clap_id id;
  const char *name;
  double min;
  double max;
  double def;
  bool stepped;
};

const ParamDef kParamDefs[kNumParams] = {
    {kParamVoicing, "Voicing", 0, static_cast<double>(VoicingType::Count) - 1, 0, true},
    // Note names follow Logic's convention, where middle C (MIDI 60) is C3.
    {kParamControlRoot, "Control Zone Root", 0, 115, 48, true},    // C2
    {kParamTriggerStart, "Trigger Zone Start", 0, 127, 60, true},  // C3
    {kParamBorrowTop, "Borrow Top", 0, static_cast<double>(BorrowDir::Count) - 1, 0, true},
    {kParamBorrowSecond, "Borrow 2nd", 0, static_cast<double>(BorrowDir::Count) - 1, 0,
     true},
    {kParamBorrowThird, "Borrow 3rd", 0, static_cast<double>(BorrowDir::Count) - 1, 0,
     true},
    {kParamContraryMotion, "Contrary Motion", 0, 1, 0, true},
    // Note-velocity percentages, relative to the pressed (trigger) note's velocity.
    // 1.0 is 100%; above 1.0 amplifies (the result is clamped to CLAP's 0..1 range).
    // The four chord parameters follow the generated notes, sorted low to high.
    // Display labels count from the top (1st = top), matching the Drop 2 / Drop 3 /
    // Drop 2&4 voicing names: 2nd = second from the top, 3rd, 4th = bottom.
    {kParamVelBottom, "Velocity 4th", 0, 2, 1, false},
    {kParamVelSecond, "Velocity 3rd", 0, 2, 1, false},
    {kParamVelThird, "Velocity 2nd", 0, 2, 1, false},
    {kParamVelTop, "Velocity Top", 0, 2, 1, false},
    {kParamVelContrary, "Velocity Contrary", 0, 2, 1, false},
    // Appended at the end (id 12): parameter ids are never inserted or reused.
    {kParamBorrowFourth, "Borrow 4th", 0, static_cast<double>(BorrowDir::Count) - 1, 0,
     true},
    // Appended at the end (id 13): the inversion of the borrowed chord, applied
    // after borrowing and before voicing.
    {kParamInversion, "Inversion", 0, static_cast<double>(InversionType::Count) - 1, 0,
     true},
    // Appended at the end (ids 14..18): the MIDI channel each generated note leaves on,
    // so a host can route the voices of one chord to different tracks. 0 is "follow":
    // the note leaves on the channel of the key that triggered it, which is what every
    // version before these did. 1..16 are the MIDI channels, counted 1-based the way
    // they are labelled. Only generated notes are affected; a pass-through note keeps
    // its own channel.
    {kParamChanFourth, "Channel 4th", 0, 16, 0, true},
    {kParamChanThird, "Channel 3rd", 0, 16, 0, true},
    {kParamChanSecond, "Channel 2nd", 0, 16, 0, true},
    {kParamChanTop, "Channel Top", 0, 16, 0, true},
    {kParamChanContrary, "Channel Contrary", 0, 16, 0, true},
};

static_assert(sizeof(kParamDefs) / sizeof(kParamDefs[0]) == kNumParams,
              "parameter table out of sync with the ids");

// Parameter ids are the host's handle on automation: a lane written against an id will
// be replayed into whatever that id means later. New parameters are appended at the end,
// never inserted. The abandoned chord quality feature never shipped (its tentative
// quality/inversion ids were never used and are not assigned); the Inversion parameter
// above is unrelated to it.
static_assert(kParamVoicing == 0 && kParamControlRoot == 1 && kParamTriggerStart == 2 &&
                  kParamBorrowTop == 3 && kParamBorrowSecond == 4 && kParamBorrowThird == 5 &&
                  kParamContraryMotion == 6 && kParamVelBottom == 7 && kParamVelSecond == 8 &&
                  kParamVelThird == 9 && kParamVelTop == 10 && kParamVelContrary == 11 &&
                  kParamBorrowFourth == 12 && kParamInversion == 13 &&
                  kParamChanFourth == 14 && kParamChanThird == 15 &&
                  kParamChanSecond == 16 && kParamChanTop == 17 &&
                  kParamChanContrary == 18,
              "ids are frozen");

// The velocity parameter of each generated note of one trigger: the four chord notes
// low to high (the chord comes out sorted ascending), and the contrary motion's extra
// note (index kStackedChordNotes). The display labels count from the top instead
// (2nd = second from the top, 3rd, 4th = bottom), as in the Drop voicing names.
constexpr ParamId kNoteVelocityParams[kStackedChordNotes + 1] = {
    kParamVelBottom, kParamVelSecond, kParamVelThird, kParamVelTop, kParamVelContrary};

// The output-channel parameter of each generated note, indexed exactly like the
// velocity table above: the four chord notes low to high, then the contrary note.
constexpr ParamId kNoteChannelParams[kStackedChordNotes + 1] = {
    kParamChanFourth, kParamChanThird, kParamChanSecond, kParamChanTop,
    kParamChanContrary};

const char *kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

// MIDI note 0 is C-2 in the octave numbering Logic uses.
void formatNoteName(int key, char *out, size_t cap)
{
  if (key < 0 || key > 127)
  {
    snprintf(out, cap, "--");
    return;
  }
  snprintf(out, cap, "%s%d", kNoteNames[key % 12], (key / 12) - 2);
}

// ---------------------------------------------------------------------------
// Scale selection state
// ---------------------------------------------------------------------------

// The latched scale: which family and at which key the held control notes were last
// identified. Encoded as family * 12 + key pitch class, one atomic.
int encodeSelection(const ScaleSelection &sel)
{
  return static_cast<int>(sel.family) * 12 + sel.keyPc;
}

ScaleSelection decodeSelection(int encoded)
{
  return {static_cast<ScaleFamily>(encoded / 12), encoded % 12};
}

// ---------------------------------------------------------------------------
// Voice tracking
// ---------------------------------------------------------------------------

// A held chord's voices: the up-to-four chord notes, plus one contrary-motion extra
// note when contrary motion is on and the press sat above the session key.
constexpr int kHeldVoices = kStackedChordNotes + 1;

// One entry per held trigger key.
struct HeldChord
{
  bool active = false;
  uint32_t serial = 0;
  double velocity = 0.8;
  int16_t channel = 0;
  int16_t key = 0;
  int count = 0;
  // The scale degree whose root-position stack this chord is, -1 until triggered.
  int degree = -1;
  // The voicing in force when the chord was triggered; re-voicing on an override uses
  // the same one so the chord keeps its shape.
  VoicingType voicing = VoicingType::Close;
  // The inversion in force when the chord was triggered; the override re-voices with
  // the same one so the chord keeps its rotation.
  InversionType inversion = InversionType::Root;
  // True when any borrow switch was enabled at trigger time. While such a chord is
  // held, keys below its top pass through rather than triggering.
  bool borrowActive = false;
  // True when the top was borrowed from the previous chord at trigger time. The
  // un-borrowed top then sits ABOVE the borrowed one, so the whole space above the
  // chord's top belongs to the session: the cancel note reverts the chord, every
  // other note passes through.
  bool topBorrowPrev = false;
  // The trigger-zone key currently cancelling this chord's borrowing (-1 when the
  // chord sounds its borrowed form). Releasing it ends the un-borrowed form.
  int overrideKey = -1;
  // True once this session used its single override. A borrowed chord reverts at most
  // once, from its trigger press until the trigger key is released; later cancel
  // presses pass through instead of re-triggering the un-borrowed form.
  bool overrideUsed = false;
  struct Voice
  {
    int32_t noteId = -1;
    int16_t key = 0;
    // The channel this voice was sounded on, which is not necessarily the channel of
    // the key that triggered the chord: a voice's channel parameter can name a fixed
    // channel. Released and re-addressed on this channel, never on held->channel.
    int16_t channel = 0;
  } voices[kHeldVoices];
};

constexpr int kMaxHeldChords = 32;

// One physical voice per (channel, key). Stacked chords can contain the same note --
// the C4 stack and the E4 stack of one scale both hold the C and E below the top note
// -- and a MIDI key can be silenced only once. Sharing a single note id per key, with
// a reference count per chord, keeps a note ringing until the last chord that owns it
// is released.
struct VoicePoolEntry
{
  bool active = false;
  int32_t noteId = -1;
  int16_t channel = 0;
  int16_t key = 0;
  int refs = 0;
};

struct Bhl
{
  clap_plugin_t plugin = {};
  const clap_host_t *host = nullptr;
  const clap_host_params_t *hostParams = nullptr;
  const clap_host_state_t *hostState = nullptr;
  std::atomic<bool> pendingRescan = {false};

  std::atomic<double> params[kNumParams];

  std::atomic<int> selection = {0};  // C major 6th diminished until identified otherwise.
  // Custom-scale state. customMode == 1 fixes the scale to a recorded 8-note scale
  // (the latched scale is the custom one, not the held-note-derived one); a zero
  // customMask means nothing is recorded yet.
  std::atomic<int> customMode = {0};
  std::atomic<uint16_t> customMask = {0};
  std::atomic<int> recording = {0};
  std::atomic<uint16_t> recordMask = {0};
  std::atomic<int> borrowTop = {0};
  std::atomic<int> borrowSecond = {0};
  std::atomic<int> borrowThird = {0};
  std::atomic<int> borrowFourth = {0};

  // The contrary-motion session: the held trigger key that started it, its channel,
  // and the bottom note of the chord it triggered (the dropped bottom in drop
  // voicings). A session starts with the first in-scale trigger press (with contrary
  // motion on), lives until that key is released, and in-scale presses above it add
  // its contrary note without moving it. Single session at a time.
  int16_t contraryChannel = 0;
  int16_t contraryKey = -1;
  int16_t contraryBottom = -1;

  // Control-zone keys currently held, per (channel, key): counted, since a key can be
  // struck again before it is released.
  uint8_t controlHeld[16][128] = {};
  // How many distinct control keys are held. When this is zero the plugin is in
  // pass-through mode: no scale is in force, so trigger keys sound nothing.
  uint8_t controlHeldKeys = 0;

  HeldChord held[kMaxHeldChords];
  int32_t nextNoteId = 0;
  int heldCount = 0;

  VoicePoolEntry voicePool[kMaxHeldChords * kStackedChordNotes];
  int voiceCount = 0;

  double sampleRate = 48000.0;
  // Note-offs the host would not accept. Dropping one leaves a note ringing downstream
  // forever, so they are kept and retried on the next block instead.
  struct PendingOff
  {
    bool active = false;
    uint16_t type = 0;
    int32_t noteId = -1;
    int16_t channel = 0;
    int16_t key = 0;
  };
  static constexpr int kMaxPendingOffs = kMaxHeldChords * kStackedChordNotes;
  PendingOff pendingOffs[kMaxPendingOffs];

  // Keys that were forwarded to the instrument untouched. A note-on and its note-off have
  // to be treated the same way even if the selection moved in between. Counted rather
  // than flagged, since a key can legitimately be struck again before it is released and
  // both note-offs must be forwarded.
  uint8_t forwarded[16][128] = {};

  GuiState gui;
  void *guiView = nullptr;

  double paramValue(ParamId id) const
  {
    return params[id].load(std::memory_order_relaxed);
  }
  int paramInt(ParamId id) const
  {
    // Round away from zero: truncating a negative value (-1 + 0.5 -> -0.5 -> 0) would
    // quietly swallow the whole negative half of every bipolar parameter.
    const double value = paramValue(id);
    return static_cast<int>(value + (value < 0 ? -0.5 : 0.5));
  }

  // Mirrors the parameters the view draws. Cheap enough to call per event.
  void publishToGui()
  {
    gui.customMode.store(customMode.load(std::memory_order_relaxed), std::memory_order_relaxed);
    gui.recording.store(recording.load(std::memory_order_relaxed), std::memory_order_relaxed);
    gui.recordMask.store(recordMask.load(std::memory_order_relaxed), std::memory_order_relaxed);
    gui.customMask.store(customMask.load(std::memory_order_relaxed), std::memory_order_relaxed);
    gui.voicing.store(paramInt(kParamVoicing), std::memory_order_relaxed);
    gui.inversion.store(paramInt(kParamInversion), std::memory_order_relaxed);
    gui.controlRoot.store(paramInt(kParamControlRoot), std::memory_order_relaxed);
    gui.triggerStart.store(paramInt(kParamTriggerStart), std::memory_order_relaxed);
    gui.selection.store(selection.load(std::memory_order_relaxed), std::memory_order_relaxed);
    gui.borrowTop.store(paramInt(kParamBorrowTop), std::memory_order_relaxed);
    gui.borrowSecond.store(paramInt(kParamBorrowSecond), std::memory_order_relaxed);
    gui.borrowThird.store(paramInt(kParamBorrowThird), std::memory_order_relaxed);
    gui.borrowFourth.store(paramInt(kParamBorrowFourth), std::memory_order_relaxed);
    gui.contraryMotion.store(paramInt(kParamContraryMotion), std::memory_order_relaxed);
    gui.velBottom.store(paramValue(kParamVelBottom), std::memory_order_relaxed);
    gui.velSecond.store(paramValue(kParamVelSecond), std::memory_order_relaxed);
    gui.velThird.store(paramValue(kParamVelThird), std::memory_order_relaxed);
    gui.velTop.store(paramValue(kParamVelTop), std::memory_order_relaxed);
    gui.velContrary.store(paramValue(kParamVelContrary), std::memory_order_relaxed);
    gui.chanBottom.store(paramInt(kParamChanFourth), std::memory_order_relaxed);
    gui.chanSecond.store(paramInt(kParamChanThird), std::memory_order_relaxed);
    gui.chanThird.store(paramInt(kParamChanSecond), std::memory_order_relaxed);
    gui.chanTop.store(paramInt(kParamChanTop), std::memory_order_relaxed);
    gui.chanContrary.store(paramInt(kParamChanContrary), std::memory_order_relaxed);
  }

  BorrowSettings borrowSettings() const
  {
    return {static_cast<BorrowDir>(paramInt(kParamBorrowThird)),
            static_cast<BorrowDir>(paramInt(kParamBorrowSecond)),
            static_cast<BorrowDir>(paramInt(kParamBorrowTop)),
            static_cast<BorrowDir>(paramInt(kParamBorrowFourth))};
  }

  InversionType inversion() const
  {
    return static_cast<InversionType>(paramInt(kParamInversion));
  }

  bool contraryMotionEnabled() const
  {
    return paramInt(kParamContraryMotion) != 0;
  }

  // The note-on velocity of a generated note: the pressed note's velocity times the
  // note's percentage parameter. Above 100% amplifies; the result is clamped to
  // CLAP's 0..1 velocity range.
  double scaleVelocity(ParamId id, double base) const
  {
    const double v = base * paramValue(id);
    if (v < 0.0) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
  }

  // The MIDI channel a generated note leaves on. The parameter is 0 ("follow") for the
  // channel of the key that triggered the chord, or 1..16 for a fixed channel, stored
  // 1-based and sent 0-based. Only generated notes come through here: a pass-through
  // note is forwarded with its own channel untouched.
  int16_t voiceChannel(ParamId id, int16_t inputChannel) const
  {
    const int v = paramInt(id);
    if (v <= 0) return inputChannel < 0 ? 0 : static_cast<int16_t>(inputChannel & 0xF);
    return static_cast<int16_t>((v - 1) & 0xF);
  }

  void clearContrarySession()
  {
    contraryKey = -1;
    contraryBottom = -1;
  }
};

// Distinct pitch classes in a mask.
int popcountMask(uint16_t mask)
{
  int n = 0;
  while (mask)
  {
    n += mask & 1;
    mask >>= 1;
  }
  return n;
}

// The scale in force. In custom mode the recorded scale drives the pipeline; in auto
// mode the held-note-derived latch. For the custom scale the engine derives the root
// from the mask itself.
ScaleSelection activeSelection(const Bhl *rc)
{
  if (rc->customMode.load(std::memory_order_relaxed) != 0)
    return {ScaleFamily::Custom, 0, rc->customMask.load(std::memory_order_relaxed)};
  return decodeSelection(rc->selection.load(std::memory_order_relaxed));
}

// A custom scale is in force only when one is recorded: nothing held, a zero mask
// (nothing recorded) or auto mode all pass through.
bool customScaleActive(const Bhl *rc)
{
  return rc->customMode.load(std::memory_order_relaxed) != 0 &&
         rc->customMask.load(std::memory_order_relaxed) != 0;
}

// The scale is in force: something is held in the control zone and (in custom mode)
// a scale has been recorded.
bool scaleInForce(Bhl *rc)
{
  if (rc->controlHeldKeys == 0) return false;
  if (rc->customMode.load(std::memory_order_relaxed) != 0 &&
      rc->customMask.load(std::memory_order_relaxed) == 0)
    return false;
  return true;
}

// Arms recording. The scale in force is discarded as soon as a new record starts;
// recording proceeds on the next distinct pitch-class presses in the control zone.
// A no-op in auto mode (customMode == 0): recording only makes sense in custom mode,
// so the early return below leaves the current scale untouched.
void startRecording(Bhl *rc)
{
  if (rc->customMode.load(std::memory_order_relaxed) == 0) return;
  rc->customMask.store(0, std::memory_order_relaxed);
  rc->recording.store(1, std::memory_order_relaxed);
  rc->recordMask.store(0, std::memory_order_relaxed);
  bhlLog("custom: recording armed");
}

void cancelRecording(Bhl *rc)
{
  rc->recording.store(0, std::memory_order_relaxed);
  rc->recordMask.store(0, std::memory_order_relaxed);
}

// Arms complete: the 8 distinct classes collected since the record started become the
// latched custom scale.
void finishRecording(Bhl *rc)
{
  const uint16_t mask = rc->recordMask.load(std::memory_order_relaxed);
  rc->recording.store(0, std::memory_order_relaxed);
  rc->recordMask.store(0, std::memory_order_relaxed);
  if (mask == 0) return;
  rc->customMask.store(mask, std::memory_order_relaxed);
  bhlLog("custom: recorded scale mask=%04x", mask);
}

// The scale is discarded.
void clearCustomScale(Bhl *rc)
{
  rc->customMask.store(0, std::memory_order_relaxed);
  rc->recording.store(0, std::memory_order_relaxed);
  rc->recordMask.store(0, std::memory_order_relaxed);
  bhlLog("custom: scale cleared");
}


// Every route into a parameter -- host automation, saved state, the UI -- goes through
// here, so no path can leave a value the rest of the code would have to defend against.
double sanitizeParam(clap_id id, double value)
{
  if (id >= kNumParams) return 0.0;
  const ParamDef &def = kParamDefs[id];

  if (!std::isfinite(value)) return def.def;
  if (value < def.min) return def.min;
  if (value > def.max) return def.max;
  if (def.stepped) return std::round(value);
  return value;
}

Bhl *self(const clap_plugin_t *plugin)
{
  return static_cast<Bhl *>(plugin->plugin_data);
}

// ---------------------------------------------------------------------------
// Event helpers
// ---------------------------------------------------------------------------

bool pushNote(const clap_output_events_t *out, uint16_t type, uint32_t time, int32_t noteId,
              int16_t channel, int16_t key, double velocity)
{
  clap_event_note_t ev = {};
  ev.header.size = sizeof(ev);
  ev.header.time = time;
  ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  ev.header.type = type;
  ev.header.flags = 0;
  ev.note_id = noteId;
  ev.port_index = 0;
  ev.channel = channel;
  ev.key = key;
  ev.velocity = velocity;
  const bool ok = out->try_push(out, &ev.header);
  bhlLog("push %s key=%d ch=%d vel=%.3f id=%d t=%u ok=%d",
         type == CLAP_EVENT_NOTE_ON ? "on" : (type == CLAP_EVENT_NOTE_CHOKE ? "choke" : "off"),
         key, channel, velocity, noteId, time, ok);
  return ok;
}

// Returns false if the host would not take the whole gesture, in which case its idea of
// the value is stale and it needs to re-read.
bool pushParam(const clap_output_events_t *out, uint32_t time, clap_id paramId, double value)
{
  clap_event_param_gesture_t gesture = {};
  gesture.header.size = sizeof(gesture);
  gesture.header.time = time;
  gesture.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  gesture.header.type = CLAP_EVENT_PARAM_GESTURE_BEGIN;
  gesture.param_id = paramId;
  bool delivered = out->try_push(out, &gesture.header);

  clap_event_param_value_t ev = {};
  ev.header.size = sizeof(ev);
  ev.header.time = time;
  ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  ev.header.type = CLAP_EVENT_PARAM_VALUE;
  ev.param_id = paramId;
  ev.cookie = nullptr;
  ev.note_id = -1;
  ev.port_index = -1;
  ev.channel = -1;
  ev.key = -1;
  ev.value = value;
  delivered = out->try_push(out, &ev.header) && delivered;

  gesture.header.type = CLAP_EVENT_PARAM_GESTURE_END;
  delivered = out->try_push(out, &gesture.header) && delivered;
  return delivered;
}

// Sends a note-off, holding on to it if the host's queue is full.
void emitNoteOff(Bhl *rc, const clap_output_events_t *out, uint16_t type, uint32_t time,
                 int32_t noteId, int16_t channel, int16_t key, double velocity)
{
  if (pushNote(out, type, time, noteId, channel, key, velocity)) return;

  for (auto &pending : rc->pendingOffs)
  {
    if (pending.active) continue;
    pending = {true, type, noteId, channel, key};
    return;
  }
}

// Retries anything the host refused earlier. Runs before the block's own events, so a
// stuck note is released at the first opportunity.
void drainPendingOffs(Bhl *rc, const clap_output_events_t *out, uint32_t time)
{
  for (auto &pending : rc->pendingOffs)
  {
    if (!pending.active) continue;
    if (!pushNote(out, pending.type, time, pending.noteId, pending.channel, pending.key, 0.0))
      return;  // Still full: leave the rest for the next block.
    pending.active = false;
  }
}

// Forwards an event unchanged. Returns whether the host took it, since anything we
// remember about a forwarded note is only true if it was actually sent.
bool passThrough(const clap_output_events_t *out, const clap_event_header_t *ev)
{
  const bool ok = out->try_push(out, ev);
  if (ev->type == CLAP_EVENT_NOTE_ON || ev->type == CLAP_EVENT_NOTE_OFF ||
      ev->type == CLAP_EVENT_NOTE_CHOKE)
  {
    const auto *n = reinterpret_cast<const clap_event_note_t *>(ev);
    bhlLog("forward %s key=%d ch=%d vel=%.3f t=%u ok=%d",
           ev->type == CLAP_EVENT_NOTE_ON ? "on" : (ev->type == CLAP_EVENT_NOTE_CHOKE ? "choke" : "off"),
           n->key, n->channel, n->velocity, ev->time, ok);
  }
  return ok;
}

// Stores a parameter without telling the host a gesture happened. Used when a value
// arrives through a path that is not a user gesture (automation, saved state, the UI
// queue, which pushes its own gesture).
void sanitizeAndStore(Bhl *rc, const clap_event_param_value_t *ev)
{
  rc->params[static_cast<int>(ev->param_id)].store(sanitizeParam(ev->param_id, ev->value),
                                                   std::memory_order_relaxed);
}

// Asks the host to re-read every parameter, and to notice the project has changed. Both
// are main-thread calls, so they are deferred.
void requestValueRescan(Bhl *rc)
{
  rc->pendingRescan.store(true, std::memory_order_relaxed);
  if (rc->host && rc->host->request_callback) rc->host->request_callback(rc->host);
}

void drainParamRequest(Bhl *rc, const GuiState::PendingRequest &request,
                       const clap_output_events_t *out, uint32_t time)
{
  ParamId id = kParamVoicing;
  bool isParamRequest = true;
  switch (request.what)
  {
    case GuiState::Request::Voicing: id = kParamVoicing; break;
    case GuiState::Request::Inversion: id = kParamInversion; break;
    case GuiState::Request::ControlRoot: id = kParamControlRoot; break;
    case GuiState::Request::TriggerStart: id = kParamTriggerStart; break;
    case GuiState::Request::BorrowTop: id = kParamBorrowTop; break;
    case GuiState::Request::BorrowSecond: id = kParamBorrowSecond; break;
    case GuiState::Request::BorrowThird: id = kParamBorrowThird; break;
    case GuiState::Request::BorrowFourth: id = kParamBorrowFourth; break;
    case GuiState::Request::ContraryMotion: id = kParamContraryMotion; break;
    case GuiState::Request::VelBottom: id = kParamVelBottom; break;
    case GuiState::Request::VelSecond: id = kParamVelSecond; break;
    case GuiState::Request::VelThird: id = kParamVelThird; break;
    case GuiState::Request::VelTop: id = kParamVelTop; break;
    case GuiState::Request::VelContrary: id = kParamVelContrary; break;
    case GuiState::Request::ChanBottom: id = kParamChanFourth; break;
    case GuiState::Request::ChanSecond: id = kParamChanThird; break;
    case GuiState::Request::ChanThird: id = kParamChanSecond; break;
    case GuiState::Request::ChanTop: id = kParamChanTop; break;
    case GuiState::Request::ChanContrary: id = kParamChanContrary; break;
    default: isParamRequest = false; break;
  }
  if (!isParamRequest) return;

  const double value = sanitizeParam(id, request.value);
  rc->params[id].store(value, std::memory_order_relaxed);
  if (!pushParam(out, time, id, value)) requestValueRescan(rc);
}

void drainGuiRequests(Bhl *rc, const clap_output_events_t *out, uint32_t time)
{
  GuiState::PendingRequest request;
  bool stateTouched = false;
  while (rc->gui.popRequest(&request))
  {
    switch (request.what)
    {
      case GuiState::Request::ScaleMode:
        rc->customMode.store(request.value != 0 ? 1 : 0, std::memory_order_relaxed);
        cancelRecording(rc);  // Switching modes cancels a recording in progress.
        stateTouched = true;
        break;
      case GuiState::Request::RecordStart:
        startRecording(rc);
        stateTouched = true;
        break;
      case GuiState::Request::RecordCancel:
        cancelRecording(rc);
        stateTouched = true;
        break;
      case GuiState::Request::Clear:
        clearCustomScale(rc);
        stateTouched = true;
        break;
      default:
        drainParamRequest(rc, request, out, time);
        break;
    }
  }

  if (stateTouched) requestValueRescan(rc);
}

// ---------------------------------------------------------------------------
// Chord voice bookkeeping
// ---------------------------------------------------------------------------

HeldChord *findHeld(Bhl *rc, int16_t channel, int16_t key)
{
  for (auto &h : rc->held)
  {
    if (!h.active) continue;
    if (h.key != key) continue;
    // A channel of -1 in the incoming event is a wildcard.
    if (channel >= 0 && h.channel != channel) continue;
    return &h;
  }
  return nullptr;
}

HeldChord *allocHeld(Bhl *rc)
{
  for (auto &h : rc->held)
    if (!h.active) return &h;
  return nullptr;
}

VoicePoolEntry *findPooledVoice(Bhl *rc, int16_t channel, int16_t key)
{
  for (auto &v : rc->voicePool)
    if (v.active && v.channel == channel && v.key == key) return &v;
  return nullptr;
}

// Claims the shared voice for (channel, key). A note-on is pushed only when the voice
// is newly created; an already-sounding note is reused untouched, so the downstream
// instrument is not re-triggered on a key it already holds. When a forwarded press is
// holding the key, the note is already sounding downstream: the new voice claims it
// (its own ref plus one per press) without re-sounding, so the single note-out when
// the last claim goes is enough to stop it.
int32_t acquireVoice(Bhl *rc, const clap_output_events_t *out, uint32_t time, int16_t channel,
                     int16_t key, double velocity)
{
  VoicePoolEntry *v = findPooledVoice(rc, channel, key);
  if (!v)
  {
    VoicePoolEntry *freeSlot = nullptr;
    for (auto &e : rc->voicePool)
      if (!e.active) { freeSlot = &e; break; }
    if (!freeSlot) return -1;  // Out of slots: better to drop the note than to leak it.

    v = freeSlot;
    v->active = true;
    v->channel = channel;
    v->key = key;
    v->refs = 1;  // This chord owns the new voice.
    v->noteId = -1;
    ++rc->voiceCount;

    const int ch = channel < 0 ? 0 : (channel & 0xf);
    if (rc->forwarded[ch][key] > 0)
    {
      // A forwarded press already sounds this key: join it rather than duplicating the
      // note. In hosts that match note-offs by key, a duplicate note-on would die on
      // the first of the two note-offs.
      v->refs += rc->forwarded[ch][key];
    }
    else
    {
      const int32_t noteId = rc->nextNoteId++;
      if (rc->nextNoteId < 0) rc->nextNoteId = 0;
      if (!pushNote(out, CLAP_EVENT_NOTE_ON, time, noteId, channel, key, velocity))
      {
        // Never sounded, so it is not ours to release: roll the claim back
        // (active/refs/voiceCount) instead of leaving a phantom voice that
        // later claims would reuse without ever sounding. Mirrors the
        // pendingOffs approach in reverse -- an undelivered note-on must not
        // be retried as a stuck note, it must simply not exist.
        v->active = false;
        v->refs = 0;
        v->noteId = -1;
        if (rc->voiceCount > 0) --rc->voiceCount;
        return -1;
      }

      v->noteId = noteId;
    }

    rc->gui.noteOn(key);
    return v->noteId;
  }

  ++v->refs;
  return v->noteId;
}

// Drops one chord's claim on (channel, key); the note-off goes out only when the last
// claim is gone. A note that never sounded is dropped silently.
void releaseVoice(Bhl *rc, const clap_output_events_t *out, uint32_t time, int16_t channel,
                  int16_t key, double velocity, uint16_t type)
{
  VoicePoolEntry *v = findPooledVoice(rc, channel, key);
  if (!v) return;
  if (v->refs > 0) --v->refs;
  if (v->refs > 0) return;

  rc->gui.noteOff(key);
  if (v->noteId >= 0) emitNoteOff(rc, out, type, time, v->noteId, channel, key, velocity);
  v->active = false;
  v->refs = 0;
  v->noteId = -1;
  if (rc->voiceCount > 0) --rc->voiceCount;
}

// Emits note-offs for every voice of a held chord and frees the slot.
void releaseHeld(Bhl *rc, HeldChord *held, const clap_output_events_t *out, uint32_t time,
                 double velocity, uint16_t type = CLAP_EVENT_NOTE_OFF)
{
  for (int i = 0; i < held->count; ++i)
  {
    rc->gui.chordOff(held->voices[i].key);
    releaseVoice(rc, out, time, held->voices[i].channel, held->voices[i].key, velocity, type);
  }
  if (held->active) --rc->heldCount;
  held->active = false;
  held->count = 0;
}

void markForwarded(Bhl *rc, int16_t channel, int16_t key)
{
  if (key < 0 || key > 127) return;
  const int ch = channel < 0 ? 0 : (channel & 0xf);
  if (rc->forwarded[ch][key] < 255) ++rc->forwarded[ch][key];
  // The GUI tracks forwarded notes as sounding, so pass-through presses read out too.
  rc->gui.noteOn(key);
}

// Was this key forwarded on the way in? A channel of -1 matches any. Clears the mark.
bool takeForwarded(Bhl *rc, int16_t channel, int16_t key)
{
  if (key < 0 || key > 127) return false;

  for (int ch = 0; ch < 16; ++ch)
  {
    if (channel >= 0 && ch != (channel & 0xf)) continue;
    if (rc->forwarded[ch][key] == 0) continue;
    --rc->forwarded[ch][key];
    // Drop the GUI's sounding mark only when no channel still holds the note.
    int total = 0;
    for (int c2 = 0; c2 < 16; ++c2) total += rc->forwarded[c2][key];
    if (total == 0) rc->gui.noteOff(key);
    return true;
  }
  return false;
}

// Forwards a note-on unchanged. When a held chord is already sounding the key, the
// press also takes a claim on that shared voice, so releasing the chord cannot stop
// a note the press still holds; the press's own note-off still goes through as a
// pass-through.
void forwardNoteOn(Bhl *rc, const clap_output_events_t *out, const clap_event_header_t *hdr)
{
  const auto *n = reinterpret_cast<const clap_event_note_t *>(hdr);
  if (n->channel >= 0 && n->key >= 0 && n->key <= 127)
  {
    VoicePoolEntry *v = findPooledVoice(rc, n->channel & 0xf, n->key);
    if (v && v->refs < 127) ++v->refs;
  }
  if (passThrough(out, hdr)) markForwarded(rc, n->channel, n->key);
}

// Releases every chord matching (channel, key). Handles the wildcard channel and the
// (illegal but survivable) case of duplicate slots.
// Returns true if anything was actually released.
bool releaseAllMatching(Bhl *rc, int16_t channel, int16_t key, const clap_output_events_t *out,
                        uint32_t time, double velocity, uint16_t type = CLAP_EVENT_NOTE_OFF)
{
  bool released = false;
  while (HeldChord *h = findHeld(rc, channel, key))
  {
    releaseHeld(rc, h, out, time, velocity, type);
    released = true;
  }
  return released;
}

// ---------------------------------------------------------------------------
// Zone classification
// ---------------------------------------------------------------------------

enum class Zone
{
  Control,
  Trigger,
  Below
};

Zone zoneOf(Bhl *rc, int key)
{
  const int controlRoot = rc->paramInt(kParamControlRoot);
  const int triggerStart = rc->paramInt(kParamTriggerStart);

  // The control zone wins if the two zones are configured to overlap.
  if (key >= controlRoot && key < controlRoot + 12) return Zone::Control;
  if (key >= triggerStart) return Zone::Trigger;
  return Zone::Below;
}

// A control-zone press is silent, but it drives which scale is in force: the held
// control notes identify the scale on every change, and the last valid identification
// is kept afterwards. Re-identifying on the way down is safe: the held set only
// shrinks, so a release can never add a match that a press would have made -- it
// can at most drop matches the full set made, in which case selectScale keeps the
// current selection. When the held set becomes empty the plugin is in pass-through
// mode: no scale is in force, so trigger keys sound nothing.
void handleControlKey(Bhl *rc, const clap_event_note_t *note, bool on)
{
  if (note->key < 0 || note->key > 127) return;

  const int ch = note->channel < 0 ? 0 : (note->channel & 0xf);
  if (on)
  {
    if (rc->controlHeld[ch][note->key] == 0) ++rc->controlHeldKeys;
    if (rc->controlHeld[ch][note->key] < 255) ++rc->controlHeld[ch][note->key];
    rc->gui.controlOn(note->key);
  }
  else
  {
    if (rc->controlHeld[ch][note->key] > 0)
    {
      --rc->controlHeld[ch][note->key];
      if (rc->controlHeld[ch][note->key] == 0) --rc->controlHeldKeys;
    }
    rc->gui.controlOff(note->key);
  }

  // In custom mode the recorded scale drives the pipeline, and held notes never
  // re-resolve anything. While recording, each fresh control-zone press collects its
  // pitch class, and the 8th distinct class latches the scale.
  if (rc->customMode.load(std::memory_order_relaxed) != 0)
  {
    if (on && rc->recording.load(std::memory_order_relaxed) != 0)
    {
      const uint16_t mask =
          static_cast<uint16_t>(rc->recordMask.load(std::memory_order_relaxed) |
                                (1u << (note->key % 12)));
      rc->recordMask.store(mask, std::memory_order_relaxed);
      if (popcountMask(mask) >= kScaleNoteCount) finishRecording(rc);
    }
    return;
  }

  // Nothing held means pass-through mode; the latched selection is left as is.
  if (rc->controlHeldKeys == 0) return;

  uint16_t mask = 0;
  for (int c = 0; c < 16; ++c)
    for (int k = 0; k < 128; ++k)
      if (rc->controlHeld[c][k]) mask |= 1u << (k % 12);

  ScaleSelection sel = decodeSelection(rc->selection.load(std::memory_order_relaxed));
  if (selectScale(mask, &sel))
  {
    rc->selection.store(encodeSelection(sel), std::memory_order_relaxed);
    bhlLog("select mask=%04x -> family=%d key=%d (heldKeys=%d, %s)", mask, (int)sel.family,
           sel.keyPc, rc->controlHeldKeys, on ? "press" : "release");
  }
}

// Swaps a held chord's voices for the ones of `chord`. A voice the chord still sounds
// keeps its existing note (no re-trigger); the old voices it does not are released,
// and the new ones it gained are acquired.
void revoiceHeldChord(Bhl *rc, HeldChord *held, const clap_event_note_t *note,
                      const clap_output_events_t *out, const Chord &chord)
{
  // Snapshot the current voices before rewriting the list in place.
  const int oldCount = held->count;
  int16_t oldKeys[kHeldVoices] = {};
  int16_t oldChannels[kHeldVoices] = {};
  int32_t oldNoteIds[kHeldVoices] = {};
  for (int i = 0; i < oldCount; ++i)
  {
    oldKeys[i] = held->voices[i].key;
    oldChannels[i] = held->voices[i].channel;
    oldNoteIds[i] = held->voices[i].noteId;
  }

  // Release the old voices the new chord does not sound.
  for (int i = 0; i < oldCount; ++i)
  {
    bool shared = false;
    for (int j = 0; j < chord.count; ++j)
      if (chord.notes[j] == oldKeys[i]) shared = true;
    if (shared) continue;
    rc->gui.chordOff(oldKeys[i]);
    releaseVoice(rc, out, note->header.time, oldChannels[i], oldKeys[i], held->velocity,
                 CLAP_EVENT_NOTE_OFF);
  }

  // Rebuild the voice list: shared voices carry their claim over, new ones are
  // acquired (silently, if another chord already sounds the key).
  int count = 0;
  for (int j = 0; j < chord.count; ++j)
  {
    int carried = -1;
    for (int i = 0; i < oldCount; ++i)
      if (oldKeys[i] == chord.notes[j]) { carried = i; break; }
    if (carried >= 0)
    {
      held->voices[count].key = oldKeys[carried];
      // A carried voice keeps the channel it already sounds on, which is the one its
      // own position in the old chord resolved to.
      held->voices[count].channel = oldChannels[carried];
      held->voices[count].noteId = oldNoteIds[carried];
    }
    else
    {
      held->voices[count].key = static_cast<int16_t>(chord.notes[j]);
      held->voices[count].channel = rc->voiceChannel(kNoteChannelParams[j], held->channel);
      held->voices[count].noteId =
          acquireVoice(rc, out, note->header.time, held->voices[count].channel,
                       static_cast<int16_t>(chord.notes[j]),
                       rc->scaleVelocity(kNoteVelocityParams[j], held->velocity));
      rc->gui.chordOn(chord.notes[j]);
    }
    ++count;
  }
  held->count = count;
}

// With a borrow switch on, pressing a held chord's own un-borrowed top note (below the
// chord's top, or above it when the top is borrowed from the previous chord) cancels
// the borrowing: each borrowed voice swaps back to its un-borrowed counterpart in
// place, the pressed note sounds, and the top stays where it was (or takes it, when
// the pressed note is the un-borrowed top). The chord stays tied to its trigger key;
// releasing this key ends the un-borrowed form. A session allows this once. Returns
// true when the press was consumed by an override, in which case no new chord is
// triggered.
bool undoBorrow(Bhl *rc, const ScaleSelection &sel, const clap_event_note_t *note,
                const clap_output_events_t *out)
{
  const BorrowSettings borrow = rc->borrowSettings();
  if (borrow.top == BorrowDir::None && borrow.second == BorrowDir::None &&
      borrow.third == BorrowDir::None && borrow.fourth == BorrowDir::None)
    return false;

  for (auto &h : rc->held)
  {
    if (!h.active || h.degree < 0) continue;
    if (note->channel >= 0 && h.channel != note->channel) continue;

    // A re-strike of the chord's own cancel key is a no-op rather than a new trigger.
    if (h.overrideKey == note->key) return true;
    if (h.overrideKey != -1) continue;
    // The session's single revert is spent; later cancel presses pass through.
    if (h.overrideUsed) continue;
    if (!isCancelledBorrowVoice(sel, h.degree, note->key % 12, borrow)) continue;

    // The cancel note sits below the chord's top, except the un-borrowed top when the
    // inverted top was borrowed from the previous chord, which sits above it.
    int classes[kStackedChordNotes];
    invertedChordClasses(sel, h.degree, kNoBorrow, h.inversion, classes);
    const bool aboveTop = h.topBorrowPrev &&
                          classes[kStackedChordNotes - 1] % 12 == note->key % 12;
    if (aboveTop ? note->key <= h.key : note->key >= h.key) continue;

    // Swap the borrowed voices back in place, with the pressed note sounding.
    const Chord chord = buildOverrideChord(sel, h.degree, h.key, note->key, h.voicing,
                                           h.inversion);
    revoiceHeldChord(rc, &h, note, out, chord);
    h.overrideKey = note->key;
    h.overrideUsed = true;
    bhlLog("override chord key=%d degree=%d with key=%d", h.key, h.degree, note->key);
    return true;
  }

  return false;
}

// The counterpart of undoBorrow: the release of a cancel note ends the chord's
// un-borrowed form. A key release must not sound a new note, so the borrowed shape is
// re-claimed only where it is already sounding; the rest of it stays silent until the
// chord is re-triggered. Returns true when anything was restored.
bool restoreBorrowedForm(Bhl *rc, const clap_event_note_t *note, const clap_output_events_t *out)
{
  const ScaleSelection sel = activeSelection(rc);
  const BorrowSettings borrow = rc->borrowSettings();

  bool restored = false;
  for (auto &h : rc->held)
  {
    if (!h.active || h.overrideKey != note->key) continue;
    if (note->channel >= 0 && h.channel != note->channel) continue;

    const Chord chord = buildDegreeChord(sel, h.degree, h.key, h.voicing, borrow);

    // Snapshot the current voices before rewriting the list in place.
    const int oldCount = h.count;
    int16_t oldKeys[kStackedChordNotes] = {};
    int16_t oldChannels[kStackedChordNotes] = {};
    int32_t oldNoteIds[kStackedChordNotes] = {};
    for (int i = 0; i < oldCount; ++i)
    {
      oldKeys[i] = h.voices[i].key;
      oldChannels[i] = h.voices[i].channel;
      oldNoteIds[i] = h.voices[i].noteId;
    }

    // The borrowed notes that are already sounding, on the channel each of them sounds.
    int keep[kStackedChordNotes] = {};
    int keepCount = 0;
    for (int i = 0; i < chord.count; ++i)
      if (findPooledVoice(rc, rc->voiceChannel(kNoteChannelParams[i], h.channel),
                          chord.notes[i]))
        keep[keepCount++] = chord.notes[i];

    // The un-borrowed notes the borrowed shape does not keep go quiet.
    for (int i = 0; i < oldCount; ++i)
    {
      bool kept = false;
      for (int k = 0; k < keepCount; ++k)
        if (keep[k] == oldKeys[i]) kept = true;
      if (kept) continue;
      rc->gui.chordOff(oldKeys[i]);
      releaseVoice(rc, out, note->header.time, oldChannels[i], oldKeys[i], h.velocity,
                   CLAP_EVENT_NOTE_OFF);
    }

    // Rebuild the voice list: a kept note carries its existing claim over (no
    // re-trigger), and a kept note no chord claimed -- another chord is sounding it --
    // gets a fresh one. Nothing new is ever sounded.
    int count = 0;
    for (int k = 0; k < keepCount; ++k)
    {
      int carried = -1;
      for (int i = 0; i < oldCount; ++i)
        if (oldKeys[i] == keep[k]) { carried = i; break; }
      if (carried >= 0)
      {
        h.voices[count].key = oldKeys[carried];
        h.voices[count].channel = oldChannels[carried];
        h.voices[count].noteId = oldNoteIds[carried];
      }
      else
      {
        h.voices[count].key = static_cast<int16_t>(keep[k]);
        h.voices[count].channel = rc->voiceChannel(kNoteChannelParams[k], h.channel);
        h.voices[count].noteId =
            acquireVoice(rc, out, note->header.time, h.voices[count].channel,
                         static_cast<int16_t>(keep[k]),
                         rc->scaleVelocity(kNoteVelocityParams[k], h.velocity));
        rc->gui.chordOn(keep[k]);
      }
      ++count;
    }
    h.count = count;
    h.overrideKey = -1;
    bhlLog("restore borrowed chord key=%d degree=%d kept=%d silent", h.key, h.degree, keepCount);
    restored = true;
  }

  return restored;
}

void triggerChord(Bhl *rc, const clap_event_note_t *note, const clap_event_header_t *hdr,
                  const clap_output_events_t *out)
{
  // Re-triggering a key that is already sounding releases the previous chord first.
  releaseAllMatching(rc, note->channel, note->key, out, note->header.time, 0.0);

  const ScaleSelection sel = activeSelection(rc);
  const auto voicing = static_cast<VoicingType>(rc->paramInt(kParamVoicing));
  const auto inversion = rc->inversion();
  const BorrowSettings borrow = rc->borrowSettings();

  // Contrary motion disables the borrow revert, and with it the borrow session that
  // keeps keys below a borrowed chord's top from triggering; a session left over
  // from when the switch was on goes quiet with it.
  const bool contrary = rc->contraryMotionEnabled();
  if (!contrary)
  {
    rc->clearContrarySession();
    if (undoBorrow(rc, sel, note, out)) return;
  }

  // While a chord triggered with a borrow switch on is held, keys below its top do
  // not trigger: a cancel note reverts the borrow (handled above), everything else
  // passes through untouched, in-scale or not. When the top was borrowed from the
  // previous chord the space above its top belongs to the session too: the
  // un-borrowed top reverts the chord (handled above), every other note above --
  // in-scale or not -- passes through rather than triggering a chord of its own.
  if (!contrary)
  {
    for (auto &h : rc->held)
    {
      if (!h.active || !h.borrowActive) continue;
      if (note->channel >= 0 && h.channel != note->channel) continue;
      if (note->key < h.key)
      {
        forwardNoteOn(rc, out, hdr);
        return;
      }
      if (h.topBorrowPrev)
      {
        forwardNoteOn(rc, out, hdr);
        return;
      }
    }
  }

  int degree = -1;
  const Chord chord = buildBorrowedChord(sel, note->key, voicing, inversion, borrow, &degree);

  // A note outside the selected scale is passed through untouched.
  if (chord.count == 0)
  {
    forwardNoteOn(rc, out, hdr);
    return;
  }

  HeldChord *held = allocHeld(rc);
  if (!held) return;  // Out of slots: better to drop the chord than to leak notes.

  const int16_t channel = note->channel < 0 ? 0 : note->channel;

  held->active = true;
  ++rc->heldCount;
  held->serial = 0;
  held->velocity = note->velocity;
  held->channel = channel;
  held->key = note->key;
  held->degree = degree;
  held->voicing = voicing;
  held->inversion = inversion;
  held->borrowActive = borrow.top != BorrowDir::None || borrow.second != BorrowDir::None ||
                       borrow.third != BorrowDir::None || borrow.fourth != BorrowDir::None;
  // The voice that sits on top of the inverted chord (root-position voice index
  // (inversion + 3) mod 4) is what the session bookkeeping tracks: its borrow switch
  // decides whether the un-borrowed form sits above the triggered top.
  const BorrowDir voiceBorrow[kStackedChordNotes] = {borrow.fourth, borrow.third,
                                                     borrow.second, borrow.top};
  held->topBorrowPrev =
      voiceBorrow[(static_cast<int>(inversion) + kStackedChordNotes - 1) %
                  kStackedChordNotes] == BorrowDir::Prev;
  held->overrideKey = -1;
  held->overrideUsed = false;
  held->count = chord.count;

  // When two voices share a key (a borrowed note coinciding with the top), the first
  // claim's velocity wins and the pool ref-counts the single physical note.
  for (int i = 0; i < chord.count; ++i)
  {
    held->voices[i].key = static_cast<int16_t>(chord.notes[i]);
    held->voices[i].channel = rc->voiceChannel(kNoteChannelParams[i], channel);
    held->voices[i].noteId = -1;
    rc->gui.chordOn(chord.notes[i]);

    held->voices[i].noteId =
        acquireVoice(rc, out, note->header.time, held->voices[i].channel,
                     static_cast<int16_t>(chord.notes[i]),
                     rc->scaleVelocity(kNoteVelocityParams[i], note->velocity));
  }

  // With contrary motion on, an in-scale press above the session key adds the
  // session's contrary note to this chord, and the session's own chord yields: its
  // notes go quiet, so the left hand moves down as the right hand moves up. The
  // session itself starts with the first in-scale trigger press and lives until its
  // trigger key is released; presses above it add contrary notes against the
  // original session rather than moving it. The bottom note the contrary walk
  // starts from is the bottom of the chord the session key triggered -- the
  // dropped bottom in drop voicings, since the chord notes come out sorted -- at
  // trigger time.
  if (contrary)
  {
    const int sessionKey = rc->contraryKey;
    int extraNote = -1;
    if (sessionKey >= 0 && note->key > sessionKey &&
        (note->channel < 0 || note->channel == rc->contraryChannel))
      extraNote = contraryNote(sel, sessionKey, rc->contraryBottom, note->key);

    if (extraNote >= 0)
    {
      held->voices[held->count].key = static_cast<int16_t>(extraNote);
      held->voices[held->count].channel =
          rc->voiceChannel(kNoteChannelParams[kStackedChordNotes], channel);
      held->voices[held->count].noteId =
          acquireVoice(rc, out, note->header.time, held->voices[held->count].channel,
                       static_cast<int16_t>(extraNote),
                       rc->scaleVelocity(kNoteVelocityParams[kStackedChordNotes],
                                         note->velocity));
      rc->gui.chordOn(extraNote);
      ++held->count;
    }

    if (rc->contraryKey < 0)
    {
      rc->contraryChannel = channel;
      rc->contraryKey = note->key;
      rc->contraryBottom = chord.notes[0];
    }

    // The session's chord releases after the new chord's claims are in place, so a
    // note both chords share stays sounding (the new chord still owns it) rather than
    // flicking off and on.
    if (extraNote >= 0)
    {
      if (HeldChord *session = findHeld(rc, rc->contraryChannel, sessionKey))
        releaseHeld(rc, session, out, note->header.time, session->velocity);
    }
  }

  rc->gui.rootKey.store(note->key, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Event dispatch
// ---------------------------------------------------------------------------

void handleEvent(Bhl *rc, const clap_event_header_t *hdr, const clap_output_events_t *out)
{
  if (hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;

  if (hdr->type == CLAP_EVENT_NOTE_ON || hdr->type == CLAP_EVENT_NOTE_OFF ||
      hdr->type == CLAP_EVENT_NOTE_CHOKE)
  {
    const auto *n = reinterpret_cast<const clap_event_note_t *>(hdr);
    bhlLog("in %s key=%d ch=%d vel=%.3f t=%u",
           hdr->type == CLAP_EVENT_NOTE_ON ? "on" : (hdr->type == CLAP_EVENT_NOTE_CHOKE ? "choke" : "off"),
           n->key, n->channel, n->velocity, hdr->time);
  }

  switch (hdr->type)
  {
    case CLAP_EVENT_PARAM_VALUE:
    {
      const auto *ev = reinterpret_cast<const clap_event_param_value_t *>(hdr);
      if (ev->param_id >= kNumParams) break;
      sanitizeAndStore(rc, ev);
      break;
    }

    case CLAP_EVENT_NOTE_ON:
    {
      const auto *note = reinterpret_cast<const clap_event_note_t *>(hdr);

      // Borrow reverts fire only from the trigger zone; the check runs inside
      // triggerChord. Non-trigger presses never touch held borrowed chords.
      const Zone zone = zoneOf(rc, note->key);

      switch (zone)
      {
        case Zone::Control:
          handleControlKey(rc, note, true);  // Identifies the scale; never sounds.
          break;
        case Zone::Trigger:
          // With nothing held in the control zone no scale is in force, so the key
          // passes through untouched rather than sounding a latched scale's stack.
          // In custom mode a recorded scale in force is the same, but an empty
          // custom scale has nothing to play either.
          if (!scaleInForce(rc))
          {
            forwardNoteOn(rc, out, hdr);
            break;
          }
          triggerChord(rc, note, hdr, out);
          break;
        case Zone::Below:
          // Forwarded untouched, and remembered if it went.
          forwardNoteOn(rc, out, hdr);
          break;
      }
      break;
    }

    case CLAP_EVENT_NOTE_OFF:
    case CLAP_EVENT_NOTE_CHOKE:
    {
      const auto *note = reinterpret_cast<const clap_event_note_t *>(hdr);
      const uint16_t outType =
          hdr->type == CLAP_EVENT_NOTE_CHOKE ? CLAP_EVENT_NOTE_CHOKE : CLAP_EVENT_NOTE_OFF;

      // Control-zone bookkeeping: a release updates the held set even for keys that own
      // no chord. (For trigger keys this is a no-op; a key's control count can only be
      // nonzero from a control press.)
      handleControlKey(rc, note, false);

      // Releasing the trigger key of a chord in its un-borrowed form does not kill
      // it: the cancel key, still pressed, takes over ownership, so the notes keep
      // sounding as long as that key is held.
      for (auto &h : rc->held)
      {
        if (!h.active || h.key != note->key) continue;
        if (note->channel >= 0 && h.channel != note->channel) continue;
        if (h.overrideKey == -1) continue;
        h.key = h.overrideKey;
        h.overrideKey = -1;
        rc->gui.rootKey.store(h.key, std::memory_order_relaxed);
      }

      // Releasing the contrary-motion session's trigger key ends the session. Checked
      // against the stored key, not the zones: the boundaries may have moved since the
      // key went down, and the session survives the contrary switch being flipped
      // (a release of a stale session key is harmless either way).
      if (rc->contraryKey == note->key &&
          (note->channel < 0 || note->channel == rc->contraryChannel))
        rc->clearContrarySession();

      // Release by what the key owns rather than by where the zones sit now: the
      // boundaries are parameters and may have moved since the key went down. Deciding
      // from the current zones instead is how a chord gets left ringing.
      if (releaseAllMatching(rc, note->channel, note->key, out, hdr->time, note->velocity,
                             outType))
        break;

      // The released key may have been cancelling a held chord's borrowing; it goes
      // back to its borrowed form.
      if (restoreBorrowedForm(rc, note, out))
        break;

      if (takeForwarded(rc, note->channel, note->key))
      {
        // The press sounded its own note, so its note-off goes through. The key may
        // also be a held chord's shared voice: drop the press's claim on it, and the
        // pool sends its off when it is last, if any.
        if (note->channel >= 0) releaseVoice(rc, out, hdr->time, note->channel & 0xf,
                                             note->key, note->velocity, outType);
        passThrough(out, hdr);
        break;
      }

      // Nothing was sounded for this key -- a control press, or a note that arrived
      // before the plugin was listening. Either way there is nothing to release.
      break;
    }

    case CLAP_EVENT_NOTE_EXPRESSION:
    {
      // Apply the expression to every voice the source key generated.
      const auto *exp = reinterpret_cast<const clap_event_note_expression_t *>(hdr);
      HeldChord *held = findHeld(rc, exp->channel, exp->key);
      if (!held)
      {
        passThrough(out, hdr);
        break;
      }
      for (int i = 0; i < held->count; ++i)
      {
        // A voice that joined a forwarded press never got its own note id, so there
        // is nothing of it to address.
        if (held->voices[i].noteId < 0) continue;
        clap_event_note_expression_t copy = *exp;
        copy.note_id = held->voices[i].noteId;
        // Addressed on the channel the voice sounds on, which a channel parameter can
        // have moved away from the trigger key's.
        copy.channel = held->voices[i].channel;
        copy.key = held->voices[i].key;
        out->try_push(out, &copy.header);
      }
      break;
    }

    // Controllers, pitch bend, aftertouch and friends arrive as raw MIDI regardless of
    // the note dialect; they are channel-wide, so forward them untouched.
    case CLAP_EVENT_MIDI:
    case CLAP_EVENT_MIDI2:
      passThrough(out, hdr);
      break;

    case CLAP_EVENT_MIDI_SYSEX:
    {
      // Never echo SysEx. bh-lab has no SysEx functionality, and Logic sends its
      // own host messages down the input -- including the host tuning table
      // ("Logic Tuning Data", F0 7E 7F 08 ...) at every plugin load; echoing it
      // back makes Logic re-apply it and shift note pitch (the 0.16.0 pitch
      // bug). Dropping it unconditionally avoids depending on the exact header,
      // which Logic is free to change.
      const auto *sx = reinterpret_cast<const clap_event_midi_sysex_t *>(hdr);
      bhlLog("sysex dropped size=%u first=0x%02X", sx->size,
             sx->buffer ? sx->buffer[0] : 0);
      break;
    }

    default:
      break;
  }
}

// ---------------------------------------------------------------------------
// clap_plugin_params
// ---------------------------------------------------------------------------

uint32_t CLAP_ABI paramsCount(const clap_plugin_t *)
{
  return kNumParams;
}

bool CLAP_ABI paramsGetInfo(const clap_plugin_t *, uint32_t index, clap_param_info_t *info)
{
  if (index >= kNumParams) return false;
  const ParamDef &def = kParamDefs[index];

  *info = {};
  info->id = def.id;
  info->flags = CLAP_PARAM_IS_AUTOMATABLE | (def.stepped ? CLAP_PARAM_IS_STEPPED : 0);
  info->cookie = nullptr;
  snprintf(info->name, CLAP_NAME_SIZE, "%s", def.name);
  snprintf(info->module, CLAP_PATH_SIZE, "%s", "");
  info->min_value = def.min;
  info->max_value = def.max;
  info->default_value = def.def;
  return true;
}

bool CLAP_ABI paramsGetValue(const clap_plugin_t *plugin, clap_id id, double *out)
{
  if (id >= kNumParams) return false;
  *out = self(plugin)->paramValue(static_cast<ParamId>(id));
  return true;
}

bool CLAP_ABI paramsValueToText(const clap_plugin_t *, clap_id id, double value, char *out,
                                uint32_t cap)
{
  const int v = static_cast<int>(value + (value < 0 ? -0.5 : 0.5));

  switch (id)
  {
    case kParamVoicing:
      snprintf(out, cap, "%s", voicingTypeName(static_cast<VoicingType>(v)));
      return true;
    case kParamBorrowTop:
    case kParamBorrowSecond:
    case kParamBorrowThird:
    case kParamBorrowFourth:
      snprintf(out, cap, "%s", borrowDirName(static_cast<BorrowDir>(v)));
      return true;
    case kParamInversion:
      snprintf(out, cap, "%s", inversionTypeName(static_cast<InversionType>(v)));
      return true;
    case kParamContraryMotion:
      snprintf(out, cap, "%s", v >= 0.5 ? "On" : "Off");
      return true;
    case kParamVelBottom:
    case kParamVelSecond:
    case kParamVelThird:
    case kParamVelTop:
    case kParamVelContrary:
      snprintf(out, cap, "%.0f%%", value * 100.0);
      return true;
    case kParamControlRoot:
    case kParamTriggerStart:
    {
      char note[16];
      formatNoteName(v, note, sizeof(note));
      snprintf(out, cap, "%s (%d)", note, v);
      return true;
    }
    case kParamChanFourth:
    case kParamChanThird:
    case kParamChanSecond:
    case kParamChanTop:
    case kParamChanContrary:
      // Follow is the pressed key's channel; the numbers are the channels 1..16.
      if (v <= 0)
        snprintf(out, cap, "Follow");
      else
        snprintf(out, cap, "Ch %d", v);
      return true;
    default:
      return false;
  }
}

bool CLAP_ABI paramsTextToValue(const clap_plugin_t *, clap_id id, const char *text, double *out)
{
  if (id >= kNumParams || !text || !out) return false;

  switch (id)
  {
    case kParamVoicing:
      for (int i = 0; i < static_cast<int>(VoicingType::Count); ++i)
        if (strcasecmp(text, voicingTypeName(static_cast<VoicingType>(i))) == 0)
        {
          *out = i;
          return true;
        }
      break;
    case kParamBorrowTop:
    case kParamBorrowSecond:
    case kParamBorrowThird:
    case kParamBorrowFourth:
      for (int i = 0; i < static_cast<int>(BorrowDir::Count); ++i)
        if (strcasecmp(text, borrowDirName(static_cast<BorrowDir>(i))) == 0)
        {
          *out = i;
          return true;
        }
      break;
    case kParamInversion:
      for (int i = 0; i < static_cast<int>(InversionType::Count); ++i)
        if (strcasecmp(text, inversionTypeName(static_cast<InversionType>(i))) == 0)
        {
          *out = i;
          return true;
        }
      break;
    case kParamContraryMotion:
      if (strcasecmp(text, "on") == 0)
      {
        *out = 1;
        return true;
      }
      if (strcasecmp(text, "off") == 0)
      {
        *out = 0;
        return true;
      }
      break;
    case kParamVelBottom:
    case kParamVelSecond:
    case kParamVelThird:
    case kParamVelTop:
    case kParamVelContrary:
      // Accept a plain factor ("1.5") or a percentage ("150%"). The whole
      // string must be consumed: trailing junk such as "75x" or "48abc"
      // is rejected rather than silently parsed as a prefix.
      {
        char *end = nullptr;
        const double v = strtod(text, &end);
        if (end != text && end && (*end == '\0' || (*end == '%' && end[1] == '\0')))
        {
          *out = (*end == '%') ? v / 100.0 : v;
          return true;
        }
      }
      break;
    default:
      break;
  }

  // Fall back to a plain number so typing "48" into the zone fields works.
  // Again the whole string must be consumed ("48abc" is not "48").
  char *end = nullptr;
  const double v = strtod(text, &end);
  if (end == text || !end || *end != '\0') return false;
  *out = v;
  return true;
}

void CLAP_ABI paramsFlush(const clap_plugin_t *plugin, const clap_input_events_t *in,
                          const clap_output_events_t *out)
{
  Bhl *rc = self(plugin);
  drainGuiRequests(rc, out, 0);
  const uint32_t count = in->size(in);
  for (uint32_t i = 0; i < count; ++i)
  {
    const clap_event_header_t *hdr = in->get(in, i);
    if (hdr->space_id == CLAP_CORE_EVENT_SPACE_ID && hdr->type == CLAP_EVENT_PARAM_VALUE)
    {
      const auto *ev = reinterpret_cast<const clap_event_param_value_t *>(hdr);
      if (ev->param_id >= kNumParams) continue;
      sanitizeAndStore(rc, ev);
    }
  }
  rc->publishToGui();
}

const clap_plugin_params_t kParamsExtension = {paramsCount,        paramsGetInfo,
                                               paramsGetValue,     paramsValueToText,
                                               paramsTextToValue,  paramsFlush};

// AUv2 display order (clap-wrapper's CLAP_PLUGIN_AUV2_PARAM_ORDERING extension):
// the order the AUv2 parameter list shows, independent of the frozen CLAP ids.
// order[position] is the CLAP param index at that position. Borrow switches sit
// together, voicing-related params next to each other, velocities read top-down.
constexpr size_t kAuv2DisplayOrder[kNumParams] = {
    0,   // Voicing
    13,  // Inversion
    1,   // Control Zone Root
    2,   // Trigger Zone Start
    3,   // Borrow Top
    4,   // Borrow 2nd
    5,   // Borrow 3rd
    12,  // Borrow 4th
    6,   // Contrary Motion
    10,  // Velocity Top
    9,   // Velocity 2nd (second from the top)
    8,   // Velocity 3rd (third from the top)
    7,   // Velocity 4th (bottom voice)
    11,  // Velocity Contrary
    17,  // Channel Top
    16,  // Channel 2nd (second from the top)
    15,  // Channel 3rd (third from the top)
    14,  // Channel 4th (bottom voice)
    18,  // Channel Contrary
};

// Compile-time sanity: every param index appears exactly once (the wrapper also
// validates at run time and asserts in debug builds).
constexpr bool kAuv2OrderIsPermutation()
{
  bool seen[kNumParams] = {};
  for (size_t i = 0; i < kNumParams; ++i)
  {
    const size_t v = kAuv2DisplayOrder[i];
    if (v >= kNumParams || seen[v]) return false;
    seen[v] = true;
  }
  return true;
}
static_assert(kAuv2OrderIsPermutation(), "AUv2 display order must be a permutation");

bool CLAP_ABI auv2GetParamOrder(const clap_plugin_t *, size_t *order, size_t paramCount)
{
  if (paramCount != kNumParams) return false;
  memcpy(order, kAuv2DisplayOrder, sizeof(kAuv2DisplayOrder));
  return true;
}

const clap_plugin_auv2_param_ordering_t kAuv2ParamOrderingExtension = {auv2GetParamOrder};

// ---------------------------------------------------------------------------
// clap_plugin_note_ports / audio_ports
// ---------------------------------------------------------------------------

uint32_t CLAP_ABI notePortsCount(const clap_plugin_t *, bool)
{
  return 1;
}

bool CLAP_ABI notePortsGet(const clap_plugin_t *, uint32_t index, bool isInput,
                           clap_note_port_info_t *info)
{
  if (index != 0) return false;
  *info = {};
  info->id = 0;
  info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
  info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
  snprintf(info->name, CLAP_NAME_SIZE, "%s", isInput ? "Keys" : "Chords");
  return true;
}

const clap_plugin_note_ports_t kNotePortsExtension = {notePortsCount, notePortsGet};

// The plugin touches no audio, but AUv2 hosts (and auval) expect a MIDI processor to
// still present a main audio bus pair; with none, AudioUnitInitialize fails with
// kAudioUnitErr_InvalidElement (-10877). Do not remove these ports without re-testing
// that. Audio is copied straight through -- see passThroughAudio.
uint32_t CLAP_ABI audioPortsCount(const clap_plugin_t *, bool)
{
  return 1;
}

bool CLAP_ABI audioPortsGet(const clap_plugin_t *, uint32_t index, bool isInput,
                            clap_audio_port_info_t *info)
{
  if (index != 0) return false;
  *info = {};
  info->id = 0;
  snprintf(info->name, CLAP_NAME_SIZE, "%s", isInput ? "In" : "Out");
  info->flags = CLAP_AUDIO_PORT_IS_MAIN;
  info->channel_count = 2;
  info->port_type = CLAP_PORT_STEREO;
  info->in_place_pair = 0;
  return true;
}

const clap_plugin_audio_ports_t kAudioPortsExtension = {audioPortsCount, audioPortsGet};

// ---------------------------------------------------------------------------
// clap_plugin_state
// ---------------------------------------------------------------------------

constexpr uint32_t kStateVersion = 8;

// Read all `bytes` bytes from the stream or fail.
static bool readAll(const clap_istream_t *stream, void *dst, uint64_t bytes)
{
  auto *p = static_cast<uint8_t *>(dst);
  uint64_t left = bytes;
  while (left > 0)
  {
    const int64_t read = stream->read(stream, p, left);
    if (read < 0 || read == 0) return false;
    p += read;
    left -= static_cast<uint64_t>(read);
  }
  return true;
}

// Write all `bytes` bytes to the stream or fail.
static bool writeAll(const clap_ostream_t *stream, const void *src, uint64_t bytes)
{
  const auto *p = static_cast<const uint8_t *>(src);
  uint64_t left = bytes;
  while (left > 0)
  {
    const int64_t written = stream->write(stream, p, left);
    if (written <= 0) return false;
    p += written;
    left -= static_cast<uint64_t>(written);
  }
  return true;
}

// Layout v8: version, kNumParams, params, selection (auto), customMode, customMask.
// V7 is the same with one parameter fewer per added batch: v8 appended the five output
// channel parameters (14..18), so a v7 file carries 14 params where v8 carries 19 and
// loads its own params, leaving the new ones at their defaults. V6 carried a custom
// scale name after the mask, which lived in this blob and no longer does; v6 files
// still load, with the name bytes discarded. V5 is the same minus the custom doubles;
// it loads as auto with an empty custom scale.
constexpr int kStateDoubles = 2 + kNumParams + 3;  // 2 header + params + selection + 2 custom fields

bool CLAP_ABI stateSave(const clap_plugin_t *plugin, const clap_ostream_t *stream)
{
  Bhl *rc = self(plugin);

  double blob[kStateDoubles];
  blob[0] = kStateVersion;
  blob[1] = kNumParams;
  for (int i = 0; i < kNumParams; ++i) blob[2 + i] = rc->paramValue(static_cast<ParamId>(i));
  blob[2 + kNumParams] = rc->selection.load(std::memory_order_relaxed);
  blob[3 + kNumParams] = rc->customMode.load(std::memory_order_relaxed);
  blob[4 + kNumParams] = rc->customMask.load(std::memory_order_relaxed);
  bhlLog("stateSave v=%u size=%zu params=[%.1f %.1f %.1f] sel=%d mode=%d mask=%04x",
         kStateVersion, sizeof(blob), blob[2], blob[3], blob[4], (int)blob[2 + kNumParams],
         (int)blob[3 + kNumParams], (int)blob[4 + kNumParams]);

  return writeAll(stream, blob, sizeof(blob));
}

bool CLAP_ABI stateLoad(const clap_plugin_t *plugin, const clap_istream_t *stream)
{
  Bhl *rc = self(plugin);

  double header[2] = {0, 0};
  if (!readAll(stream, header, sizeof(header))) return false;
  const int version = static_cast<int>(std::lround(header[0]));
  if (version < 5 || version > static_cast<int>(kStateVersion)) return false;
  // The file carries as many parameters as the build that wrote it had; anything
  // appended since keeps its current value.
  const int fileParams = static_cast<int>(std::lround(header[1]));
  if (fileParams < 0 || fileParams > kNumParams) return false;

  // The tail carries params, the auto selection, and (v6+) custom mode/mask.
  // V6 additionally carries the long-gone nameLen double after the mask.
  double tail[kNumParams + 4] = {};
  for (int i = 0; i < kNumParams; ++i)
    tail[i] = rc->paramValue(static_cast<ParamId>(i));
  tail[kNumParams] = rc->selection.load(std::memory_order_relaxed);

  const bool hasCustom = version >= 6;
  const uint64_t tailBytes =
      (version == 6
           ? (static_cast<uint64_t>(fileParams) + 4) * sizeof(double)
           : (version >= 7 ? (static_cast<uint64_t>(fileParams) + 3) * sizeof(double)
                           : (static_cast<uint64_t>(fileParams) + 1) * sizeof(double)));
  if (!readAll(stream, tail, tailBytes)) return false;

  // Validate everything before touching the plugin state: a rejected load must leave
  // the current values in place, not a half-migrated mix.
  int mode = 0;
  int mask = 0;
  if (version >= 7)
  {
    mode = static_cast<int>(std::lround(tail[fileParams + 1]));
    mask = static_cast<int>(std::lround(tail[fileParams + 2]));
    if (mode != 0 && mode != 1) return false;
    if (mask < 0 || mask > 0xfff) return false;
    if (mask != 0)
    {
      int bits = 0;
      for (int pc = 0; pc < 12; ++pc) bits += (mask >> pc) & 1u;
      if (bits != kScaleNoteCount) return false;  // Not a valid recorded scale.
    }
  }
  else if (version == 6)
  {
    // V6 carried the (long-gone) scale name after the mask: the bytes exist, so read
    // and discard them to keep the stream aligned, and skip the name on load.
    mode = static_cast<int>(std::lround(tail[fileParams + 1]));
    mask = static_cast<int>(std::lround(tail[fileParams + 2]));
    if (mode != 0 && mode != 1) return false;
    if (mask < 0 || mask > 0xfff) return false;
    if (mask != 0)
    {
      int bits = 0;
      for (int pc = 0; pc < 12; ++pc) bits += (mask >> pc) & 1u;
      if (bits != kScaleNoteCount) return false;  // Not a valid recorded scale.
    }
    char nameBytes[33];
    if (!readAll(stream, nameBytes, sizeof(nameBytes))) return false;
  }

  // Validate the auto selection before touching any state (the comment above
  // promises a rejected load leaves the current values in place): the family
  // must be a built-in one (0..DimComb -- Custom is a recorded scale, never an
  // auto latch), and DimComb's key pitch class must be 0..2, the only three
  // distinct combinations. Anything else is rejected wholesale.
  const double sel = tail[fileParams];
  if (!std::isfinite(sel) || sel < 0 ||
      sel >= static_cast<double>(ScaleFamily::Count) * 12)
    return false;
  const int encoded = static_cast<int>(std::round(sel));
  const int family = encoded / 12;
  const int keyPc = encoded % 12;
  if (family > static_cast<int>(ScaleFamily::DimComb)) return false;
  if (family == static_cast<int>(ScaleFamily::DimComb) && keyPc > 2) return false;

  for (int i = 0; i < fileParams; ++i)
    rc->params[i].store(sanitizeParam(i, tail[i]), std::memory_order_relaxed);
  rc->selection.store(encoded, std::memory_order_relaxed);

  // The custom scale is restored wholesale: version 5 predates it, so it loads as
  // auto with an empty custom scale.
  if (hasCustom)
  {
    rc->customMode.store(mode, std::memory_order_relaxed);
    rc->customMask.store(static_cast<uint16_t>(mask), std::memory_order_relaxed);
  }
  else
  {
    rc->customMode.store(0, std::memory_order_relaxed);
    rc->customMask.store(0, std::memory_order_relaxed);
  }
  rc->recording.store(0, std::memory_order_relaxed);
  rc->recordMask.store(0, std::memory_order_relaxed);

  // Mirror the restored fields into the view; the load happens off the audio thread
  // and nothing else would refresh the mirror.
  rc->publishToGui();

  bhlLog("stateLoad v=%d ok=1 params=[%.1f %.1f %.1f] sel=%d mode=%d mask=%04x", version,
         tail[0], tail[1], tail[2], (int)rc->selection.load(std::memory_order_relaxed),
         (int)rc->customMode.load(std::memory_order_relaxed),
         (int)rc->customMask.load(std::memory_order_relaxed));
  return true;
}

const clap_plugin_state_t kStateExtension = {stateSave, stateLoad};

// ---------------------------------------------------------------------------
// clap_plugin_gui -- a fixed-size Cocoa view; see bhl_gui.mm
// ---------------------------------------------------------------------------

#if defined(__APPLE__)

bool CLAP_ABI guiIsApiSupported(const clap_plugin_t *, const char *api, bool isFloating)
{
  return !isFloating && !strcmp(api, CLAP_WINDOW_API_COCOA);
}

bool CLAP_ABI guiGetPreferredApi(const clap_plugin_t *, const char **api, bool *isFloating)
{
  *api = CLAP_WINDOW_API_COCOA;
  *isFloating = false;
  return true;
}

bool CLAP_ABI guiCreateView(const clap_plugin_t *plugin, const char *api, bool isFloating)
{
  if (!guiIsApiSupported(plugin, api, isFloating)) return false;
  Bhl *rc = self(plugin);
  if (rc->guiView) return true;
  rc->publishToGui();
  rc->guiView = guiCreate(&rc->gui);
  return rc->guiView != nullptr;
}

void CLAP_ABI guiDestroyView(const clap_plugin_t *plugin)
{
  Bhl *rc = self(plugin);
  guiDestroy(rc->guiView);
  rc->guiView = nullptr;
}

bool CLAP_ABI guiSetScaleFn(const clap_plugin_t *, double)
{
  return false;  // The AU host works in logical pixels; Cocoa handles the backing scale.
}

bool CLAP_ABI guiGetSizeFn(const clap_plugin_t *plugin, uint32_t *width, uint32_t *height)
{
  guiPreferredSize(&self(plugin)->gui, width, height);
  return true;
}

bool CLAP_ABI guiCanResizeFn(const clap_plugin_t *)
{
  return false;
}

bool CLAP_ABI guiGetResizeHintsFn(const clap_plugin_t *, clap_gui_resize_hints_t *)
{
  return false;
}

bool CLAP_ABI guiAdjustSizeFn(const clap_plugin_t *plugin, uint32_t *width, uint32_t *height)
{
  return guiGetSizeFn(plugin, width, height);
}

bool CLAP_ABI guiSetSizeFn(const clap_plugin_t *, uint32_t, uint32_t)
{
  return true;
}

bool CLAP_ABI guiSetParentFn(const clap_plugin_t *plugin, const clap_window_t *window)
{
  Bhl *rc = self(plugin);
  if (!rc->guiView || !window || strcmp(window->api, CLAP_WINDOW_API_COCOA)) return false;
  guiSetParent(rc->guiView, window->cocoa);
  return true;
}

bool CLAP_ABI guiSetTransientFn(const clap_plugin_t *, const clap_window_t *)
{
  return false;
}

void CLAP_ABI guiSuggestTitleFn(const clap_plugin_t *, const char *)
{
}

bool CLAP_ABI guiShowFn(const clap_plugin_t *plugin)
{
  Bhl *rc = self(plugin);
  if (!rc->guiView) return false;
  guiShow(rc->guiView);
  return true;
}

bool CLAP_ABI guiHideFn(const clap_plugin_t *plugin)
{
  Bhl *rc = self(plugin);
  if (!rc->guiView) return false;
  guiHide(rc->guiView);
  return true;
}

const clap_plugin_gui_t kGuiExtension = {guiIsApiSupported,
                                         guiGetPreferredApi,
                                         guiCreateView,
                                         guiDestroyView,
                                         guiSetScaleFn,
                                         guiGetSizeFn,
                                         guiCanResizeFn,
                                         guiGetResizeHintsFn,
                                         guiAdjustSizeFn,
                                         guiSetSizeFn,
                                         guiSetParentFn,
                                         guiSetTransientFn,
                                         guiSuggestTitleFn,
                                         guiShowFn,
                                         guiHideFn};
#endif  // __APPLE__

// ---------------------------------------------------------------------------
// clap_plugin
// ---------------------------------------------------------------------------

const char *kFeatures[] = {CLAP_PLUGIN_FEATURE_NOTE_EFFECT, CLAP_PLUGIN_FEATURE_UTILITY, nullptr};

const clap_plugin_descriptor_t kDescriptor = {
    CLAP_VERSION_INIT,
    "com.mayreh.bhlab",
    "bh-lab",
    "mayreh",
    "https://github.com/",
    "",
    "",
    "0.3.0",
    "Barry Harris's stacked diminished scales: the control octave identifies the scale, "
    "and trigger keys sound its stacked chords.",
    kFeatures};

void requestHostFlush(void *context)
{
  Bhl *rc = static_cast<Bhl *>(context);
  if (rc->hostParams && rc->hostParams->request_flush) rc->hostParams->request_flush(rc->host);
}

bool CLAP_ABI pluginInit(const clap_plugin_t *plugin)
{
  Bhl *rc = self(plugin);
  rc->hostParams =
      static_cast<const clap_host_params_t *>(rc->host->get_extension(rc->host, CLAP_EXT_PARAMS));
  rc->hostState =
      static_cast<const clap_host_state_t *>(rc->host->get_extension(rc->host, CLAP_EXT_STATE));
  rc->gui.requestFlush = requestHostFlush;
  rc->gui.requestFlushContext = rc;
  return true;
}

void CLAP_ABI pluginDestroy(const clap_plugin_t *plugin)
{
  Bhl *rc = self(plugin);
#if defined(__APPLE__)
  if (rc->guiView) guiDestroyView(plugin);
#endif
  delete rc;
}

bool CLAP_ABI pluginActivate(const clap_plugin_t *plugin, double sampleRate, uint32_t, uint32_t)
{
  Bhl *rc = self(plugin);
  rc->sampleRate = sampleRate > 0 ? sampleRate : 48000.0;
  // The contrary-motion session is transient and must not outlive an
  // activation boundary, just as pluginReset drops it on a timeline jump;
  // held voices are left alone here because the host owns silencing them
  // on deactivate, unlike a reset mid-playback.
  rc->clearContrarySession();
  bhlLog("activate rate=%.1f heldKeys=%d selection=%d", rc->sampleRate, rc->controlHeldKeys,
         rc->selection.load(std::memory_order_relaxed));
  return true;
}

void CLAP_ABI pluginDeactivate(const clap_plugin_t *)
{
}

bool CLAP_ABI pluginStartProcessing(const clap_plugin_t *)
{
  return true;
}

void CLAP_ABI pluginStopProcessing(const clap_plugin_t *)
{
}

void CLAP_ABI pluginReset(const clap_plugin_t *plugin)
{
  // The host is telling us the timeline jumped; it is responsible for silencing the
  // notes we emitted, so just forget them rather than tracking phantom voices.
  Bhl *rc = self(plugin);
  bhlLog("reset");
  for (auto &h : rc->held)
  {
    h.active = false;
    h.count = 0;
  }
  rc->heldCount = 0;
  for (auto &v : rc->voicePool)
  {
    v.active = false;
    v.refs = 0;
    v.noteId = -1;
  }
  rc->voiceCount = 0;
  for (auto &pending : rc->pendingOffs) pending.active = false;
  std::memset(rc->forwarded, 0, sizeof(rc->forwarded));
  std::memset(rc->controlHeld, 0, sizeof(rc->controlHeld));
  rc->controlHeldKeys = 0;
  rc->clearContrarySession();
  rc->gui.allNotesOff();
}

// The ports exist only to satisfy the host; whatever arrives is handed straight on. In
// place (the usual case, since the ports declare themselves as a pair) there is nothing
// to do -- but a host is free to give us separate buffers, and then an untouched output
// would be silence or worse.
void passThroughAudio(const clap_process_t *process)
{
  const uint32_t ports = process->audio_outputs_count;
  for (uint32_t port = 0; port < ports; ++port)
  {
    const clap_audio_buffer_t &out = process->audio_outputs[port];
    const bool haveInput = port < process->audio_inputs_count;
    const clap_audio_buffer_t *in = haveInput ? &process->audio_inputs[port] : nullptr;

    for (uint32_t channel = 0; channel < out.channel_count; ++channel)
    {
      const bool copyable = in && channel < in->channel_count;

      if (out.data32)
      {
        float *target = out.data32[channel];
        if (!target) continue;
        const float *source = copyable && in->data32 ? in->data32[channel] : nullptr;
        if (source == target) continue;  // In place: already done.
        if (source)
          std::memcpy(target, source, process->frames_count * sizeof(float));
        else
          std::memset(target, 0, process->frames_count * sizeof(float));
      }
      else if (out.data64)
      {
        double *target = out.data64[channel];
        if (!target) continue;
        const double *source = copyable && in->data64 ? in->data64[channel] : nullptr;
        if (source == target) continue;
        if (source)
          std::memcpy(target, source, process->frames_count * sizeof(double));
        else
          std::memset(target, 0, process->frames_count * sizeof(double));
      }
    }
  }
}

clap_process_status CLAP_ABI pluginProcess(const clap_plugin_t *plugin,
                                           const clap_process_t *process)
{
  passThroughAudio(process);

  Bhl *rc = self(plugin);

  const clap_input_events_t *in = process->in_events;
  const clap_output_events_t *out = process->out_events;
  if (!in || !out) return CLAP_PROCESS_CONTINUE;

  drainPendingOffs(rc, out, 0);
  drainGuiRequests(rc, out, 0);

  const uint32_t events = in->size(in);
  for (uint32_t i = 0; i < events; ++i) handleEvent(rc, in->get(in, i), out);

  rc->publishToGui();
  return CLAP_PROCESS_CONTINUE;
}

const void *CLAP_ABI pluginGetExtension(const clap_plugin_t *, const char *id)
{
  if (!strcmp(id, CLAP_EXT_PARAMS)) return &kParamsExtension;
  if (!strcmp(id, CLAP_EXT_NOTE_PORTS)) return &kNotePortsExtension;
  if (!strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kAudioPortsExtension;
  if (!strcmp(id, CLAP_EXT_STATE)) return &kStateExtension;
  if (!strcmp(id, CLAP_PLUGIN_AUV2_PARAM_ORDERING)) return &kAuv2ParamOrderingExtension;
#if defined(__APPLE__)
  if (!strcmp(id, CLAP_EXT_GUI)) return &kGuiExtension;
#endif
  return nullptr;
}

void CLAP_ABI pluginOnMainThread(const clap_plugin_t *plugin)
{
  Bhl *rc = self(plugin);
  if (!rc->pendingRescan.exchange(false, std::memory_order_relaxed)) return;

  // Both of these are main-thread only, which is why the audio thread asked for a
  // callback rather than making the calls itself.
  if (rc->hostParams && rc->hostParams->rescan)
    rc->hostParams->rescan(rc->host, CLAP_PARAM_RESCAN_VALUES);
  if (rc->hostState && rc->hostState->mark_dirty) rc->hostState->mark_dirty(rc->host);
}

const clap_plugin_t *createPlugin(const clap_host_t *host)
{
  auto *rc = new Bhl();
  rc->host = host;

  for (int i = 0; i < kNumParams; ++i) rc->params[i].store(kParamDefs[i].def);

  rc->plugin.desc = &kDescriptor;
  rc->plugin.plugin_data = rc;
  rc->plugin.init = pluginInit;
  rc->plugin.destroy = pluginDestroy;
  rc->plugin.activate = pluginActivate;
  rc->plugin.deactivate = pluginDeactivate;
  rc->plugin.start_processing = pluginStartProcessing;
  rc->plugin.stop_processing = pluginStopProcessing;
  rc->plugin.reset = pluginReset;
  rc->plugin.process = pluginProcess;
  rc->plugin.get_extension = pluginGetExtension;
  rc->plugin.on_main_thread = pluginOnMainThread;

  return &rc->plugin;
}

// ---------------------------------------------------------------------------
// Factory
// ---------------------------------------------------------------------------

uint32_t CLAP_ABI factoryGetPluginCount(const clap_plugin_factory_t *)
{
  return 1;
}

const clap_plugin_descriptor_t *CLAP_ABI factoryGetPluginDescriptor(const clap_plugin_factory_t *,
                                                                    uint32_t index)
{
  return index == 0 ? &kDescriptor : nullptr;
}

const clap_plugin_t *CLAP_ABI factoryCreatePlugin(const clap_plugin_factory_t *,
                                                  const clap_host_t *host, const char *pluginId)
{
  if (!clap_version_is_compatible(host->clap_version)) return nullptr;
  if (strcmp(pluginId, kDescriptor.id)) return nullptr;
  return createPlugin(host);
}

const clap_plugin_factory_t kFactory = {factoryGetPluginCount, factoryGetPluginDescriptor,
                                        factoryCreatePlugin};

}  // namespace

extern "C"
{
  bool bhl_entry_init(const char *)
  {
    return true;
  }

  void bhl_entry_deinit()
  {
  }

  const void *bhl_entry_get_factory(const char *factoryId)
  {
    if (!strcmp(factoryId, CLAP_PLUGIN_FACTORY_ID)) return &kFactory;
    return nullptr;
  }

  void *bhl_dev_gui_state(const clap_plugin_t *plugin)
  {
    return &self(plugin)->gui;
  }
}
