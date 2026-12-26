// The core's C interface as Objective-C objects, for Swift. Each object owns one
// handle of the core and frees it when the last reference to it is gone. Text is
// UTF-8 in NSData. Everything here blocks, so it is for background threads only.
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

/// What the core read in one photo. A few kilobytes, and independent of the core.
@interface MRScan : NSObject
/// The names and lines; the core's README lists the fields. Nil if memory ran out.
@property (nonatomic, readonly, nullable) NSData *json;
- (instancetype)init NS_UNAVAILABLE;
@end

/// One photo read in two steps: its largest lines first, then the rest. Both take
/// seconds and belong on one thread; only `stop` is for any thread.
@interface MRSteps : NSObject
/// Nil if the reading was stopped or failed.
- (nullable MRScan *)first;
/// Whether `first` left lines unread, so that its result is an early one.
- (BOOL)hasMore;
/// What all lines say together. Nil if the reading was stopped or failed.
- (nullable MRScan *)full;
/// Ends the reading after the few lines it is at. Finding the lines cannot be stopped.
- (void)stop;
- (instancetype)init NS_UNAVAILABLE;
@end

/// What to fetch next.
@interface MRRequest : NSObject
@property (nonatomic, readonly, copy) NSString *url;
/// For the whole request.
@property (nonatomic, readonly) NSInteger timeoutMillis;
/// To wait before it.
@property (nonatomic, readonly) NSInteger delayMillis;
- (instancetype)init NS_UNAVAILABLE;
@end

/// The labels for one scan. For one thread at a time.
@interface MRLookup : NSObject
/// Nil when nothing is left to ask.
- (nullable MRRequest *)next;
/// Any HTTP status, also 404 and 500.
- (void)answerWithStatus:(NSInteger)status body:(NSData *)body NS_SWIFT_NAME(answer(status:body:));
- (void)answerTimeout;
- (void)answerFailed;
/// Names and labels as v2's server sent them. A label still to come is "unreachable".
- (nullable NSData *)json;
- (instancetype)init NS_UNAVAILABLE;
@end

/// The models and lists. A few hundred megabytes while a photo is read.
@interface MRCore : NSObject
/// Loads the four models and three lists in `folder`, and fails if one is missing. Takes
/// a moment. The small model reads the largest lines. If they give a name, the faster
/// tiny model reads the rest.
- (nullable instancetype)initWithFolder:(NSString *)folder
                                  error:(NSError *_Nullable *_Nullable)error NS_DESIGNATED_INITIALIZER;
/// Opens a JPEG, PNG or WebP file to be read in two steps. This part is quick.
- (nullable MRSteps *)stepsForPhoto:(NSData *)file NS_SWIFT_NAME(steps(for:));
/// The same for upright pixels: red, green, blue and an unused byte each, row by row. They
/// are copied. Nil if there are too few.
- (nullable MRSteps *)stepsForPixels:(NSData *)pixels
                               width:(NSInteger)width
                              height:(NSInteger)height NS_SWIFT_NAME(steps(pixels:width:height:));
- (nullable MRLookup *)lookupForScan:(MRScan *)scan NS_SWIFT_NAME(lookup(for:));
/// The labels and names looked up so far, for `restoreLabels:` after the next start.
- (nullable NSData *)savedLabels;
/// NO if the text is damaged. Nothing is changed then.
- (BOOL)restoreLabels:(NSData *)saved NS_SWIFT_NAME(restore(_:));
- (instancetype)init NS_UNAVAILABLE;
@end

NS_ASSUME_NONNULL_END
