// Placeholder view. TODO: port the drawing and hit-testing from
// src/bhl_gui.mm (see the notes in BhLabUIView.h).
#import "BhLabUIView.h"

@implementation BhLabUIView

- (instancetype)initWithState:(bhl::GuiState *)state
{
  (void)state;
  self = [super initWithFrame:(CGRect){0, 0, 480, 270}];
  return self;
}

- (void)drawRect:(CGRect)rect
{
  (void)rect;
  // TODO: port from bhl_gui.mm drawRect:.
  UIBezierPath *frame = [UIBezierPath bezierPathWithRoundedRect:self.bounds
                                                 cornerRadius:8.0];
  [[UIColor systemGray4Color] setFill];
  [frame fill];
}

- (void)refreshParameter:(unsigned)id { (void)id; }

@end
