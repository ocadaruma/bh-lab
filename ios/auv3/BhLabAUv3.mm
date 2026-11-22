// BhLabAUv3: the AUv3 front-end for iPad, on the public AUAudioUnit base class.
//
// (Not the old AUv3MIDIProcessor class -- those base classes are private to
// Apple's own hosts. The public way to ship an AUv3 is an AUAudioUnit subclass
// in an .appex, the shape of Apple's "Creating custom audio effects" sample.)
//
// It is a pure MIDI processor (aumi): the host feeds UMP MIDI in through the
// render event list, the shared core (bhl_core.h) rewrites it into the selected
// stacked chords, and the MIDI output is pulled by the host through
// MIDIOutputEventListBlock. Audio buses exist only to satisfy the host and are
// passed straight through (same policy as the CLAP adapter).
#import "BhLabAUv3.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMIDI/CoreMIDI.h>

#include <algorithm>
#include <cstring>

#include "bhl_core.h"
#include "BhLabViewController.h"

using namespace bhl;

namespace
{

// One queued MIDI output event: the time within the block, and the neutral event.
struct MidiOutEvent
{
  AUEventSampleTime time;
  Event ev;
};

// The core pushes here from the render block; the host pulls from here through
// MIDIOutputEventListBlock. Both run on the host's render thread, so no locking.
class MidiOutQueue
{
public:
  static constexpr int kCapacity = 256;

  bool push(MidiOutEvent e)
  {
    if (write_ - read_ >= kCapacity) return false;
    slots_[write_ % kCapacity] = e;
    ++write_;
    return true;
  }
  bool pop(MidiOutEvent *out)
  {
    if (read_ == write_) return false;
    *out = slots_[read_ % kCapacity];
    ++read_;
    return true;
  }
  void clear()
  {
    write_ = read_ = 0;
  }

private:
  MidiOutEvent slots_[kCapacity] = {};
  uint32_t write_ = 0;
  uint32_t read_ = 0;
};

// The core's sink: queue the output events for the host to pull.
struct MidiOutSink : Sink
{
  MidiOutQueue *queue;

  explicit MidiOutSink(MidiOutQueue *q) : queue(q) {}

  bool noteOn(uint32_t time, int32_t noteId, int16_t channel, int16_t key, double velocity,
              uint32_t flags) override
  {
    (void)noteId; (void)flags;
    Event e;
    e.kind = EventKind::NoteOn;
    e.time = time;
    e.channel = channel;
    e.key = key;
    e.velocity = velocity;
    return queue->push({(AUEventSampleTime)time, e});
  }
  bool noteOff(uint32_t time, int32_t noteId, int16_t channel, int16_t key, double velocity,
               uint32_t flags) override
  {
    (void)noteId; (void)flags;
    Event e;
    e.kind = EventKind::NoteOff;
    e.time = time;
    e.channel = channel;
    e.key = key;
    e.velocity = velocity;
    return queue->push({(AUEventSampleTime)time, e});
  }
  bool noteChoke(uint32_t time, int32_t noteId, int16_t channel, int16_t key, double velocity,
                 uint32_t flags) override
  {
    (void)noteId; (void)flags;
    Event e;
    e.kind = EventKind::NoteChoke;
    e.time = time;
    e.channel = channel;
    e.key = key;
    e.velocity = velocity;
    return queue->push({(AUEventSampleTime)time, e});
  }
  // TODO(params): a gesture is a host-visible parameter change; on AUv3 that means
  // setting the host's parameter object for the id (main thread). Until wired, the
  // core keeps the value and asks for a rescan.
  bool paramGesture(uint32_t time, uint32_t paramId, double value) override
  {
    (void)time; (void)paramId; (void)value;
    return false;
  }
  // TODO: CLAP expression ids -> UMP pressure packets.
  bool noteExpression(uint32_t time, int32_t noteId, int16_t channel, int16_t key,
                      int32_t expressionId, double value) override
  {
    (void)time; (void)noteId; (void)channel; (void)key; (void)expressionId; (void)value;
    return false;
  }
  // Raw MIDI pass-through is queued before the core runs (see the render block), so
  // this is never called.
  bool rawMidi(uint32_t time, const uint8_t *data, uint32_t size) override
  {
    (void)time; (void)data; (void)size;
    return false;
  }
};

// Fill one UMP note packet (2 words) into the host's output list slot.
void fillNotePacket(MIDIEventPacket *packet, uint8_t packetType, uint8_t channel, uint8_t key,
                    uint8_t velocity)
{
  packet->timeStamp = 0;
  packet->wordCount = 2;
  packet->words[0] = (uint32_t)(packetType << 28) | ((uint32_t)channel << 14);
  packet->words[1] = ((uint32_t)key << 24) | ((uint32_t)velocity << 8);
}

}  // namespace

