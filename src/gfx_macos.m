#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <time.h>
#include <string.h>

#include "gfx_backend.h"

#define GFX_MACOS_MAX_STATES ((size_t)16)
#define GFX_MACOS_SLEEP_CHUNK_NS ((uint64_t)50000000)
#define GFX_MACOS_PUMP_MAX_EVENTS ((size_t)64)

@class GfxMacosView;
@class GfxMacosDelegate;

typedef struct GfxMacosState {
    bool used;
    bool closing;
    NinaGfxSession *session;
    NSWindow *window;
    GfxMacosView *view;
    GfxMacosDelegate *delegate;
    CGContextRef bitmap_context;
    CGColorSpaceRef color_space;
    NSImage *image;
    NinaGfxEvent events[SP_GFX_EVENT_CAP];
    size_t event_head;
    size_t event_count;
    NinaGfxEvent critical[2];
    size_t critical_count;
    bool overflow;
    NinaGfxRect destination;
    NinaGfxColor background;
} GfxMacosState;

static GfxMacosState g_macos_states[GFX_MACOS_MAX_STATES];
static pthread_mutex_t g_macos_lock = PTHREAD_MUTEX_INITIALIZER;

static void GFX_macos_lock(void)
{
    (void)pthread_mutex_lock(&g_macos_lock);
}

static void GFX_macos_unlock(void)
{
    (void)pthread_mutex_unlock(&g_macos_lock);
}

static GfxMacosState *GFX_macos_state(NinaGfxSession *session)
{
    if (session == NULL || session->backend != GFX_BACKEND_MACOS) {
        return NULL;
    }
    return (GfxMacosState *)session->backend_state;
}

static NinaGfxStatus GFX_macos_enqueue(GfxMacosState *state,
                                       const NinaGfxEvent *event)
{
    NinaGfxStatus status = NINA_GFX_OK;
    size_t tail;

    if (state == NULL || event == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    GFX_macos_lock();
    if (state->closing) {
        status = NINA_GFX_ERR_STATE;
        goto done;
    }
    if (state->event_count >= SP_GFX_EVENT_CAP) {
        state->overflow = true;
        if ((event->type == NINA_GFX_EVENT_QUIT ||
             event->type == NINA_GFX_EVENT_CLOSE) &&
            state->critical_count < 2) {
            state->critical[state->critical_count++] = *event;
        }
        status = NINA_GFX_ERR_LIMIT;
        goto done;
    }
    tail = (state->event_head + state->event_count) % SP_GFX_EVENT_CAP;
    state->events[tail] = *event;
    state->event_count++;

done:
    GFX_macos_unlock();
    return status;
}

static NinaGfxStatus GFX_macos_enqueue_key(GfxMacosState *state,
                                           uint32_t key, bool pressed)
{
    NinaGfxEvent event;

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_KEY;
    event.as.key.key = key;
    event.as.key.pressed = pressed;
    return GFX_macos_enqueue(state, &event);
}

static NinaGfxStatus GFX_macos_enqueue_text(GfxMacosState *state,
                                            const char *bytes, size_t length)
{
    NinaGfxEvent event;

    if (bytes == NULL || length > NINA_GFX_TEXT_MAX) {
        GFX_macos_lock();
        if (state != NULL) {
            state->overflow = true;
        }
        GFX_macos_unlock();
        return NINA_GFX_ERR_LIMIT;
    }
    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_TEXT;
    event.as.text.length = (uint32_t)length;
    if (length > 0) {
        memcpy(event.as.text.bytes, bytes, length);
    }
    return GFX_macos_enqueue(state, &event);
}

static NinaGfxStatus GFX_macos_enqueue_resize(GfxMacosState *state,
                                              uint32_t width, uint32_t height)
{
    NinaGfxEvent event;

    if (width == 0 || height == 0) {
        return NINA_GFX_ERR_INVALID;
    }
    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_RESIZE;
    event.as.resize.width = width;
    event.as.resize.height = height;
    return GFX_macos_enqueue(state, &event);
}

static uint32_t GFX_macos_key_code(NSEvent *event)
{
    NSString *characters = [event charactersIgnoringModifiers];
    unsigned short key_code = [event keyCode];
    unichar c = 0;

    /* Use the physical ANSI key code for the small native control set. */
    switch (key_code) {
    case 13:
        return 119; /* w */
    case 1:
        return 115; /* s */
    case 49:
        return 32;  /* space */
    case 35:
        return 112; /* p */
    case 12:
        return 113; /* q */
    default:
        break;
    }
    if ([characters length] > 0) {
        c = [characters characterAtIndex:0];
        if (c >= 'A' && c <= 'Z') {
            c = (unichar)(c + ('a' - 'A'));
        }
        if (c == 119 || c == 115 || c == 32 || c == 112 || c == 113) {
            return (uint32_t)c;
        }
    }
    /* The initial native profile exposes only the Pong control keys as
     * gameplay key events. Other characters may still arrive as text. */
    return 0;
}

static void GFX_macos_handle_key(GfxMacosState *state, NSEvent *event,
                                 bool pressed)
{
    uint32_t key;

    if (state == NULL || state->session == NULL || event == nil) {
        return;
    }
    key = GFX_macos_key_code(event);
    if (key != 0) {
        (void)GFX_macos_enqueue_key(state, key, pressed);
    }
    if (pressed && ! [event isARepeat] &&
        (state->session->config.flags & NINA_GFX_FLAG_TEXT_INPUT) != 0) {
        NSString *characters = [event characters];
        NSRange controls = [characters rangeOfCharacterFromSet:
                                  [NSCharacterSet controlCharacterSet]];

        if ([characters length] > 0 && controls.location == NSNotFound) {
            NSData *data = [characters dataUsingEncoding:NSUTF8StringEncoding];

            if (data != nil && [data length] > 0) {
                (void)GFX_macos_enqueue_text(
                    state, (const char *)[data bytes], [data length]);
            }
        }
    }
}

static void GFX_macos_appkit_pump(GfxMacosState *state)
{
    NSString *modes[3];
    size_t mode_index;
    size_t pumped = 0;

    if (state == NULL || state->closing || ! [NSThread isMainThread]) {
        return;
    }
    modes[0] = NSDefaultRunLoopMode;
    modes[1] = NSEventTrackingRunLoopMode;
    modes[2] = NSModalPanelRunLoopMode;
    for (mode_index = 0; mode_index < 3 && pumped < GFX_MACOS_PUMP_MAX_EVENTS;
         mode_index++) {
        while (pumped < GFX_MACOS_PUMP_MAX_EVENTS) {
            @autoreleasepool {
                NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                    untilDate:[NSDate distantPast]
                                                       inMode:modes[mode_index]
                                                      dequeue:YES];
                if (event == nil) {
                    break;
                }
                [NSApp sendEvent:event];
                pumped++;
            }
        }
    }
}

