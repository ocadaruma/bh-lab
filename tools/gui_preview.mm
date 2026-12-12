// Renders the plugin view to a PNG without a host, so the UI can be eyeballed (and
// diffed) without opening Logic.
//
// Usage: gui-preview <out.png>
//        [idle|playing|custom|recording|channels|channelmenu]
//
// "channels" shows the voices panel with a channel under the pointer; "channelmenu"
// shows its dropdown open with one of its items under the pointer.

#import <Cocoa/Cocoa.h>

#include <initializer_list>

#include "bhl_gui.h"
#include "chord_engine.h"

int main(int argc, const char **argv)
{
  @autoreleasepool
  {
    if (argc < 2)
    {
      printf("usage: gui-preview <out.png> [idle|playing|custom|recording|channels|channelmenu]\n");
      return 2;
    }
    NSApplicationLoad();

    bhl::GuiState state;
    // The plugin publishes these from its parameters; the preview seeds them by hand.
    state.controlRoot.store(57);  // A2, matching the held notes below
    state.triggerStart.store(60);
    state.voicing.store(0);
    state.selection.store(static_cast<int>(bhl::ScaleFamily::Minor6) * 12 + 9);  // A minor 6th

    const char *mode = argc < 3 ? "playing" : argv[2];

    if (strcmp(mode, "custom") == 0 || strcmp(mode, "recording") == 0)
    {
      // Custom mode: a recorded scale (C D E F G G# B, a Lydian-ish scale) with
      // held control notes to keep the scale in force.
      const uint16_t mask = (1u << 0) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) |
                            (1u << 7) | (1u << 8) | (1u << 11);  // C D D# E F G G# B
      state.customMode.store(1);
      state.customMask.store(mask);
      if (strcmp(mode, "recording") == 0)
      {
        state.recording.store(1);
        state.recordMask.store((1u << 0) | (1u << 4) | (1u << 5) | (1u << 7));  // 4/8
      }
      for (int k : {57, 60, 64, 66}) state.controlOn(k);
    }

    // A m6 with C4 on top: E3 F#3 A3 C4, and the control notes that identified the
    // scale held down.
    if (strcmp(mode, "idle") != 0 && strcmp(mode, "custom") != 0 && strcmp(mode, "recording") != 0)
    {
      const bhl::ScaleSelection sel{bhl::ScaleFamily::Minor6, 9};
      const bhl::Chord chord = bhl::buildStackedChord(sel, 72, bhl::VoicingType::Close);
      for (int i = 0; i < chord.count; ++i)
      {
        state.chordOn(chord.notes[i]);
        state.noteOn(chord.notes[i]);
      }
      state.rootKey.store(72);
      // The notes that identified the scale, held down.
      for (int k : {57, 60, 64, 66}) state.controlOn(k);
    }

    // The two channel previews: a mixed set of output channels, and the same with the
    // top voice's dropdown open.
    if (strcmp(mode, "channels") == 0 || strcmp(mode, "channelmenu") == 0)
    {
      state.chanBottom.store(2);
      state.chanSecond.store(3);
      state.chanTop.store(5);
    }

    NSView *view = (NSView *)bhl::guiCreate(&state);
    if (strcmp(mode, "channelmenu") == 0)
    {
      // The dropdown open with the pointer over one of its items.
      bhl::guiSetOpenChannelMenu(view, 3);
      bhl::guiSetHover(view, -1, 6);
    }
    else if (strcmp(mode, "channels") == 0)
    {
      // Closed, with the pointer over the top voice's cell.
      bhl::guiSetHover(view, 3, -1);
    }
    NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:[view bounds]];
    [view cacheDisplayInRect:[view bounds] toBitmapImageRep:rep];

    NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    NSString *path = [NSString stringWithUTF8String:argv[1]];
    if (![png writeToFile:path atomically:YES])
    {
      printf("failed to write %s\n", path.UTF8String);
      return 1;
    }
    printf("wrote %s (%.0fx%.0f)\n", path.UTF8String, [view bounds].size.width,
           [view bounds].size.height);

    bhl::guiDestroy(view);
  }
  return 0;
}
