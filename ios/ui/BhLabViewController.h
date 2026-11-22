#import <CoreAudioKit/AUViewController.h>

NS_ASSUME_NONNULL_BEGIN

// The view controller hosts display. BhLabAUv3's extension carries it; hosts
// instantiate it through the standard AUv3 view machinery.
@interface BhLabViewController : AUViewController
@property (nonatomic, strong) UIView *pluginView;
@end

NS_ASSUME_NONNULL_END