static bool GFX_macos_output_size(GfxMacosState *state,
                                  uint32_t *out_width, uint32_t *out_height)
{
    NSRect bounds;
    NSRect backing;
    double width;
    double height;

    if (state == NULL || state->view == nil || out_width == NULL ||
        out_height == NULL) {
        return false;
    }
    bounds = [state->view bounds];
    backing = [state->view convertRectToBacking:bounds];
    width = ceil((double)backing.size.width);
    height = ceil((double)backing.size.height);
    if (!isfinite(width) || !isfinite(height) || width <= 0 || height <= 0 ||
        width > 4294967295.0 || height > 4294967295.0) {
        return false;
    }
    *out_width = (uint32_t)width;
    *out_height = (uint32_t)height;
    return true;
}

static void GFX_macos_window_resized(GfxMacosState *state)
{
    uint32_t width = 0;
    uint32_t height = 0;

    if (state == NULL || state->closing) {
        return;
    }
    if (GFX_macos_output_size(state, &width, &height)) {
        (void)GFX_macos_enqueue_resize(state, width, height);
    }
}

@interface GfxMacosView : NSView {
@public
    GfxMacosState *state;
}
@end

@interface GfxMacosDelegate : NSObject <NSWindowDelegate, NSApplicationDelegate> {
@public
    GfxMacosState *state;
}
@end

