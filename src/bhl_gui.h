// The plugin's view: the selected scale, the chord currently being generated, and the
// control octave with its held notes and the selected scale's notes drawn on it.
//
// The Cocoa implementation lives in bhl_gui.mm; everything here is plain C++ so the
// plugin core stays portable.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>

namespace bhl
{

// Written by the audio thread, read by the UI timer. Plain atomics: the UI only ever
// needs a recent snapshot, never a consistent one, so no locking is involved.
struct GuiState
{
  std::atomic<uint64_t> sounding[2] = {};  // Bitmask of notes the plugin is sounding.
  std::atomic<uint64_t> chord[2] = {};     // The whole chord currently held.
  std::atomic<int> rootKey = {-1};         // Trigger key of the most recent chord.
  std::atomic<int> selection = {0};        // ScaleSelection: family * 12 + key pitch class.
  std::atomic<uint64_t> heldControl[2] = {};  // Control-zone keys currently held.
  std::atomic<int> voicing = {0};
  std::atomic<int> inversion = {0};
  std::atomic<int> borrowTop = {0};
  std::atomic<int> borrowSecond = {0};
  std::atomic<int> borrowThird = {0};
  std::atomic<int> borrowFourth = {0};
  std::atomic<int> contraryMotion = {0};
  std::atomic<int> controlRoot = {48};
  std::atomic<int> triggerStart = {60};

  // Custom-scale state. The recorded scale is a 12-bit mask of the recorded pitch
  // classes (8 bits set exactly once 8 notes are recorded; 0 means nothing is
  // recorded or the previous scale was discarded). The name travels through the
  // plugin's state blob; it is mirrored here so the view can show it.
  std::atomic<int> customMode = {0};  // 0 = auto (held notes identify the scale), 1 = custom
  std::atomic<int> recording = {0};
  std::atomic<uint16_t> recordMask = {0};   // distinct pitch classes collected while recording
  std::atomic<uint16_t> customMask = {0};
  // The name, double-buffered so a reader and a writer never touch the same buffer:
  // the writer fills the back buffer, then flips `customNameIndex`; readers copy
  // from whichever buffer the index points at. A torn (old len, new index) pair is
  // harmless: the copy is NUL-terminated by the writer.
  char customNameBuf[2][33] = {};
  std::atomic<uint8_t> customNameIndex = {0};
  std::atomic<uint32_t> customNameLen = {0};
  // The name field is being edited (the view sets this from the begin/end-editing
  // notifications); the view's key monitor reads it to decide whether to swallow
  // Escape/Tab/Return.
  std::atomic<int> nameFieldEditing = {0};
  // The note-velocity percentages (0..2) relative to the trigger note's velocity,
  // for the four chord notes (low to high) and the contrary note.
  std::atomic<double> velBottom = {1};
  std::atomic<double> velSecond = {1};
  std::atomic<double> velThird = {1};
  std::atomic<double> velTop = {1};
  std::atomic<double> velContrary = {1};

  // Clicks are handed to the audio thread, which turns them into real parameter changes
  // the host can record. A small queue rather than a single slot, so two quick clicks
  // cannot lose one. requestFlush asks the host to call the plugin even when the
  // transport is idle, so a click lands immediately instead of on the next note.
  enum class Request : int
  {
    Voicing,
    Inversion,
    ControlRoot,
    TriggerStart,
    BorrowTop,
    BorrowSecond,
    BorrowThird,
    BorrowFourth,
    ContraryMotion,
    VelBottom,
    VelSecond,
    VelThird,
    VelTop,
    VelContrary,
    ScaleMode,
    RecordStart,
    RecordCancel,
    Clear,
    Name
  };

  struct PendingRequest
  {
    Request what = Request::Voicing;
    double value = 0;
    char name[33] = {};  // Set for Request::Name; ignored otherwise.
  };

  static constexpr int kRequestCapacity = 64;
  PendingRequest requests[kRequestCapacity];
  std::atomic<uint32_t> requestWrite = {0};
  std::atomic<uint32_t> requestRead = {0};

  void (*requestFlush)(void *context) = nullptr;
  void *requestFlushContext = nullptr;

