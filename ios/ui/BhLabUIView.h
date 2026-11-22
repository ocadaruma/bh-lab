// UIKit port of src/bhl_gui.mm (NSView -> UIView).
//
// Porting notes:
//  - The layout helpers in bhl_gui.h (guiStepperRect, guiVoicingButtonRect,
//    ...) already return plain rects keyed on viewWidth, so the layout
//    arithmetic transfers unchanged.
//  - Drawing: NSView drawRect: -> -drawRect:, NSColor/NSBezierPath ->
//    UIColor/UIBezierPath. Text: NSAttributedString drawing is the same API.
//  - Timed refresh: NSTimer on the view -> CADisplayLink (or a 30 Hz timer).
//  - Mouse: mouseDown:/hit-test math -> touchesBegan: + the same rect checks.
//  - guiCreate/guiShow are replaced by the view controller owning the view;
//    GuiState comes from bhl_dev_gui_state(clap plugin) or, once the CLAP
//    host shim is done, a pointer handed down from BhLabAUv3.
#import <UIKit/UIKit.h>

#include "bhl_gui.h"

NS_ASSUME_NONNULL_BEGIN

@interface BhLabUIView : UIView
- (instancetype)initWithState:(bhl::GuiState *)state;
// Mirrors a parameter change arriving from the host so the display catches
// up between refresh ticks.
- (void)refreshParameter:(unsigned)id;
@end

NS_ASSUME_NONNULL_END
