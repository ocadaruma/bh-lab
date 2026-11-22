// bh-lab's CLAP implementation: a thin adapter between the CLAP host and the
// format-agnostic core (bhl_core.{h,cpp}). It converts CLAP events to bhl::Event,
// pushes the core's output events back as CLAP events, and exposes the core's
// parameters, state, and GUI through the CLAP extensions. No plugin logic lives
// here.

#include <clap/clap.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

#include "bhl_core.h"
#include "bhl_entry.h"
#include "bhl_gui.h"

using namespace bhl;

namespace
{

// Pushes the core's output events back into the host's block.
struct ClapSink : Sink
{
  explicit ClapSink(const clap_output_events_t *o) : out(o) {}

  const clap_output_events_t *out;

  bool noteOn(uint32_t time, int32_t noteId, int16_t channel, int16_t key, double velocity,
              uint32_t flags) override
  {
    return pushNote(out, CLAP_EVENT_NOTE_ON, time, noteId, channel, key, velocity, flags);
  }
  bool noteOff(uint32_t time, int32_t noteId, int16_t channel, int16_t key, double velocity,
               uint32_t flags) override
  {
    return pushNote(out, CLAP_EVENT_NOTE_OFF, time, noteId, channel, key, velocity, flags);
  }
  bool noteChoke(uint32_t time, int32_t noteId, int16_t channel, int16_t key, double velocity,
                 uint32_t flags) override
  {
    return pushNote(out, CLAP_EVENT_NOTE_CHOKE, time, noteId, channel, key, velocity, flags);
  }

  // The core only pushes a parameter as a user gesture from the GUI request queue, so
  // the gesture begin/end pair goes with it.
  bool paramGesture(uint32_t time, uint32_t paramId, double value) override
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

  bool noteExpression(uint32_t time, int32_t noteId, int16_t channel, int16_t key,
                      int32_t expressionId, double value) override
  {
    clap_event_note_expression_t ev = {};
    ev.header.size = sizeof(ev);
    ev.header.time = time;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = CLAP_EVENT_NOTE_EXPRESSION;
    ev.expression_id = expressionId;
    ev.note_id = noteId;
    ev.port_index = 0;
    ev.channel = channel;
    ev.key = key;
    ev.value = value;
    return out->try_push(out, &ev.header);
  }

  bool rawMidi(uint32_t time, const uint8_t *data, uint32_t size) override
  {
    // CLAP MIDI1 raw events carry exactly 3 bytes, MIDI2 exactly 16.
    if (size == sizeof(clap_event_midi2_t::data))
    {
      clap_event_midi2_t ev = {};
      ev.header.size = sizeof(ev);
      ev.header.time = time;
      ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
      ev.header.type = CLAP_EVENT_MIDI2;
      std::memcpy(ev.data, data, size);
      return out->try_push(out, &ev.header);
    }

    clap_event_midi_t ev = {};
    ev.header.size = sizeof(ev);
    ev.header.time = time;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = CLAP_EVENT_MIDI;
    std::memcpy(ev.data, data, std::min<size_t>(size, sizeof(ev.data)));
    return out->try_push(out, &ev.header);
  }

  static bool pushNote(const clap_output_events_t *out, uint16_t type, uint32_t time,
                       int32_t noteId, int16_t channel, int16_t key, double velocity,
                       uint32_t flags)
  {
    clap_event_note_t ev = {};
    ev.header.size = sizeof(ev);
    ev.header.time = time;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = type;
    ev.header.flags = flags;
    ev.note_id = noteId;
    ev.port_index = 0;
    ev.channel = channel;
    ev.key = key;
    ev.velocity = velocity;
    return out->try_push(out, &ev.header);
  }
};

// One host event in its neutral form. The midi pointer reaches into the host's input
// block, which is valid for the duration of the process/flush call.
Event toEvent(const clap_event_header_t *hdr)
{
  Event ev;
  ev.time = hdr->time;
  ev.flags = hdr->flags;
  switch (hdr->type)
  {
    case CLAP_EVENT_NOTE_ON:
    case CLAP_EVENT_NOTE_OFF:
    case CLAP_EVENT_NOTE_CHOKE:
    {
      const auto *n = reinterpret_cast<const clap_event_note_t *>(hdr);
      ev.kind = hdr->type == CLAP_EVENT_NOTE_ON
                    ? EventKind::NoteOn
                    : (hdr->type == CLAP_EVENT_NOTE_CHOKE ? EventKind::NoteChoke
                                                          : EventKind::NoteOff);
      ev.noteId = n->note_id;
      ev.channel = n->channel;
      ev.key = n->key;
      ev.velocity = n->velocity;
      break;
    }
    case CLAP_EVENT_PARAM_VALUE:
    {
      const auto *p = reinterpret_cast<const clap_event_param_value_t *>(hdr);
      ev.kind = EventKind::Param;
      ev.paramId = p->param_id;
      ev.paramValue = p->value;
      break;
    }
    case CLAP_EVENT_NOTE_EXPRESSION:
    {
      const auto *e = reinterpret_cast<const clap_event_note_expression_t *>(hdr);
      ev.kind = EventKind::NoteExpression;
      ev.expressionId = e->expression_id;
      ev.noteId = e->note_id;
      ev.channel = e->channel;
      ev.key = e->key;
      ev.expressionValue = e->value;
      break;
    }
    case CLAP_EVENT_MIDI:
    {
      const auto *m = reinterpret_cast<const clap_event_midi_t *>(hdr);
      ev.kind = EventKind::RawMidi;
      ev.midi = m->data;
      ev.midiSize = sizeof(m->data);
      break;
    }
    case CLAP_EVENT_MIDI2:
    {
      const auto *m = reinterpret_cast<const clap_event_midi2_t *>(hdr);
      ev.kind = EventKind::RawMidi;
      ev.midi = reinterpret_cast<const uint8_t *>(m->data);
      ev.midiSize = sizeof(m->data);
      break;
    }
    case CLAP_EVENT_MIDI_SYSEX:
    {
      const auto *s = reinterpret_cast<const clap_event_midi_sysex_t *>(hdr);
      ev.kind = EventKind::Sysex;
      ev.midi = s->buffer;
      ev.midiSize = s->size;
      break;
    }
    default:
      ev.kind = EventKind::Param;  // Unconverted; dropped below by kind check.
      ev.paramId = kNumParams;
      break;
  }
  return ev;
}

// The adapter's half of the plugin: the CLAP surface plus the host callbacks the
// core reaches through.
struct ClapPlugin
{
  clap_plugin_t plugin = {};
  Bhl *core = nullptr;
  const clap_host_t *host = nullptr;
  const clap_host_params_t *hostParams = nullptr;
  const clap_host_state_t *hostState = nullptr;
  // A failed parameter push asked for a main-thread rescan; done here.
  std::atomic<bool> pendingRescan = {false};
  void *guiView = nullptr;