  void request(Request what, double value = 0.0)
  {
    const uint32_t write = requestWrite.load(std::memory_order_relaxed);
    const uint32_t read = requestRead.load(std::memory_order_acquire);

    // A full queue means the audio thread has not run for the length of sixty-four
    // interactions -- it is not processing at all. Drop the request rather than touching
    // a slot that has already been published.
    if (write - read >= static_cast<uint32_t>(kRequestCapacity)) return;

    requests[write % kRequestCapacity] = {what, value, {}};
    requestWrite.store(write + 1, std::memory_order_release);

    // Mirror it locally so the view updates on the click rather than a block later.
    switch (what)
    {
      case Request::ScaleMode:
        customMode.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::RecordStart:
        // Mirror the armed state and the light-housekeeping: the previous scale is
        // discarded as soon as a record starts. The mode itself is not mirrored here --
        // startRecording is a no-op in auto mode, and claiming Custom locally would
        // lie if this very request got dropped (full queue).
        recording.store(1, std::memory_order_relaxed);
        recordMask.store(0, std::memory_order_relaxed);
        customMask.store(0, std::memory_order_relaxed);
        break;
      case Request::RecordCancel:
        recording.store(0, std::memory_order_relaxed);
        recordMask.store(0, std::memory_order_relaxed);
        break;
      case Request::Clear:
        customMask.store(0, std::memory_order_relaxed);
        recording.store(0, std::memory_order_relaxed);
        recordMask.store(0, std::memory_order_relaxed);
        break;
      case Request::Name:
        // The view owns the field; the plugin echoes it back via publishToGui.
        break;
      case Request::Voicing:
        voicing.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::Inversion:
        inversion.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::BorrowTop:
        borrowTop.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::BorrowSecond:
        borrowSecond.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::BorrowThird:
        borrowThird.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::BorrowFourth:
        borrowFourth.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::ContraryMotion:
        contraryMotion.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::VelBottom:
        velBottom.store(value, std::memory_order_relaxed);
        break;
      case Request::VelSecond:
        velSecond.store(value, std::memory_order_relaxed);
        break;
      case Request::VelThird:
        velThird.store(value, std::memory_order_relaxed);
        break;
      case Request::VelTop:
        velTop.store(value, std::memory_order_relaxed);
        break;
      case Request::VelContrary:
        velContrary.store(value, std::memory_order_relaxed);
        break;
      case Request::ControlRoot:
        controlRoot.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
      case Request::TriggerStart:
        triggerStart.store(static_cast<int>(value), std::memory_order_relaxed);
        break;
    }

    if (requestFlush) requestFlush(requestFlushContext);
  }

  // The name payload: for Request::Name. The plugin stores it and echoes it back
  // via publishToGui.
  void request(Request what, const char *name)
  {
    if (!name) return;
    const uint32_t write = requestWrite.load(std::memory_order_relaxed);
    const uint32_t read = requestRead.load(std::memory_order_acquire);
    if (write - read >= static_cast<uint32_t>(kRequestCapacity)) return;
    PendingRequest pending = {what, 0.0, {}};
    const int n = static_cast<int>(strnlen(name, 32));
    // An empty name is a real request: it clears the stored name.
    memcpy(pending.name, name, n);
    requests[write % kRequestCapacity] = pending;
    requestWrite.store(write + 1, std::memory_order_release);
    if (requestFlush) requestFlush(requestFlushContext);
  }

  // Stores the name into the mirror (the plugin does this on Record/Clear/Name).
  void setCustomName(const char *name)
  {
    const int n = static_cast<int>(strnlen(name, 32));
    const int back = static_cast<int>(customNameIndex.load(std::memory_order_relaxed)) ^ 1;
    memcpy(customNameBuf[back], name, n);
    customNameBuf[back][n] = 0;
    customNameLen.store(n, std::memory_order_release);
    customNameIndex.store(static_cast<uint8_t>(back), std::memory_order_release);
  }

  // Copies the name out of the mirror (the plugin reads this on each publish).
  void customNameCopy(char *out, size_t cap) const
  {
    const uint32_t n = customNameLen.load(std::memory_order_acquire);
    const int index = customNameIndex.load(std::memory_order_acquire);
    const size_t copy = n < cap ? n : cap;
    memcpy(out, customNameBuf[index], copy);
    if (cap > 0) out[copy] = 0;
  }

