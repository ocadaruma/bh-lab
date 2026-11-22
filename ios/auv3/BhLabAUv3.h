#import <AudioToolbox/AudioToolbox.h>

NS_ASSUME_NONNULL_BEGIN

// The bh-lab Audio Unit for iPad: a MIDI processor (aumi) on the public
// AUAudioUnit base class. iOS hosts instantiate it from the .appex.
@interface BhLabAUv3 : AUAudioUnit
@end

NS_ASSUME_NONNULL_END
