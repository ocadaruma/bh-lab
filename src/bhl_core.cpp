// bh-lab core implementation. Ported from the CLAP implementation: every
// clap_output_events_t became a bhl::Sink, and the host pointers became the two
// host callbacks on Bhl. The logic itself is unchanged.

#include "bhl_core.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <strings.h>  // strcasecmp
#include <cstdlib>
#include <cstdarg>

#if defined(__APPLE__)
#include <os/log.h>
#endif

namespace bhl
{

// Debugging: every note event in and out is logged to stderr and to the
// unified log (os_log). Hosts like Logic run AUv2 plugins out-of-process, so
// os_log is the channel guaranteed to survive; a note a host reports as "out of
// the blue" can be traced to the event that caused it (Console.app: search
// "[bhl]", process AUHostingServiceXPC_arrow).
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

enum ParamId : uint32_t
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
    // 1.0 is 100%; above 1.0 amplifies (the result is clamped to the 0..1 range).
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
};

static_assert(sizeof(kParamDefs) / sizeof(ParamDef) == kNumParams,
              "parameter table out of sync with the ids");

// Parameter ids are the host's handle on automation: a lane written against an id will
// be replayed into whatever that id means later. New parameters are appended at the
// end, never inserted.
static_assert(kParamVoicing == 0 && kParamControlRoot == 1 && kParamTriggerStart == 2 &&
                  kParamBorrowTop == 3 && kParamBorrowSecond == 4 && kParamBorrowThird == 5 &&
                  kParamContraryMotion == 6 && kParamVelBottom == 7 && kParamVelSecond == 8 &&
                  kParamVelThird == 9 && kParamVelTop == 10 && kParamVelContrary == 11 &&
                  kParamBorrowFourth == 12 && kParamInversion == 13,
              "ids are frozen");

// The velocity parameter of each generated note of one trigger: the four chord notes
// low to high (the chord comes out sorted ascending), and the contrary motion's extra
// note (index kStackedChordNotes). The display labels count from the top instead
// (2nd = second from the top, 3rd, 4th = bottom), as in the Drop voicing names.
constexpr uint32_t kNoteVelocityParams[kStackedChordNotes + 1] = {
    kParamVelBottom, kParamVelSecond, kParamVelThird, kParamVelTop, kParamVelContrary};

const char *kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

void formatNoteName(int key, char *out, size_t cap)
{
  if (key < 0 || key > 127)
  {
    snprintf(out, cap, "--");
    return;
  }
  snprintf(out, cap, "%s%d", kNoteNames[key % 12], (key / 12) - 2);
}

double sanitizeParam(uint32_t id, double value)
{
  if (id >= kNumParams) return 0.0;
  const ParamDef &def = kParamDefs[id];

  if (!std::isfinite(value)) return def.def;
  if (value < def.min) return def.min;
  if (value > def.max) return def.max;
  if (def.stepped) return std::round(value);
  return value;
}

bool paramValueToText(uint32_t id, double value, char *out, size_t cap)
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
    default:
      return false;
  }
}

bool paramTextToValue(uint32_t id, const char *text, double *out)
{
  if (id >= kNumParams) return false;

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
      // Accept a plain factor ("1.5") or a percentage ("150%").
      {
        char *end = nullptr;
        const double v = strtod(text, &end);
        if (end != text)
        {
          *out = (end && *end == '%') ? v / 100.0 : v;
          return true;
        }
      }
      break;
    default:
      break;
  }

  // Fall back to a plain number so typing "48" into the zone fields works.
  char *end = nullptr;
  const double v = strtod(text, &end);
  if (end == text) return false;
  *out = v;
  return true;
}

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
  std::atomic<double> params[kNumParams];

  std::atomic<int> selection = {0};  // C major 6th diminished until identified otherwise.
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
    EventKind kind = EventKind::NoteOff;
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

  // Host callbacks; see bhlSetHostCallbacks.
  void (*hostRequestFlush)(void *) = nullptr;
  void (*hostRequestRescan)(void *) = nullptr;
  void *hostContext = nullptr;

  double paramValue(uint32_t id) const
  {
    return params[id].load(std::memory_order_relaxed);
  }
  int paramInt(uint32_t id) const
  {
    // Round away from zero: truncating a negative value (-1 + 0.5 -> -0.5 -> 0) would
    // quietly swallow the whole negative half of every bipolar parameter.
    const double value = paramValue(id);
    return static_cast<int>(value + (value < 0 ? -0.5 : 0.5));
  }

  // Mirrors the parameters the view draws. Cheap enough to call per event.
  void publishToGui()
  {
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
  // note's percentage parameter. Above 100% amplifies; the result is clamped to the
  // 0..1 velocity range.
  double scaleVelocity(uint32_t id, double base) const
  {
    const double v = base * paramValue(id);
    if (v < 0.0) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
  }

  void clearContrarySession()
  {
    contraryKey = -1;
    contraryBottom = -1;
  }
};