@implementation GfxMacosView

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (void)drawRect:(NSRect)dirtyRect
{
    GfxMacosState *s = self->state;
    NSRect bounds = [self bounds];
    CGFloat scale = 1;
    NSRect destination;

    (void)dirtyRect;
    if (s == NULL) {
        return;
    }
    if (s->window != nil) {
        scale = [s->window backingScaleFactor];
        if (scale <= 0) {
            scale = 1;
        }
    }
    [[NSColor colorWithCalibratedRed:(CGFloat)s->background.r / 255.0
                               green:(CGFloat)s->background.g / 255.0
                                blue:(CGFloat)s->background.b / 255.0
                               alpha:(CGFloat)s->background.a / 255.0] setFill];
    NSRectFill(bounds);
    if (s->image == nil) {
        return;
    }
    destination = NSMakeRect((CGFloat)s->destination.x / scale,
                             bounds.size.height -
                                 ((CGFloat)s->destination.y +
                              (CGFloat)s->destination.height) / scale,
                             (CGFloat)s->destination.width / scale,
                             (CGFloat)s->destination.height / scale);
    [s->image drawInRect:destination
                fromRect:NSZeroRect
               operation:NSCompositingOperationSourceOver
                fraction:1.0];
}

- (void)keyDown:(NSEvent *)event
{
    GFX_macos_handle_key(self->state, event, true);
}

- (void)keyUp:(NSEvent *)event
{
    GFX_macos_handle_key(self->state, event, false);
}

- (void)insertText:(id)string
{
    NSString *text = nil;
    NSData *data = nil;

    if (self->state == NULL || string == nil) {
        return;
    }
    if ([string isKindOfClass:[NSString class]]) {
        text = (NSString *)string;
    } else if ([string respondsToSelector:@selector(string)]) {
        text = [string string];
    }
    if (text == nil) {
        return;
    }
    data = [text dataUsingEncoding:NSUTF8StringEncoding];
    if (data != nil && [data length] > 0) {
        (void)GFX_macos_enqueue_text(self->state, (const char *)[data bytes],
                                     [data length]);
    }
}

@end

@implementation GfxMacosDelegate

- (BOOL)windowShouldClose:(NSWindow *)sender
{
    NinaGfxEvent event;

    (void)sender;
    if (self->state == NULL) {
        return NO;
    }
    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_CLOSE;
    (void)GFX_macos_enqueue(self->state, &event);
    return NO;
}