// ---------------------------------------------------------------------------
// Host callbacks the core reaches through.
// ---------------------------------------------------------------------------

static void hostRequestFlush(void *context)
{
  // Ask the host to run the plugin even when the transport is idle, so a GUI click
  // lands immediately instead of on the next block. TODO: confirm the right nudge on
  // the public API (scheduleParameterBlock with AUEventSampleTimeImmediate, once the
  // parameter tree exists); for now the host re-reads on its own schedule.
  (void)context;
}

static void hostRequestRescan(void *)
{
  // No-op: AUv3 hosts read parameter values from the plugin on demand, and the core
  // already mirrors every changed value into the GUI state.
}

@implementation BhLabAUv3
{
  Bhl *_core;
  MidiOutQueue _midiOut;
  AUAudioUnitBusArray *_inputBusses;
  AUAudioUnitBusArray *_outputBusses;
}

- (nullable instancetype)initWithComponentDescription:(AudioComponentDescription)description
                                              options:(AudioComponentInstantiationOptions)options
                                                error:(NSError **)outError
{
  self = [super initWithComponentDescription:description options:options error:outError];
  if (!self) return nil;

  _core = nullptr;
  _inputBusses = nil;
  _outputBusses = nil;

  _core = bhlCreate();
  bhlSetHostCallbacks(_core, hostRequestFlush, hostRequestRescan, (__bridge void *)(id)self);

  // Host output goes out as UMP too.
  self.hostMIDIProtocol = kMIDIProtocol_2_0;
  return self;
}

// UMP in and out: the render event list then carries MIDIEventLists instead of
// legacy 3-byte MIDI.
- (MIDIProtocolID)AudioUnitMIDIProtocol
{
  return kMIDIProtocol_2_0;
}

- (void)dealloc
{
  if (_core) bhlDestroy(_core);
}

// ---------------------------------------------------------------------------
// Busses: one stereo in, one stereo out. A MIDI processor still presents the audio
// pair (see the audio-ports comment in the CLAP adapter); whatever arrives is copied
// straight through in the render block.
// ---------------------------------------------------------------------------