// ---------------------------------------------------------------------------
// Event helpers
// ---------------------------------------------------------------------------

bool pushNote(Sink *sink, EventKind kind, uint32_t time, int32_t noteId, int16_t channel,
              int16_t key, double velocity, uint32_t flags)
{
  const char *name = kind == EventKind::NoteOn
                         ? "on"
                         : (kind == EventKind::NoteChoke ? "choke" : "off");
  bool ok = false;
  switch (kind)
  {
    case EventKind::NoteOn:
      ok = sink->noteOn(time, noteId, channel, key, velocity, flags);
      break;
    case EventKind::NoteOff:
      ok = sink->noteOff(time, noteId, channel, key, velocity, flags);
      break;
    case EventKind::NoteChoke:
      ok = sink->noteChoke(time, noteId, channel, key, velocity, flags);
      break;
    default:
      break;
  }
  bhlLog("push %s key=%d ch=%d vel=%.3f id=%d t=%u ok=%d", name, key, channel, velocity, noteId,
         time, ok);
  return ok;
}

// Returns false if the host would not take the whole gesture, in which case its idea of
// the value is stale and it needs to re-read.
bool pushParam(Sink *sink, uint32_t time, uint32_t paramId, double value)
{
  return sink->paramGesture(time, paramId, value);
}

// Sends a note-off, holding on to it if the host's queue is full.
void emitNoteOff(Bhl *rc, Sink *sink, EventKind kind, uint32_t time, int32_t noteId,
                 int16_t channel, int16_t key, double velocity)
{
  if (pushNote(sink, kind, time, noteId, channel, key, velocity, 0)) return;

  for (auto &pending : rc->pendingOffs)
  {
    if (pending.active) continue;
    pending = {true, kind, noteId, channel, key};
    return;
  }
}

// Retries anything the host refused earlier. Runs before the block's own events, so a
// stuck note is released at the first opportunity.
void drainPendingOffs(Bhl *rc, Sink *sink, uint32_t time)
{
  for (auto &pending : rc->pendingOffs)
  {
    if (!pending.active) continue;
    if (!pushNote(sink, pending.kind, time, pending.noteId, pending.channel, pending.key, 0.0, 0))
      return;  // Still full: leave the rest for the next block.
    pending.active = false;
  }
}

// Forwards a note event unchanged. Returns whether the host took it, since anything we
// remember about a forwarded note is only true if it was actually sent.
bool passThroughNote(Sink *sink, const Event &ev)
{
  bool ok = false;
  switch (ev.kind)
  {
    case EventKind::NoteOn:
      ok = sink->noteOn(ev.time, ev.noteId, ev.channel, ev.key, ev.velocity, ev.flags);
      break;
    case EventKind::NoteOff:
      ok = sink->noteOff(ev.time, ev.noteId, ev.channel, ev.key, ev.velocity, ev.flags);
      break;
    case EventKind::NoteChoke:
      ok = sink->noteChoke(ev.time, ev.noteId, ev.channel, ev.key, ev.velocity, ev.flags);
      break;
    default:
      break;
  }
  bhlLog("forward %s key=%d ch=%d vel=%.3f t=%u ok=%d",
         ev.kind == EventKind::NoteOn ? "on" : (ev.kind == EventKind::NoteChoke ? "choke" : "off"),
         ev.key, ev.channel, ev.velocity, ev.time, ok);
  return ok;
}