  bool popRequest(PendingRequest *out)
  {
    const uint32_t read = requestRead.load(std::memory_order_relaxed);
    if (read == requestWrite.load(std::memory_order_acquire)) return false;
    *out = requests[read % kRequestCapacity];
    requestRead.store(read + 1, std::memory_order_relaxed);
    return true;
  }

  void noteOn(int key)
  {
    if (key < 0 || key > 127) return;
    sounding[key >> 6].fetch_or(1ull << (key & 63), std::memory_order_relaxed);
  }

  void noteOff(int key)
  {
    if (key < 0 || key > 127) return;
    sounding[key >> 6].fetch_and(~(1ull << (key & 63)), std::memory_order_relaxed);
  }

  void chordOn(int key)
  {
    if (key < 0 || key > 127) return;
    chord[key >> 6].fetch_or(1ull << (key & 63), std::memory_order_relaxed);
  }

  void chordOff(int key)
  {
    if (key < 0 || key > 127) return;
    chord[key >> 6].fetch_and(~(1ull << (key & 63)), std::memory_order_relaxed);
  }

  void controlOn(int key)
  {
    if (key < 0 || key > 127) return;
    heldControl[key >> 6].fetch_or(1ull << (key & 63), std::memory_order_relaxed);
  }

  void controlOff(int key)
  {
    if (key < 0 || key > 127) return;
    heldControl[key >> 6].fetch_and(~(1ull << (key & 63)), std::memory_order_relaxed);
  }

  bool isChordNote(int key) const
  {
    if (key < 0 || key > 127) return false;
    return (chord[key >> 6].load(std::memory_order_relaxed) >> (key & 63)) & 1ull;
  }

  bool isSounding(int key) const
  {
    if (key < 0 || key > 127) return false;
    return (sounding[key >> 6].load(std::memory_order_relaxed) >> (key & 63)) & 1ull;
  }

  bool isControlHeld(int key) const
  {
    if (key < 0 || key > 127) return false;
    return (heldControl[key >> 6].load(std::memory_order_relaxed) >> (key & 63)) & 1ull;
  }

  void allNotesOff()
  {
    sounding[0].store(0, std::memory_order_relaxed);
    sounding[1].store(0, std::memory_order_relaxed);
    chord[0].store(0, std::memory_order_relaxed);
    chord[1].store(0, std::memory_order_relaxed);
    heldControl[0].store(0, std::memory_order_relaxed);
    heldControl[1].store(0, std::memory_order_relaxed);
    rootKey.store(-1, std::memory_order_relaxed);
  }
};

// Test support: the rects of the selectable controls, so a test can click them without
// duplicating the layout arithmetic.
enum class StepperId
{
  ControlRoot,
  TriggerStart
};

struct ViewRect
{
  double x = 0, y = 0, w = 0, h = 0;
};

ViewRect guiStepperRect(StepperId stepper, double viewWidth);

// Test support: a voicing button of the single row, by its index (Close, Drop2,
// Drop3, Drop2&4).
ViewRect guiVoicingButtonRect(int index, double viewWidth);

// Test support: an inversion button of the single row, by its index (Root, 1st, 2nd,
// 3rd).
ViewRect guiInversionButtonRect(int index, double viewWidth);

// Test support: a borrow row button. Row 0 is the top voice, 1 the second, 2 the
// third, 3 the fourth (the bottom); the index is the borrow direction (None, Prev,
// Next).
ViewRect guiBorrowButtonRect(int row, int index, double viewWidth);

// Test support: the contrary motion toggle.
ViewRect guiContraryToggleRect(double viewWidth);

// Test support: a velocity fader's track, by its note index (0 bottom, 1 second,
// 2 third, 3 top, 4 contrary note); the display rows read TOP | 2ND | 3RD | 4TH |
// CONTRARY (labels count from the top, as in the Drop voicing names).
ViewRect guiVelStepperRect(int index, double viewWidth);

// Platform view lifecycle. The returned handle is an NSView* on macOS.
void *guiCreate(GuiState *state);
void guiDestroy(void *view);
void guiSetParent(void *view, void *parentNSView);
void guiShow(void *view);
void guiHide(void *view);
void guiPreferredSize(const GuiState *state, uint32_t *width, uint32_t *height);

}  // namespace bhl