- (AUAudioUnitBusArray *)inputBusses
{
  if (!_inputBusses)
  {
    NSError *error = nil;
    AUAudioUnitBus *bus = [[AUAudioUnitBus alloc]
        initWithFormat:[[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000.0 channels:2]
                 error:&error];
    if (!bus) return nil;
    bus.name = @"In";
    _inputBusses = [[AUAudioUnitBusArray alloc] initWithAudioUnit:self
                                                          busType:AUAudioUnitBusTypeInput
                                                           busses:@[bus]];
  }
  return _inputBusses;
}

- (AUAudioUnitBusArray *)outputBusses
{
  if (!_outputBusses)
  {
    NSError *error = nil;
    AUAudioUnitBus *bus = [[AUAudioUnitBus alloc]
        initWithFormat:[[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000.0 channels:2]
                 error:&error];
    if (!bus) return nil;
    bus.name = @"Out";
    _outputBusses = [[AUAudioUnitBusArray alloc] initWithAudioUnit:self
                                                           busType:AUAudioUnitBusTypeOutput
                                                            busses:@[bus]];
  }
  return _outputBusses;
}

// ---------------------------------------------------------------------------
// Parameters: the public API is an AUParameterTree; the two implementor hooks bind
// the tree's values to the core. TODO: build the tree's nodes (one AUParameter per
// kParamDefs entry) with:
//   tree.implementorValueObserver = ^(AUParameter *p, AUValue v) {
//     bhlSetParam(_core, addressIndex(p.address), v); };
//   tree.implementorValueProvider = ^AUValue(AUParameter *p) {
//     return bhlParamValue(_core, addressIndex(p.address)); };
// Until then the host shows the default (empty) tree.
// ---------------------------------------------------------------------------

- (AUParameterTree *)parameterTree
{
  (void)kNumParams;
  return [super parameterTree];
}

// ---------------------------------------------------------------------------
// Rendering: the heart of the plugin.
// ---------------------------------------------------------------------------

- (BOOL)allocateRenderResourcesAndReturnError:(NSError **)outError
{
  BOOL ok = [super allocateRenderResourcesAndReturnError:outError];
  if (!ok) return NO;

  _midiOut.clear();
  if (self.outputBusses.count > 0)
    bhlActivate(_core, self.outputBusses[0].format.sampleRate);

  // The host pulls generated MIDI from us through this block: one UMP packet per
  // call, until it returns non-noErr.
  __weak BhLabAUv3 *weakSelf = self;
  self.MIDIOutputEventListBlock = ^OSStatus(AUEventSampleTime eventSampleTime, uint8_t cable,
                                            const MIDIEventList *eventList) {
    (void)cable;
    BhLabAUv3 *au = weakSelf;
    if (!au) return -1;

    MidiOutEvent e;
    if (!au->_midiOut.pop(&e)) return -1;  // nothing queued: the host stops pulling

    MIDIEventPacket *out = &const_cast<MIDIEventList *>(eventList)->packet[0];
    switch (e.ev.kind)
    {
      case EventKind::NoteOn:
        fillNotePacket(out, 0x9, (uint8_t)(e.ev.channel & 0x1f), (uint8_t)(e.ev.key & 0x7f),
                       (uint8_t)(e.ev.velocity * 127.0 + 0.5));
        break;
      case EventKind::NoteOff:
        fillNotePacket(out, 0x8, (uint8_t)(e.ev.channel & 0x1f), (uint8_t)(e.ev.key & 0x7f), 0);
        break;
      case EventKind::NoteChoke:
        fillNotePacket(out, 0x3, (uint8_t)(e.ev.channel & 0x1f), (uint8_t)(e.ev.key & 0x7f), 0);
        break;
      default:
        // Pass-through raw MIDI: hand the bytes straight back as one packet.
        out->timeStamp = (MIDITimeStamp)e.time;
        out->wordCount = (e.ev.midiSize + 3) / 4;
        std::memcpy(out->words, e.ev.midi, e.ev.midiSize);
        break;
    }
    (void)eventSampleTime;
    return noErr;
  };
  self.MIDIOutputBufferSizeHint =
      MidiOutQueue::kCapacity * (NSInteger)(2 * sizeof(uint32_t));  // one note packet
  return YES;
}

- (void)deallocateRenderResources
{
  self.MIDIOutputEventListBlock = nil;
  _midiOut.clear();
  [super deallocateRenderResources];
}

- (void)reset
{
  [super reset];
  _midiOut.clear();
  if (_core) bhlReset(_core);
}

- (AUInternalRenderBlock)internalRenderBlock
{
  __weak BhLabAUv3 *weakSelf = self;
  AUInternalRenderBlock block = ^AUAudioUnitStatus(AudioUnitRenderActionFlags *actionFlags,
                            const AudioTimeStamp *timestamp, AUAudioFrameCount frameCount,
                            NSInteger outputBusNumber, AudioBufferList *outputData,
                            const AURenderEvent *realtimeEventListHead,
                            AURenderPullInputBlock pullInputBlock) {
    BhLabAUv3 *au = weakSelf;
    if (!au || !au->_core) return noErr;

    // 1. Convert the render events into the core's neutral form. Parameter events
    //    store without a gesture (like the CLAP adapter's PARAM_VALUE path); UMP note
    //    packets become note events; everything else (controllers, bend, pressure)
    //    is queued straight back for the host's MIDI pull, and SysEx is never echoed
    //    (same policy as the CLAP adapter).
    std::vector<Event> events;
    const AURenderEvent *ev = realtimeEventListHead;
    while (ev)
    {
      switch (ev->head.eventType)
      {
        case AURenderEventParameter:
        {
          Event e;
          e.kind = EventKind::Param;
          e.time = (uint32_t)ev->parameter.eventSampleTime;
          e.paramId = (uint32_t)ev->parameter.parameterAddress;  // TODO: decode index
          e.paramValue = ev->parameter.value;
          events.push_back(e);
          break;
        }
        case AURenderEventMIDIEventList:
        {
          const MIDIEventList *list = &ev->MIDIEventsList.eventList;
          const MIDIEventPacket *packet = &list->packet[0];
          for (uint32_t i = 0; i < list->numPackets; ++i)
          {
            const uint32_t words = packet->wordCount;
            const uint8_t type = (uint8_t)(packet->words[0] >> 28);
            if (words >= 2 && (type == 0x8 || type == 0x9 || type == 0x3))
            {
              Event e;
              e.time = (uint32_t)ev->MIDIEventsList.eventSampleTime;
              e.channel = (int16_t)((packet->words[0] >> 14) & 0x1f);
              e.key = (int16_t)((packet->words[1] >> 24) & 0x7f);
              if (type == 0x9)
              {
                e.kind = EventKind::NoteOn;
                e.velocity = ((packet->words[1] >> 8) & 0x7f) / 127.0;
              }
              else if (type == 0x8)
                e.kind = EventKind::NoteOff;
              else
                e.kind = EventKind::NoteChoke;
              events.push_back(e);
            }
            else
            {
              // Pass through: queue the packet for the host's MIDI pull, unchanged.
              MidiOutEvent pass;
              pass.time = ev->MIDIEventsList.eventSampleTime;
              pass.ev.kind = EventKind::RawMidi;
              pass.ev.midi = (const uint8_t *)packet->words;
              pass.ev.midiSize = words * sizeof(uint32_t);
              au->_midiOut.push(pass);
            }
            packet = MIDIEventPacketNext(packet);
          }
          break;
        }
        case AURenderEventMIDI:
        {
          // Legacy 3-byte MIDI (hosts that did not negotiate UMP): pass through.
          MidiOutEvent pass;
          pass.time = ev->MIDI.eventSampleTime;
          pass.ev.kind = EventKind::RawMidi;
          pass.ev.midi = ev->MIDI.data;
          pass.ev.midiSize = ev->MIDI.length;
          au->_midiOut.push(pass);
          break;
        }
        default:
          break;  // SysEx and friends: dropped on purpose.
      }
      ev = ev->head.next;
    }

    // 2. Run the core; it pushes generated notes into the pull queue.
    MidiOutSink sink{&au->_midiOut};
    bhlProcess(au->_core, &sink, events.data(), (uint32_t)events.size());

    // 3. Audio straight through.
    if (pullInputBlock && outputData)
    {
      AudioBufferList input = {};
      if (pullInputBlock(actionFlags, timestamp, frameCount, 0, &input) == noErr)
      {
        const uint32_t n = std::min(outputData->mNumberBuffers, input.mNumberBuffers);
        for (uint32_t i = 0; i < n; ++i)
        {
          // Same format both sides: copy the input buffer's whole span.
          const size_t bytes = input.mBuffers[i].mDataByteSize;
          if (outputData->mBuffers[i].mData && input.mBuffers[i].mData && bytes > 0)
            std::memcpy(outputData->mBuffers[i].mData, input.mBuffers[i].mData, bytes);
        }
      }
    }
    return noErr;
  };
  return block;
}

// ---------------------------------------------------------------------------
// UI: hosts instantiate the extension's view controller; the core's GuiState is
// wired down in BhLabViewController.
// ---------------------------------------------------------------------------

@end
