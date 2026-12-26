#import "MedrecBridge.h"

#include <medrec/c_api.h>

#include <climits>
#include <cstring>
#include <string>

#if !__has_feature(objc_arc)
#error "Compile this file with ARC: it relies on ARC to free the core's handles."
#endif

/// Copies text that the core made, and frees it.
static NSData *taken(char *text) {
    if (!text) return nil;
    NSData *data = [NSData dataWithBytes:text length:std::strlen(text)];
    medrec_free(text);
    return data;
}

static NSError *failure(NSString *reason) {
    return [NSError errorWithDomain:@"medrec" code:1 userInfo:@{NSLocalizedDescriptionKey : reason}];
}

@interface MRScan ()
- (nullable instancetype)initTaking:(nullable medrec_scan *)scan NS_DESIGNATED_INITIALIZER;
@property (nonatomic, readonly) medrec_scan *handle;
@end

@interface MRSteps ()
- (nullable instancetype)initTaking:(nullable medrec_steps *)steps
                               core:(MRCore *)core NS_DESIGNATED_INITIALIZER;
@end

@interface MRRequest ()
- (instancetype)initWithURL:(NSString *)url
              timeoutMillis:(NSInteger)timeoutMillis
                delayMillis:(NSInteger)delayMillis NS_DESIGNATED_INITIALIZER;
@end

@interface MRLookup ()
- (nullable instancetype)initTaking:(nullable medrec_lookup *)lookup
                               core:(MRCore *)core NS_DESIGNATED_INITIALIZER;
@end

@implementation MRScan

- (nullable instancetype)initTaking:(nullable medrec_scan *)scan {
    self = [super init];
    if (!self || !scan) {
        medrec_scan_free(scan);
        return nil;
    }
    _handle = scan;
    _json = taken(medrec_scan_json(scan));
    return self;
}

- (void)dealloc {
    medrec_scan_free(_handle);
}

@end

@implementation MRSteps {
    medrec_steps *_steps;
    // The core must outlive its steps.
    MRCore *_core;
}

- (nullable instancetype)initTaking:(nullable medrec_steps *)steps core:(MRCore *)core {
    self = [super init];
    if (!self || !steps) {
        medrec_steps_free(steps);
        return nil;
    }
    _steps = steps;
    _core = core;
    return self;
}

- (nullable MRScan *)first {
    return [[MRScan alloc] initTaking:medrec_steps_first(_steps)];
}

- (BOOL)hasMore {
    return medrec_steps_more(_steps) == 1;
}

- (nullable MRScan *)full {
    return [[MRScan alloc] initTaking:medrec_steps_full(_steps)];
}

// Whoever calls this holds a reference, so the steps cannot be freed meanwhile.
- (void)stop {
    medrec_steps_stop(_steps);
}

// Runs before ARC lets go of _core.
- (void)dealloc {
    medrec_steps_free(_steps);
}

@end

@implementation MRRequest

- (instancetype)initWithURL:(NSString *)url
              timeoutMillis:(NSInteger)timeoutMillis
                delayMillis:(NSInteger)delayMillis {
    self = [super init];
    if (self) {
        _url = [url copy];
        _timeoutMillis = timeoutMillis;
        _delayMillis = delayMillis;
    }
    return self;
}

@end

@implementation MRLookup {
    medrec_lookup *_lookup;
    // The core must outlive its lookups.
    MRCore *_core;
}

- (nullable instancetype)initTaking:(nullable medrec_lookup *)lookup core:(MRCore *)core {
    self = [super init];
    if (!self || !lookup) {
        medrec_lookup_free(lookup);
        return nil;
    }
    _lookup = lookup;
    _core = core;
    return self;
}

- (nullable MRRequest *)next {
    medrec_request request;
    if (!medrec_lookup_next(_lookup, &request)) return nil;
    // The core's own text is only there until the answer.
    return [[MRRequest alloc] initWithURL:@(request.url)
                            timeoutMillis:request.timeout_ms
                              delayMillis:request.delay_ms];
}

- (void)answerWithStatus:(NSInteger)status body:(NSData *)body {
    medrec_lookup_answer(_lookup, MEDREC_RESPONSE, static_cast<int>(status), body.bytes, body.length);
}