// Stores a parameter without telling the host a gesture happened. Used when a value
// arrives through a path that is not a user gesture (automation, saved state, the UI
// queue, which pushes its own gesture).
void sanitizeAndStore(Bhl *rc, const Event &ev)
{
  rc->params[ev.paramId].store(sanitizeParam(ev.paramId, ev.paramValue),
                               std::memory_order_relaxed);
}

// Asks the host to re-read every parameter, and to notice the project has changed.
// Main-thread call, so it goes through the host callback.
void requestValueRescan(Bhl *rc)
{
  if (rc->hostRequestRescan) rc->hostRequestRescan(rc->hostContext);
}

void drainGuiRequests(Bhl *rc, Sink *sink, uint32_t time)
{
  GuiState::PendingRequest request;
  while (rc->gui.popRequest(&request))
  {
    uint32_t id = kParamVoicing;
    switch (request.what)
    {
      case GuiState::Request::Voicing:
        id = kParamVoicing;
        break;
      case GuiState::Request::Inversion:
        id = kParamInversion;
        break;
      case GuiState::Request::ControlRoot:
        id = kParamControlRoot;
        break;
      case GuiState::Request::TriggerStart:
        id = kParamTriggerStart;
        break;
      case GuiState::Request::BorrowTop:
        id = kParamBorrowTop;
        break;
      case GuiState::Request::BorrowSecond:
        id = kParamBorrowSecond;
        break;
      case GuiState::Request::BorrowThird:
        id = kParamBorrowThird;
        break;
      case GuiState::Request::BorrowFourth:
        id = kParamBorrowFourth;
        break;
      case GuiState::Request::ContraryMotion:
        id = kParamContraryMotion;
        break;
      case GuiState::Request::VelBottom:
        id = kParamVelBottom;
        break;
      case GuiState::Request::VelSecond:
        id = kParamVelSecond;
        break;
      case GuiState::Request::VelThird:
        id = kParamVelThird;
        break;
      case GuiState::Request::VelTop:
        id = kParamVelTop;
        break;
      case GuiState::Request::VelContrary:
        id = kParamVelContrary;
        break;
    }

    const double value = sanitizeParam(id, request.value);
    rc->params[id].store(value, std::memory_order_relaxed);
    if (!pushParam(sink, time, id, value)) requestValueRescan(rc);
  }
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
int32_t acquireVoice(Bhl *rc, Sink *sink, uint32_t time, int16_t channel, int16_t key,
                     double velocity)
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
      if (!pushNote(sink, EventKind::NoteOn, time, noteId, channel, key, velocity, 0))
        return -1;  // Never sounded, so it is not ours to release.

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
void releaseVoice(Bhl *rc, Sink *sink, uint32_t time, int16_t channel, int16_t key,
                  double velocity, EventKind kind)
{
  VoicePoolEntry *v = findPooledVoice(rc, channel, key);
  if (!v) return;
  if (v->refs > 0) --v->refs;
  if (v->refs > 0) return;

  rc->gui.noteOff(key);
  if (v->noteId >= 0) emitNoteOff(rc, sink, kind, time, v->noteId, channel, key, velocity);
  v->active = false;
  v->refs = 0;
  v->noteId = -1;
  if (rc->voiceCount > 0) --rc->voiceCount;
}

// Emits note-offs for every voice of a held chord and frees the slot.
void releaseHeld(Bhl *rc, HeldChord *held, Sink *sink, uint32_t time, double velocity,
                 EventKind kind = EventKind::NoteOff)
{
  for (int i = 0; i < held->count; ++i)
  {
    rc->gui.chordOff(held->voices[i].key);
    releaseVoice(rc, sink, time, held->channel, held->voices[i].key, velocity, kind);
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
void forwardNoteOn(Bhl *rc, Sink *sink, const Event &ev)
{
  if (ev.channel >= 0 && ev.key >= 0 && ev.key <= 127)
  {
    VoicePoolEntry *v = findPooledVoice(rc, ev.channel & 0xf, ev.key);
    if (v && v->refs < 127) ++v->refs;
  }
  if (passThroughNote(sink, ev)) markForwarded(rc, ev.channel, ev.key);
}

// Releases every chord matching (channel, key). Handles the wildcard channel and the
// (illegal but survivable) case of duplicate slots.
// Returns true if anything was actually released.
bool releaseAllMatching(Bhl *rc, int16_t channel, int16_t key, Sink *sink, uint32_t time,
                        double velocity, EventKind kind = EventKind::NoteOff)
{
  bool released = false;
  while (HeldChord *h = findHeld(rc, channel, key))
  {
    releaseHeld(rc, h, sink, time, velocity, kind);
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
void handleControlKey(Bhl *rc, const Event &note, bool on)
{
  if (note.key < 0 || note.key > 127) return;

  const int ch = note.channel < 0 ? 0 : (note.channel & 0xf);
  if (on)
  {
    if (rc->controlHeld[ch][note.key] == 0) ++rc->controlHeldKeys;
    if (rc->controlHeld[ch][note.key] < 255) ++rc->controlHeld[ch][note.key];
    rc->gui.controlOn(note.key);
  }
  else
  {
    if (rc->controlHeld[ch][note.key] > 0)
    {
      --rc->controlHeld[ch][note.key];
      if (rc->controlHeld[ch][note.key] == 0) --rc->controlHeldKeys;
    }
    rc->gui.controlOff(note.key);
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
void revoiceHeldChord(Bhl *rc, HeldChord *held, const Event &note, Sink *sink,
                      const Chord &chord)
{
  // Snapshot the current voices before rewriting the list in place.
  const int oldCount = held->count;
  int16_t oldKeys[kHeldVoices] = {};
  int32_t oldNoteIds[kHeldVoices] = {};
  for (int i = 0; i < oldCount; ++i)
  {
    oldKeys[i] = held->voices[i].key;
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
    releaseVoice(rc, sink, note.time, held->channel, oldKeys[i], held->velocity,
                 EventKind::NoteOff);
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
      held->voices[count].noteId = oldNoteIds[carried];
    }
    else
    {
      held->voices[count].key = static_cast<int16_t>(chord.notes[j]);
      held->voices[count].noteId =
          acquireVoice(rc, sink, note.time, held->channel,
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
bool undoBorrow(Bhl *rc, const ScaleSelection &sel, const Event &note, Sink *sink)
{
  const BorrowSettings borrow = rc->borrowSettings();
  if (borrow.top == BorrowDir::None && borrow.second == BorrowDir::None &&
      borrow.third == BorrowDir::None && borrow.fourth == BorrowDir::None)
    return false;

  for (auto &h : rc->held)
  {
    if (!h.active || h.degree < 0) continue;
    if (note.channel >= 0 && h.channel != note.channel) continue;

    // A re-strike of the chord's own cancel key is a no-op rather than a new trigger.
    if (h.overrideKey == note.key) return true;
    if (h.overrideKey != -1) continue;
    // The session's single revert is spent; later cancel presses pass through.
    if (h.overrideUsed) continue;
    if (!isCancelledBorrowVoice(sel, h.degree, note.key % 12, borrow)) continue;

    // The cancel note sits below the chord's top, except the un-borrowed top when the
    // inverted top was borrowed from the previous chord, which sits above it.
    int classes[kStackedChordNotes];
    invertedChordClasses(sel, h.degree, kNoBorrow, h.inversion, classes);
    const bool aboveTop = h.topBorrowPrev &&
                          classes[kStackedChordNotes - 1] % 12 == note.key % 12;
    if (aboveTop ? note.key <= h.key : note.key >= h.key) continue;

    // Swap the borrowed voices back in place, with the pressed note sounding.
    const Chord chord = buildOverrideChord(sel, h.degree, h.key, note.key, h.voicing,
                                           h.inversion);
    revoiceHeldChord(rc, &h, note, sink, chord);
    h.overrideKey = note.key;
    h.overrideUsed = true;
    bhlLog("override chord key=%d degree=%d with key=%d", h.key, h.degree, note.key);
    return true;
  }

  return false;
}

// The counterpart of undoBorrow: the release of a cancel note ends the chord's
// un-borrowed form. A key release must not sound a new note, so the borrowed shape is
// re-claimed only where it is already sounding; the rest of it stays silent until the
// chord is re-triggered. Returns true when anything was restored.
bool restoreBorrowedForm(Bhl *rc, const Event &note, Sink *sink)
{
  const ScaleSelection sel = decodeSelection(rc->selection.load(std::memory_order_relaxed));
  const BorrowSettings borrow = rc->borrowSettings();

  bool restored = false;
  for (auto &h : rc->held)
  {
    if (!h.active || h.overrideKey != note.key) continue;
    if (note.channel >= 0 && h.channel != note.channel) continue;

    const Chord chord = buildDegreeChord(sel, h.degree, h.key, h.voicing, borrow);

    // Snapshot the current voices before rewriting the list in place.
    const int oldCount = h.count;
    int16_t oldKeys[kStackedChordNotes] = {};
    int32_t oldNoteIds[kStackedChordNotes] = {};
    for (int i = 0; i < oldCount; ++i)
    {
      oldKeys[i] = h.voices[i].key;
      oldNoteIds[i] = h.voices[i].noteId;
    }

    // The borrowed notes that are already sounding.
    int keep[kStackedChordNotes] = {};
    int keepCount = 0;
    for (int i = 0; i < chord.count; ++i)
      if (findPooledVoice(rc, h.channel, chord.notes[i])) keep[keepCount++] = chord.notes[i];

    // The un-borrowed notes the borrowed shape does not keep go quiet.
    for (int i = 0; i < oldCount; ++i)
    {
      bool kept = false;
      for (int k = 0; k < keepCount; ++k)
        if (keep[k] == oldKeys[i]) kept = true;
      if (kept) continue;
      rc->gui.chordOff(oldKeys[i]);
      releaseVoice(rc, sink, note.time, h.channel, oldKeys[i], h.velocity,
                   EventKind::NoteOff);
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
        h.voices[count].noteId = oldNoteIds[carried];
      }
      else
      {
        h.voices[count].key = static_cast<int16_t>(keep[k]);
        h.voices[count].noteId =
            acquireVoice(rc, sink, note.time, h.channel, static_cast<int16_t>(keep[k]),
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

void triggerChord(Bhl *rc, const Event &note, const Event &hdr, Sink *sink)
{
  // Re-triggering a key that is already sounding releases the previous chord first.
  releaseAllMatching(rc, note.channel, note.key, sink, note.time, 0.0);

  const ScaleSelection sel = decodeSelection(rc->selection.load(std::memory_order_relaxed));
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
    if (undoBorrow(rc, sel, note, sink)) return;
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
      if (note.channel >= 0 && h.channel != note.channel) continue;
      if (note.key < h.key)
      {
        forwardNoteOn(rc, sink, hdr);
        return;
      }
      if (h.topBorrowPrev)
      {
        forwardNoteOn(rc, sink, hdr);
        return;
      }
    }
  }

  int degree = -1;
  const Chord chord = buildBorrowedChord(sel, note.key, voicing, inversion, borrow, &degree);

  // A note outside the selected scale is passed through untouched.
  if (chord.count == 0)
  {
    forwardNoteOn(rc, sink, hdr);
    return;
  }

  HeldChord *held = allocHeld(rc);
  if (!held) return;  // Out of slots: better to drop the chord than to leak notes.

  const int16_t channel = note.channel < 0 ? 0 : note.channel;

  held->active = true;
  ++rc->heldCount;
  held->serial = 0;
  held->velocity = note.velocity;
  held->channel = channel;
  held->key = note.key;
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
    held->voices[i].noteId = -1;
    rc->gui.chordOn(chord.notes[i]);

    held->voices[i].noteId =
        acquireVoice(rc, sink, note.time, channel, static_cast<int16_t>(chord.notes[i]),
                     rc->scaleVelocity(kNoteVelocityParams[i], note.velocity));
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
    if (sessionKey >= 0 && note.key > sessionKey &&
        (note.channel < 0 || note.channel == rc->contraryChannel))
      extraNote = contraryNote(sel, sessionKey, rc->contraryBottom, note.key);

    if (extraNote >= 0)
    {
      held->voices[held->count].key = static_cast<int16_t>(extraNote);
      held->voices[held->count].noteId =
          acquireVoice(rc, sink, note.time, channel, static_cast<int16_t>(extraNote),
                       rc->scaleVelocity(kNoteVelocityParams[kStackedChordNotes],
                                         note.velocity));
      rc->gui.chordOn(extraNote);
      ++held->count;
    }

    if (rc->contraryKey < 0)
    {
      rc->contraryChannel = channel;
      rc->contraryKey = note.key;
      rc->contraryBottom = chord.notes[0];
    }

    // The session's chord releases after the new chord's claims are in place, so a
    // note both chords share stays sounding (the new chord still owns it) rather than
    // flicking off and on.
    if (extraNote >= 0)
    {
      if (HeldChord *session = findHeld(rc, rc->contraryChannel, sessionKey))
        releaseHeld(rc, session, sink, note.time, session->velocity);
    }
  }

  rc->gui.rootKey.store(note.key, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Event dispatch
// ---------------------------------------------------------------------------

void handleEvent(Bhl *rc, const Event &ev, Sink *sink)
{
  switch (ev.kind)
  {
    case EventKind::Param:
    {
      if (ev.paramId >= kNumParams) return;
      sanitizeAndStore(rc, ev);
      break;
    }

    case EventKind::NoteOn:
    {
      const Event &note = ev;

      // Borrow reverts fire only from the trigger zone; the check runs inside
      // triggerChord. Non-trigger presses never touch held borrowed chords.
      const Zone zone = zoneOf(rc, note.key);

      switch (zone)
      {
        case Zone::Control:
          handleControlKey(rc, note, true);  // Identifies the scale; never sounds.
          break;
        case Zone::Trigger:
          // With nothing held in the control zone no scale is in force, so the key
          // passes through untouched rather than sounding a latched scale's stack.
          if (rc->controlHeldKeys == 0)
          {
            forwardNoteOn(rc, sink, ev);
            break;
          }
          triggerChord(rc, note, ev, sink);
          break;
        case Zone::Below:
          // Forwarded untouched, and remembered if it went.
          forwardNoteOn(rc, sink, ev);
          break;
      }
      break;
    }

    case EventKind::NoteOff:
    case EventKind::NoteChoke:
    {
      const Event &note = ev;
      const EventKind outKind = ev.kind == EventKind::NoteChoke ? EventKind::NoteChoke
                                                                : EventKind::NoteOff;

      // Control-zone bookkeeping: a release updates the held set even for keys that own
      // no chord. (For trigger keys this is a no-op; a key's control count can only be
      // nonzero from a control press.)
      handleControlKey(rc, note, false);

      // Releasing the trigger key of a chord in its un-borrowed form does not kill
      // it: the cancel key, still pressed, takes over ownership, so the notes keep
      // sounding as long as that key is held.
      for (auto &h : rc->held)
      {
        if (!h.active || h.key != note.key) continue;
        if (note.channel >= 0 && h.channel != note.channel) continue;
        if (h.overrideKey == -1) continue;
        h.key = h.overrideKey;
        h.overrideKey = -1;
        rc->gui.rootKey.store(h.key, std::memory_order_relaxed);
      }

      // Releasing the contrary-motion session's trigger key ends the session. Checked
      // against the stored key, not the zones: the boundaries may have moved since the
      // key went down, and the session survives the contrary switch being flipped
      // (a release of a stale session key is harmless either way).
      if (rc->contraryKey == note.key &&
          (note.channel < 0 || note.channel == rc->contraryChannel))
        rc->clearContrarySession();

      // Release by what the key owns rather than by where the zones sit now: the
      // boundaries are parameters and may have moved since the key went down. Deciding
      // from the current zones instead is how a chord gets left ringing.
      if (releaseAllMatching(rc, note.channel, note.key, sink, ev.time, note.velocity,
                             outKind))
        break;

      // The released key may have been cancelling a held chord's borrowing; it goes
      // back to its borrowed form.
      if (restoreBorrowedForm(rc, note, sink))
        break;

      if (takeForwarded(rc, note.channel, note.key))
      {
        // The press sounded its own note, so its note-off goes through. The key may
        // also be a held chord's shared voice: drop the press's claim on it, and the
        // pool sends its off when it is last, if any.
        if (note.channel >= 0) releaseVoice(rc, sink, ev.time, note.channel & 0xf,
                                            note.key, note.velocity, outKind);
        passThroughNote(sink, ev);
        break;
      }

      // Nothing was sounded for this key -- a control press, or a note that arrived
      // before the plugin was listening. Either way there is nothing to release.
      break;
    }

    case EventKind::NoteExpression:
    {
      // Apply the expression to every voice the source key generated.
      HeldChord *held = findHeld(rc, ev.channel, ev.key);
      if (!held)
      {
        sink->noteExpression(ev.time, ev.noteId, ev.channel, ev.key, ev.expressionId,
                             ev.expressionValue);
        break;
      }
      for (int i = 0; i < held->count; ++i)
      {
        // A voice that joined a forwarded press never got its own note id, so there
        // is nothing of it to address.
        if (held->voices[i].noteId < 0) continue;
        sink->noteExpression(ev.time, held->voices[i].noteId, held->channel,
                             held->voices[i].key, ev.expressionId, ev.expressionValue);
      }
      break;
    }

    // Controllers, pitch bend, aftertouch and friends arrive as raw MIDI regardless of
    // the note dialect; they are channel-wide, so forward them untouched.
    case EventKind::RawMidi:
      sink->rawMidi(ev.time, ev.midi, ev.midiSize);
      break;

    case EventKind::Sysex:
    {
      // Never echo SysEx. bh-lab has no SysEx functionality, and Logic sends its
      // own host messages down the input -- including the host tuning table
      // ("Logic Tuning Data", F0 7E 7F 08 ...) at every plugin load; echoing it
      // back makes Logic re-apply it and shift note pitch (the 0.16.0 pitch
      // bug). Dropping it unconditionally avoids depending on the exact header,
      // which Logic is free to change.
      bhlLog("sysex dropped size=%u first=0x%02X", ev.midiSize,
             ev.midi ? ev.midi[0] : 0);
      break;
    }

    default:
      break;
  }
}

// ---------------------------------------------------------------------------
// The public API
// ---------------------------------------------------------------------------

namespace
{
void requestFlushHost(void *context)
{
  Bhl *rc = static_cast<Bhl *>(context);
  if (rc->hostRequestFlush) rc->hostRequestFlush(rc->hostContext);
}
}

Bhl *bhlCreate()
{
  auto *rc = new Bhl();
  for (int i = 0; i < kNumParams; ++i)
    rc->params[i].store(kParamDefs[i].def);
  rc->gui.requestFlush = requestFlushHost;
  rc->gui.requestFlushContext = rc;
  return rc;
}

void bhlDestroy(Bhl *rc)
{
  delete rc;
}

void bhlActivate(Bhl *rc, double sampleRate)
{
  rc->sampleRate = sampleRate > 0 ? sampleRate : 48000.0;
  bhlLog("activate rate=%.1f heldKeys=%d selection=%d", rc->sampleRate, rc->controlHeldKeys,
         rc->selection.load(std::memory_order_relaxed));
}

void bhlSetHostCallbacks(Bhl *rc, void (*requestFlush)(void *), void (*requestRescan)(void *),
                         void *context)
{
  rc->hostRequestFlush = requestFlush;
  rc->hostRequestRescan = requestRescan;
  rc->hostContext = context;
}

bool bhlProcess(Bhl *rc, Sink *sink, const Event *in, uint32_t count)
{
  drainPendingOffs(rc, sink, 0);
  drainGuiRequests(rc, sink, 0);

  for (uint32_t i = 0; i < count; ++i)
  {
    const Event &ev = in[i];
    if (ev.kind == EventKind::NoteOn || ev.kind == EventKind::NoteOff ||
        ev.kind == EventKind::NoteChoke)
      bhlLog("in %s key=%d ch=%d vel=%.3f t=%u",
             ev.kind == EventKind::NoteOn ? "on"
                                          : (ev.kind == EventKind::NoteChoke ? "choke" : "off"),
             ev.key, ev.channel, ev.velocity, ev.time);
    handleEvent(rc, ev, sink);
  }

  rc->publishToGui();
  return true;
}

bool bhlFlush(Bhl *rc, Sink *sink, const Event *in, uint32_t count)
{
  drainGuiRequests(rc, sink, 0);
  for (uint32_t i = 0; i < count; ++i)
  {
    if (in[i].kind != EventKind::Param) continue;
    if (in[i].paramId >= kNumParams) continue;
    sanitizeAndStore(rc, in[i]);
  }
  rc->publishToGui();
  return true;
}

void bhlReset(Bhl *rc)
{
  // The host is telling us the timeline jumped; it is responsible for silencing the
  // notes we emitted, so just forget them rather than tracking phantom voices.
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

double bhlParamValue(Bhl *rc, uint32_t id)
{
  if (id >= kNumParams) return 0.0;
  return rc->params[id].load(std::memory_order_relaxed);
}

void bhlSetParam(Bhl *rc, uint32_t id, double value)
{
  if (id >= kNumParams) return;
  rc->params[id].store(sanitizeParam(id, value), std::memory_order_relaxed);
}

void bhlPublishToGui(Bhl *rc)
{
  rc->publishToGui();
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

constexpr uint32_t kStateVersion = 5;

bool bhlSaveState(Bhl *rc, std::vector<uint8_t> *out)
{
  double blob[2 + kNumParams + 1];
  blob[0] = kStateVersion;
  blob[1] = kNumParams;
  for (int i = 0; i < kNumParams; ++i) blob[2 + i] = rc->params[i].load(std::memory_order_relaxed);
  blob[2 + kNumParams] = rc->selection.load(std::memory_order_relaxed);
  bhlLog("stateSave v=%u size=%zu params=[%.1f %.1f %.1f] sel=%d", kStateVersion,
         sizeof(blob), blob[2], blob[3], blob[4], (int)blob[5]);

  out->assign(reinterpret_cast<const uint8_t *>(blob),
              reinterpret_cast<const uint8_t *>(blob) + sizeof(blob));
  return true;
}

bool bhlLoadState(Bhl *rc, const uint8_t *data, size_t size)
{
  // Seeded with the values in force, so a stream that ends early leaves those parameters
  // as they are instead of collapsing them to their minimum.
  double blob[2 + kNumParams + 1];
  blob[0] = 0;
  blob[1] = 0;
  for (int i = 0; i < kNumParams; ++i) blob[2 + i] = rc->params[i].load(std::memory_order_relaxed);
  blob[2 + kNumParams] = rc->selection.load(std::memory_order_relaxed);

  if (size > sizeof(blob)) return false;
  if (data) std::memcpy(blob, data, size);

  // Refuse anything written by a different layout, or cut short: keeping the defaults is
  // recoverable, loading the wrong values into the wrong parameters is not.
  if (size != sizeof(blob)) return false;
  if (blob[0] != kStateVersion) return false;
  if (blob[1] != kNumParams) return false;

  for (int i = 0; i < kNumParams; ++i)
    rc->params[i].store(sanitizeParam(i, blob[2 + i]), std::memory_order_relaxed);
  const double sel = blob[2 + kNumParams];
  if (std::isfinite(sel) && sel >= 0 && sel < static_cast<double>(ScaleFamily::Count) * 12)
    rc->selection.store(static_cast<int>(std::round(sel)), std::memory_order_relaxed);
  bhlLog("stateLoad v=%d ok=1 params=[%.1f %.1f %.1f] sel=%d", (int)blob[0], blob[2], blob[3],
         blob[4], (int)rc->selection.load(std::memory_order_relaxed));
  return true;
}

GuiState *bhlGuiState(Bhl *rc)
{
  return &rc->gui;
}

}  // namespace bhl