- (void)windowDidResize:(NSNotification *)notification
{
    (void)notification;
    GFX_macos_window_resized(self->state);
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender
{
    NinaGfxEvent event;

    (void)sender;
    if (self->state != NULL) {
        memset(&event, 0, sizeof(event));
        event.type = NINA_GFX_EVENT_QUIT;
        (void)GFX_macos_enqueue(self->state, &event);
    }
    return NSTerminateCancel;
}

@end

static void GFX_macos_release_state(GfxMacosState *state)
{
    if (state == NULL) {
        return;
    }
    state->closing = true;
    if (state->window != nil) {
        [state->window setDelegate:nil];
    }
    if (state->delegate != nil && [NSApp delegate] == state->delegate) {
        [NSApp setDelegate:nil];
    }
    if (state->view != nil) {
        state->view->state = NULL;
    }
    if (state->window != nil) {
        [state->window close];
        [state->window release];
        state->window = nil;
    }
    if (state->delegate != nil) {
        [state->delegate release];
        state->delegate = nil;
    }
    if (state->view != nil) {
        [state->view release];
        state->view = nil;
    }
    if (state->image != nil) {
        [state->image release];
        state->image = nil;
    }
    if (state->bitmap_context != NULL) {
        CGContextRelease(state->bitmap_context);
        state->bitmap_context = NULL;
    }
    if (state->color_space != NULL) {
        CGColorSpaceRelease(state->color_space);
        state->color_space = NULL;
    }
    state->session = NULL;
    state->used = false;
}

static NinaGfxStatus GFX_macos_snapshot(GfxMacosState *state)
{
    NinaGfxStatus status = NINA_GFX_OK;

    @autoreleasepool {
        CGImageRef image_ref;
        NSImage *new_image;

        if (state == NULL || state->bitmap_context == NULL ||
            CGBitmapContextGetData(state->bitmap_context) == NULL) {
            status = NINA_GFX_ERR_STATE;
        } else {
            CGContextFlush(state->bitmap_context);
            image_ref = CGBitmapContextCreateImage(state->bitmap_context);
            if (image_ref == NULL) {
                status = NINA_GFX_ERR_IO;
            } else {
                new_image = [[NSImage alloc]
                    initWithCGImage:image_ref
                               size:NSMakeSize(
                                   (CGFloat)CGBitmapContextGetWidth(
                                       state->bitmap_context),
                                   (CGFloat)CGBitmapContextGetHeight(
                                       state->bitmap_context))];
                CGImageRelease(image_ref);
                if (new_image == nil) {
                    status = NINA_GFX_ERR_OOM;
                } else {
                    if (state->image != nil) {
                        [state->image release];
                    }
                    state->image = new_image;
                }
            }
        }
    }
    return status;
}

NinaGfxStatus GFX_macos_open(NinaGfxSession *session,
                             const NinaGfxConfig *config,
                             NinaGfxInfo *out_info)
{
    GfxMacosState *state = NULL;
    NinaGfxStatus status;
    size_t i;
    NSRect frame;
    uint32_t output_width = 0;
    uint32_t output_height = 0;

    if (session == NULL || config == NULL || out_info == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (! [NSThread isMainThread]) {
        return NINA_GFX_ERR_STATE;
    }
    if (config->format != NINA_GFX_FORMAT_RGBA8888 ||
        (config->flags & NINA_GFX_FLAG_HEADLESS) != 0 ||
        (config->flags & NINA_GFX_FLAG_DOUBLE_BUFFER) != 0) {
        return NINA_GFX_ERR_UNSUPPORTED;
    }
    GFX_macos_lock();
    /* The initial AppKit profile has one active native window/session. */
    for (i = 0; i < GFX_MACOS_MAX_STATES; i++) {
        if (g_macos_states[i].used) {
            GFX_macos_unlock();
            return NINA_GFX_ERR_STATE;
        }
    }
    for (i = 0; i < GFX_MACOS_MAX_STATES; i++) {
        if (!g_macos_states[i].used) {
            state = &g_macos_states[i];
            break;
        }
    }
    if (state == NULL) {
        GFX_macos_unlock();
        return NINA_GFX_ERR_OOM;
    }
    memset(state, 0, sizeof(*state));
    state->used = true;
    state->session = session;
    state->background = (NinaGfxColor){0, 0, 0, 255};
    GFX_macos_unlock();

    @autoreleasepool {
        [NSApplication sharedApplication];
        if ([NSApp setActivationPolicy:NSApplicationActivationPolicyRegular] != YES) {
            GFX_macos_release_state(state);
            return NINA_GFX_ERR_IO;
        }
        frame = NSMakeRect(0, 0, (CGFloat)config->width, ( CGFloat)config->height);
        state->window = [[NSWindow alloc]
            initWithContentRect:frame
                      styleMask:(NSWindowStyleMaskTitled |
                                 NSWindowStyleMaskClosable |
                                 NSWindowStyleMaskMiniaturizable |
                                 NSWindowStyleMaskResizable)
                        backing:NSBackingStoreBuffered
                          defer:NO];
        if (state->window == nil) {
            GFX_macos_release_state(state);
            return NINA_GFX_ERR_OOM;
        }
        [state->window setReleasedWhenClosed:NO];
        if (config->title != NULL) {
            [state->window setTitle:[NSString stringWithUTF8String:config->title]];
        } else {
            [state->window setTitle:@"NiNa"];
        }
        state->view = [[GfxMacosView alloc] initWithFrame:frame];
        if (state->view == nil) {
            GFX_macos_release_state(state);
            return NINA_GFX_ERR_OOM;
        }
        state->view->state = state;
        [state->window setContentView:state->view];
        state->delegate = [[GfxMacosDelegate alloc] init];
        if (state->delegate == nil) {
            GFX_macos_release_state(state);
            return NINA_GFX_ERR_OOM;
        }
        state->delegate->state = state;
        [state->window setDelegate:state->delegate];
        [NSApp setDelegate:state->delegate];
        [state->window setInitialFirstResponder:state->view];
        state->color_space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (state->color_space == NULL) {
            GFX_macos_release_state(state);
            return NINA_GFX_ERR_OOM;
        }
        state->bitmap_context = CGBitmapContextCreate(
            NULL, (size_t)config->width, (size_t)config->height, 8,
            (size_t)config->width * 4, state->color_space,
            (CGBitmapInfo)kCGImageAlphaPremultipliedLast |
                (CGBitmapInfo)kCGBitmapByteOrder32Big);
        if (state->bitmap_context == NULL ||
            CGBitmapContextGetData(state->bitmap_context) == NULL) {
            GFX_macos_release_state(state);
            return NINA_GFX_ERR_OOM;
        }
        CGContextSetRGBFillColor(state->bitmap_context, 0, 0, 0, 1);
        CGContextFillRect(state->bitmap_context,
                          CGRectMake(0, 0, (CGFloat)config->width,
                                     (CGFloat)config->height));
        status = GFX_macos_snapshot(state);
        if (status != NINA_GFX_OK) {
            GFX_macos_release_state(state);
            return status;
        }
        [state->window makeKeyAndOrderFront:nil];
        [state->window makeFirstResponder:state->view];
        if (!GFX_macos_output_size(state, &output_width, &output_height)) {
            GFX_macos_release_state(state);
            return NINA_GFX_ERR_IO;
        }
    }

    out_info->width = config->width;
    out_info->height = config->height;
    out_info->output_width = output_width;
    out_info->output_height = output_height;
    out_info->format = config->format;
    out_info->flags = config->flags & ~NINA_GFX_FLAG_HEADLESS;
    session->backend_state = state;
    session->info = *out_info;
    session->now_ns = 0;
    return NINA_GFX_OK;
}

NinaGfxStatus GFX_macos_close(NinaGfxSession *session)
{
    GfxMacosState *state = GFX_macos_state(session);

    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (! [NSThread isMainThread]) {
        return NINA_GFX_ERR_STATE;
    }
    GFX_macos_lock();
    state->closing = true;
    GFX_macos_unlock();
    GFX_macos_release_state(state);
    session->backend_state = NULL;
    return NINA_GFX_OK;
}

NinaGfxStatus GFX_macos_present(NinaGfxSession *session,
                                const NinaGfxFrame *frame)
{
    GfxMacosState *state = GFX_macos_state(session);
    NinaGfxStatus status;
    size_t row_bytes;
    size_t bitmap_row_bytes;
    uint8_t *bitmap;
    uint32_t x;
    uint32_t y;

    if (state == NULL || frame == NULL || state->closing ||
        state->bitmap_context == NULL ||
        CGBitmapContextGetData(state->bitmap_context) == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (frame->pixels == NULL ||
        frame->format != NINA_GFX_FORMAT_RGBA8888) {
        return NINA_GFX_ERR_INVALID;
    }
    if (! [NSThread isMainThread]) {
        return NINA_GFX_ERR_STATE;
    }
    row_bytes = (size_t)frame->width * 4;
    bitmap_row_bytes = CGBitmapContextGetBytesPerRow(state->bitmap_context);
    if (bitmap_row_bytes < row_bytes) {
        return NINA_GFX_ERR_INVALID;
    }
    bitmap = (uint8_t *)CGBitmapContextGetData(state->bitmap_context);
    GFX_macos_lock();
    for (y = 0; y < frame->height; y++) {
        const uint8_t *source_row =
            frame->pixels + (size_t)y * frame->pitch;
        uint8_t *destination_row =
            bitmap + (size_t)y * bitmap_row_bytes;

        for (x = 0; x < frame->width; x++) {
            const uint8_t *source = source_row + (size_t)x * 4;
            uint8_t *destination = destination_row + (size_t)x * 4;
            uint32_t alpha = source[3];

            /* Core Graphics requires premultiplied samples for this bitmap
             * format; NINA supplies straight RGBA8888 samples. */
            destination[0] = (uint8_t)(((uint32_t)source[0] * alpha + 127u) /
                                       255u);
            destination[1] = (uint8_t)(((uint32_t)source[1] * alpha + 127u) /
                                       255u);
            destination[2] = (uint8_t)(((uint32_t)source[2] * alpha + 127u) /
                                       255u);
            destination[3] = source[3];
        }
    }
    GFX_macos_unlock();
    status = GFX_macos_snapshot(state);
    if (status != NINA_GFX_OK) {
        return status;
    }
    state->destination = frame->destination;
    state->background = frame->background;
    [state->view setNeedsDisplay:YES];
    [state->view displayIfNeeded];
    return NINA_GFX_OK;
}

NinaGfxStatus GFX_macos_poll(NinaGfxSession *session,
                             NinaGfxEvent *out_event)
{
    GfxMacosState *state = GFX_macos_state(session);
    NinaGfxStatus status = NINA_GFX_OK;

    if (out_event == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (! [NSThread isMainThread]) {
        return NINA_GFX_ERR_STATE;
    }
    GFX_macos_appkit_pump(state);
    GFX_macos_lock();
    memset(out_event, 0, sizeof(*out_event));
    if (state->event_count > 0) {
        *out_event = state->events[state->event_head];
        state->event_head = (state->event_head + 1) % SP_GFX_EVENT_CAP;
        state->event_count--;
        if (out_event->type == NINA_GFX_EVENT_RESIZE) {
            session->info.output_width = out_event->as.resize.width;
            session->info.output_height = out_event->as.resize.height;
        }
        goto done;
    }
    if (state->critical_count > 0) {
        size_t i;

        *out_event = state->critical[0];
        for (i = 1; i < state->critical_count; i++) {
            state->critical[i - 1] = state->critical[i];
        }
        state->critical_count--;
        goto done;
    }
    if (state->overflow) {
        state->overflow = false;
        status = NINA_GFX_ERR_LIMIT;
        goto done;
    }
    out_event->type = NINA_GFX_EVENT_NONE;

done:
    GFX_macos_unlock();
    return status;
}

NinaGfxStatus GFX_macos_test_inject(NinaGfxSession *session,
                                    const NinaGfxEvent *event)
{
    GfxMacosState *state = GFX_macos_state(session);

    if (event == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (! [NSThread isMainThread]) {
        return NINA_GFX_ERR_STATE;
    }
    return GFX_macos_enqueue(state, event);
}

NinaGfxStatus GFX_macos_now_ns(NinaGfxSession *session, uint64_t *out_ns)
{
    struct timespec ts;
    uint64_t now;

    if (session == NULL || out_ns == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (GFX_macos_state(session) == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (! [NSThread isMainThread]) {
        return NINA_GFX_ERR_STATE;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0 || ts.tv_sec < 0 ||
        ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L) {
        return NINA_GFX_ERR_IO;
    }
    if ((uint64_t)ts.tv_sec > (UINT64_MAX - (uint64_t)ts.tv_nsec) /
                                  UINT64_C(1000000000)) {
        return NINA_GFX_ERR_OVERFLOW;
    }
    now = (uint64_t)ts.tv_sec * UINT64_C(1000000000) +
          (uint64_t)ts.tv_nsec;
    if (now < session->now_ns) {
        return NINA_GFX_ERR_IO;
    }
    session->now_ns = now;
    *out_ns = now;
    return NINA_GFX_OK;
}

NinaGfxStatus GFX_macos_sleep_ns(NinaGfxSession *session,
                                 uint64_t duration_ns)
{
    GfxMacosState *state = GFX_macos_state(session);
    uint64_t deadline;
    uint64_t after;
    uint64_t remaining;

    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (! [NSThread isMainThread]) {
        return NINA_GFX_ERR_STATE;
    }
    if (duration_ns == 0) {
        return NINA_GFX_OK;
    }
    if (duration_ns > UINT64_MAX - session->now_ns) {
        return NINA_GFX_ERR_OVERFLOW;
    }
    deadline = session->now_ns + duration_ns;
    remaining = duration_ns;
    while (remaining > 0) {
        uint64_t chunk = remaining < GFX_MACOS_SLEEP_CHUNK_NS
                             ? remaining
                             : GFX_MACOS_SLEEP_CHUNK_NS;
        struct timespec request;
        struct timespec remainder;

        request.tv_sec = (time_t)(chunk / UINT64_C(1000000000));
        request.tv_nsec = (long)(chunk % UINT64_C(1000000000));
        remainder = request;
        while (nanosleep(&request, &remainder) != 0) {
            if (errno != EINTR) {
                return NINA_GFX_ERR_IO;
            }
            request = remainder;
        }
        remaining -= chunk;
        GFX_macos_appkit_pump(state);
        if (state->closing) {
            return NINA_GFX_ERR_STATE;
        }
    }
    if (GFX_macos_now_ns(session, &after) != NINA_GFX_OK ||
        after < deadline) {
        return NINA_GFX_ERR_IO;
    }
    return NINA_GFX_OK;
}