- (void)answerTimeout {
    medrec_lookup_answer(_lookup, MEDREC_TIMEOUT, 0, nullptr, 0);
}

- (void)answerFailed {
    medrec_lookup_answer(_lookup, MEDREC_FAILED, 0, nullptr, 0);
}

- (nullable NSData *)json {
    return taken(medrec_lookup_json(_lookup));
}

- (void)dealloc {
    medrec_lookup_free(_lookup);
}

@end

@implementation MRCore {
    medrec_core *_core;
}

- (nullable instancetype)initWithFolder:(NSString *)folder error:(NSError *_Nullable *_Nullable)error {
    self = [super init];
    if (!self) return nil;
    // The six of medrec_files in its order, then the model for the smaller lines.
    NSArray<NSString *> *names = @[
        @"PP-OCRv6_det_small.onnx", @"ch_ppocr_mobile_v2.0_cls_mobile.onnx", @"PP-OCRv6_rec_small.onnx",
        @"ingredients.txt", @"ingredients_extra.txt", @"brands_nepal.csv", @"PP-OCRv6_rec_tiny.onnx"
    ];
    // The core reads the files only while it is made. Without the attribute, ARC could
    // let go of them after their last use here, which is before that.
    __attribute__((objc_precise_lifetime)) NSMutableArray<NSData *> *files = [NSMutableArray array];
    medrec_bytes parts[7] = {};
    for (NSUInteger i = 0; i < names.count; ++i) {
        NSString *path = [folder stringByAppendingPathComponent:names[i]];
        // Mapped, so that the models are not all copied into memory first.
        NSData *file = [NSData dataWithContentsOfFile:path options:NSDataReadingMappedIfSafe error:error];
        if (!file) return nil;
        // The core would take an empty last model for "none", and read all lines with the small one.
        if (file.length == 0) {
            if (error) *error = failure([names[i] stringByAppendingString:@" is empty"]);
            return nil;
        }
        [files addObject:file];
        parts[i] = {file.bytes, file.length};
    }
    medrec_files given = {parts[0], parts[1], parts[2], parts[3], parts[4], parts[5]};
    char *why = nullptr;
    // 0: ONNX Runtime chooses the number of threads, as on Android.
    _core = medrec_core_create_mixed(&given, &parts[6], 0, &why);
    if (_core) return self;
    if (error) {
        NSString *text = why ? @(why) : nil;
        *error = failure(text ?: @"no core");
    }
    medrec_free(why);
    return nil;
}

- (nullable MRSteps *)stepsForPhoto:(NSData *)file {
    // The core copies the picture, so the file may go afterwards.
    medrec_steps *steps = medrec_steps_encoded(_core, file.bytes, file.length, MEDREC_FIRST_LINES);
    return [[MRSteps alloc] initTaking:steps core:self];
}

- (nullable MRSteps *)stepsForPixels:(NSData *)pixels width:(NSInteger)width height:(NSInteger)height {
    if (width <= 0 || height <= 0 || width > INT_MAX / 4 || height > INT_MAX) return nil;
    size_t stride = static_cast<size_t>(width) * 4;
    if (pixels.length / stride < static_cast<size_t>(height)) return nil;
    // The core makes its own picture of them, so they may go afterwards.
    medrec_steps *steps = medrec_steps_pixels(_core, pixels.bytes, static_cast<int>(width), static_cast<int>(height),
                                              stride, MEDREC_RGBA, MEDREC_FIRST_LINES);
    return [[MRSteps alloc] initTaking:steps core:self];
}

- (nullable MRLookup *)lookupForScan:(MRScan *)scan {
    // A scan is for one thread at a time, and another try can begin while the last one ends.
    @synchronized(scan) {
        return [[MRLookup alloc] initTaking:medrec_lookup_start(_core, scan.handle) core:self];
    }
}

- (nullable NSData *)savedLabels {
    return taken(medrec_store_save(_core));
}

- (BOOL)restoreLabels:(NSData *)saved {
    // The core expects a zero byte at the end.
    std::string text(static_cast<const char *>(saved.bytes), saved.length);
    return medrec_store_load(_core, text.c_str()) == 1;
}

- (void)dealloc {
    medrec_core_close(_core);
}

@end
