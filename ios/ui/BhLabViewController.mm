// The AUv3 UI host object: a subclass of the public AUViewController (CoreAudioKit).
#import "BhLabViewController.h"

#import <CoreAudioKit/CoreAudioKit.h>

#include "bhl_core.h"

// TODO: wire the AU's GuiState down to the view. The AU object is reachable from
// the extension's principal class (BhLabAUv3 exposes bhlGuiState through a small
// accessor once added); hand the bhl::GuiState* to the plugin view and start the
// 30 Hz refresh (CADisplayLink), forwarding touches to the same request() calls
// the Cocoa view makes.
@interface BhLabViewController ()
@end

@implementation BhLabViewController

- (instancetype)init
{
  self = [super init];
  if (self)
  {
    _pluginView = [[UIView alloc] initWithFrame:CGRectZero];
    [self.view addSubview:_pluginView];
    // TODO: placeholder view until the UIKit port of bhl_gui.mm lands.
  }
  return self;
}

@end