  void requestFlushHost()
  {
    if (hostParams && hostParams->request_flush) hostParams->request_flush(host);
  }
  void requestRescanHost()
  {
    pendingRescan.store(true, std::memory_order_relaxed);
    if (host && host->request_callback) host->request_callback(host);
  }
};

ClapPlugin *self(const clap_plugin_t *plugin)
{
  return static_cast<ClapPlugin *>(plugin->plugin_data);
}

void requestFlushTrampoline(void *context)
{
  static_cast<ClapPlugin *>(context)->requestFlushHost();
}
void requestRescanTrampoline(void *context)
{
  static_cast<ClapPlugin *>(context)->requestRescanHost();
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
  *out = bhlParamValue(self(plugin)->core, id);
  return true;
}

bool CLAP_ABI paramsValueToText(const clap_plugin_t *, clap_id id, double value, char *out,
                                uint32_t cap)
{
  return paramValueToText(id, value, out, cap);
}

bool CLAP_ABI paramsTextToValue(const clap_plugin_t *, clap_id id, const char *text, double *out)
{
  return paramTextToValue(id, text, out);
}

void CLAP_ABI paramsFlush(const clap_plugin_t *plugin, const clap_input_events_t *in,
                          const clap_output_events_t *out)
{
  std::vector<Event> events;
  const uint32_t count = in->size(in);
  for (uint32_t i = 0; i < count; ++i)
  {
    const clap_event_header_t *hdr = in->get(in, i);
    if (hdr->space_id != CLAP_CORE_EVENT_SPACE_ID || hdr->type != CLAP_EVENT_PARAM_VALUE)
      continue;
    events.push_back(toEvent(hdr));
  }

  ClapSink sink{out};
  bhlFlush(self(plugin)->core, &sink, events.data(), static_cast<uint32_t>(events.size()));
}

const clap_plugin_params_t kParamsExtension = {paramsCount,        paramsGetInfo,
                                               paramsGetValue,     paramsValueToText,
                                               paramsTextToValue,  paramsFlush};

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

bool CLAP_ABI stateSave(const clap_plugin_t *plugin, const clap_ostream_t *stream)
{
  std::vector<uint8_t> blob;
  if (!bhlSaveState(self(plugin)->core, &blob)) return false;

  const uint8_t *bytes = blob.data();
  uint64_t remaining = blob.size();
  while (remaining > 0)
  {
    const int64_t written = stream->write(stream, bytes, remaining);
    if (written <= 0) return false;
    bytes += written;
    remaining -= static_cast<uint64_t>(written);
  }
  return true;
}

bool CLAP_ABI stateLoad(const clap_plugin_t *plugin, const clap_istream_t *stream)
{
  // The core's layout: version, parameter count, the parameters, the selection.
  double blob[2 + kNumParams + 1] = {};
  auto *bytes = reinterpret_cast<uint8_t *>(blob);
  uint64_t remaining = sizeof(blob);
  while (remaining > 0)
  {
    const int64_t read = stream->read(stream, bytes, remaining);
    if (read < 0) return false;
    if (read == 0) break;  // Truncated; rejected below.
    bytes += read;
    remaining -= static_cast<uint64_t>(read);
  }
  if (remaining != 0) return false;

  return bhlLoadState(self(plugin)->core, reinterpret_cast<const uint8_t *>(blob),
                      sizeof(blob));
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
  ClapPlugin *rc = self(plugin);
  if (rc->guiView) return true;
  bhlPublishToGui(rc->core);
  rc->guiView = guiCreate(bhlGuiState(rc->core));
  return rc->guiView != nullptr;
}

void CLAP_ABI guiDestroyView(const clap_plugin_t *plugin)
{
  ClapPlugin *rc = self(plugin);
  guiDestroy(rc->guiView);
  rc->guiView = nullptr;
}

bool CLAP_ABI guiSetScaleFn(const clap_plugin_t *, double)
{
  return false;  // The AU host works in logical pixels; Cocoa handles the backing scale.
}

bool CLAP_ABI guiGetSizeFn(const clap_plugin_t *plugin, uint32_t *width, uint32_t *height)
{
  guiPreferredSize(bhlGuiState(self(plugin)->core), width, height);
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
  ClapPlugin *rc = self(plugin);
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
  ClapPlugin *rc = self(plugin);
  if (!rc->guiView) return false;
  guiShow(rc->guiView);
  return true;
}

bool CLAP_ABI guiHideFn(const clap_plugin_t *plugin)
{
  ClapPlugin *rc = self(plugin);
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

bool CLAP_ABI pluginInit(const clap_plugin_t *plugin)
{
  ClapPlugin *rc = self(plugin);
  rc->hostParams =
      static_cast<const clap_host_params_t *>(rc->host->get_extension(rc->host, CLAP_EXT_PARAMS));
  rc->hostState =
      static_cast<const clap_host_state_t *>(rc->host->get_extension(rc->host, CLAP_EXT_STATE));
  bhlSetHostCallbacks(rc->core, requestFlushTrampoline, requestRescanTrampoline, rc);
  return true;
}

void CLAP_ABI pluginDestroy(const clap_plugin_t *plugin)
{
  ClapPlugin *rc = self(plugin);
#if defined(__APPLE__)
  if (rc->guiView) guiDestroyView(plugin);
#endif
  bhlDestroy(rc->core);
  delete rc;
}

bool CLAP_ABI pluginActivate(const clap_plugin_t *plugin, double sampleRate, uint32_t, uint32_t)
{
  bhlActivate(self(plugin)->core, sampleRate);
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
  bhlReset(self(plugin)->core);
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

  ClapPlugin *rc = self(plugin);
  if (!process->in_events || !process->out_events) return CLAP_PROCESS_CONTINUE;

  std::vector<Event> events;
  const clap_input_events_t *in = process->in_events;
  const uint32_t count = in->size(in);
  events.reserve(count);
  for (uint32_t i = 0; i < count; ++i)
  {
    const clap_event_header_t *hdr = in->get(in, i);
    if (hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
    switch (hdr->type)
    {
      case CLAP_EVENT_NOTE_ON:
      case CLAP_EVENT_NOTE_OFF:
      case CLAP_EVENT_NOTE_CHOKE:
      case CLAP_EVENT_PARAM_VALUE:
      case CLAP_EVENT_NOTE_EXPRESSION:
      case CLAP_EVENT_MIDI:
      case CLAP_EVENT_MIDI2:
      case CLAP_EVENT_MIDI_SYSEX:
        events.push_back(toEvent(hdr));
        break;
      default:
        break;
    }
  }

  ClapSink sink{process->out_events};
  bhlProcess(rc->core, &sink, events.data(), static_cast<uint32_t>(events.size()));
  return CLAP_PROCESS_CONTINUE;
}

const void *CLAP_ABI pluginGetExtension(const clap_plugin_t *, const char *id)
{
  if (!strcmp(id, CLAP_EXT_PARAMS)) return &kParamsExtension;
  if (!strcmp(id, CLAP_EXT_NOTE_PORTS)) return &kNotePortsExtension;
  if (!strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kAudioPortsExtension;
  if (!strcmp(id, CLAP_EXT_STATE)) return &kStateExtension;
#if defined(__APPLE__)
  if (!strcmp(id, CLAP_EXT_GUI)) return &kGuiExtension;
#endif
  return nullptr;
}

void CLAP_ABI pluginOnMainThread(const clap_plugin_t *plugin)
{
  ClapPlugin *rc = self(plugin);
  if (!rc->pendingRescan.exchange(false, std::memory_order_relaxed)) return;

  // Both of these are main-thread only, which is why the audio thread asked for a
  // callback rather than making the calls itself.
  if (rc->hostParams && rc->hostParams->rescan)
    rc->hostParams->rescan(rc->host, CLAP_PARAM_RESCAN_VALUES);
  if (rc->hostState && rc->hostState->mark_dirty) rc->hostState->mark_dirty(rc->host);
}

const clap_plugin_t *createPlugin(const clap_host_t *host)
{
  auto *rc = new ClapPlugin();
  rc->host = host;
  rc->core = bhlCreate();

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
    return bhlGuiState(self(plugin)->core);
  }
}
