// CocoaPlatform.mm - macOS backend written directly against AppKit / CoreText (no GUI toolkit).
//   windows ........ NSWindow + a flipped NSView that draws the toolkit framebuffer as a CGImage
//   input .......... NSEvent mouse / scroll / keys; text through NSTextInputClient (dead keys, IMEs)
//   shortcuts ...... Command (and Control) are reported as the toolkit's `ctrl` modifier
//   clipboard ...... NSPasteboard (plain text)
//   text ........... CoreText glyphs with CTFontCreateForString fallback (CJK, symbols)
// Compiled with ARC (-fobjc-arc, see src/c/CMakeLists.txt).
//
// NOTE: this backend has not been compiled or run in the development environment used to
// write it (no macOS SDK there); the Linux X11 backend and the headless backend are tested.
#include "../Platform.h"

#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace haba {
namespace ui {
class CocoaWindow;
class CocoaPlatform;
}  // namespace ui
}  // namespace haba

using haba::ui::CocoaWindow;

// ------------------------------------------------------------------ Objective-C side
@interface HabaView : NSView <NSTextInputClient>
@property(nonatomic, assign) CocoaWindow* owner;  // cleared when the C++ window is destroyed
@property(nonatomic, strong) NSTrackingArea* tracking;
@property(nonatomic, assign) BOOL handledByKey;
@property(nonatomic, strong) NSMutableAttributedString* marked;
@end

@interface HabaWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic, assign) CocoaWindow* owner;
@end

@interface HabaAppDelegate : NSObject <NSApplicationDelegate>
@end

namespace haba {
namespace ui {

namespace {
bool gQuitRequested = false;

Mods modsFrom(NSEventModifierFlags f) {
    Mods m;
    m.shift = (f & NSEventModifierFlagShift) != 0;
    m.ctrl = (f & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) != 0;
    m.alt = (f & NSEventModifierFlagOption) != 0;
    return m;
}

std::string utf8(NSString* s) {
    const char* c = s ? [s UTF8String] : nullptr;
    return c ? std::string(c) : std::string();
}

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

int translateKey(NSEvent* e) {
    NSString* chars = [e charactersIgnoringModifiers];
    if ([chars length] == 0) return KeyNone;
    unichar c = [chars characterAtIndex:0];
    switch (c) {
        case NSLeftArrowFunctionKey: return KeyLeft;
        case NSRightArrowFunctionKey: return KeyRight;
        case NSUpArrowFunctionKey: return KeyUp;
        case NSDownArrowFunctionKey: return KeyDown;
        case NSHomeFunctionKey: return KeyHome;
        case NSEndFunctionKey: return KeyEnd;
        case NSPageUpFunctionKey: return KeyPageUp;
        case NSPageDownFunctionKey: return KeyPageDown;
        case NSDeleteFunctionKey: return KeyDelete;
        case NSInsertFunctionKey: case NSHelpFunctionKey: return KeyInsert;  // the same key on PC and Apple keyboards
        case 0x7f: case 0x08: return KeyBackspace;
        case '\r': case 0x03: return KeyReturn;
        case 0x1b: return KeyEscape;
        case '\t': case 0x19: return KeyTab;
        case NSF1FunctionKey: return KeyF1;
        case NSF2FunctionKey: return KeyF2;
        case NSF3FunctionKey: return KeyF3;
        case NSF4FunctionKey: return KeyF4;
        case NSF5FunctionKey: return KeyF5;
        case NSF6FunctionKey: return KeyF6;
        case NSF7FunctionKey: return KeyF7;
        case NSF8FunctionKey: return KeyF8;
        case NSF9FunctionKey: return KeyF9;
        case NSF10FunctionKey: return KeyF10;
        case NSF11FunctionKey: return KeyF11;
        case NSF12FunctionKey: return KeyF12;
        default: break;
    }
    if (c >= 0x20 && c < 0x7f) {
        int k = c;
        if (k >= 'a' && k <= 'z') k -= 32;
        return k;
    }
    return KeyNone;
}

// ------------------------------------------------------------------ text (CoreText)
class CoreTextRasterizer : public TextRasterizer {
public:
    ~CoreTextRasterizer() override {
        for (auto& f : fonts_) if (f.second) CFRelease(f.second);
        for (auto& f : fallback_) if (f.second) CFRelease(f.second);
    }

    FontMetrics metrics(const FontSpec& f) override {
        CTFontRef font = base(f);
        FontMetrics m;
        m.ascent = static_cast<int>(std::ceil(CTFontGetAscent(font)));
        m.descent = static_cast<int>(std::ceil(CTFontGetDescent(font)));
        m.lineHeight = m.ascent + m.descent + 2;
        return m;
    }

    Glyph glyph(const FontSpec& f, uint32_t cp) override {
        Glyph g;
        if (cp == '\t') cp = ' ';
        UniChar chars[2];
        CFIndex n = 1;
        if (cp > 0xFFFF) {
            uint32_t v = cp - 0x10000;
            chars[0] = static_cast<UniChar>(0xD800 + (v >> 10));
            chars[1] = static_cast<UniChar>(0xDC00 + (v & 0x3FF));
            n = 2;
        } else {
            chars[0] = static_cast<UniChar>(cp);
        }
        CTFontRef font = base(f);
        CGGlyph glyphs[2] = {0, 0};
        if (!CTFontGetGlyphsForCharacters(font, chars, glyphs, n)) {
            font = fallbackFor(f, cp, chars, n);
            if (!font || !CTFontGetGlyphsForCharacters(font, chars, glyphs, n)) {
                g.advance = f.size / 2;
                return g;
            }
        }
        CGSize adv;
        CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, glyphs, &adv, 1);
        g.advance = static_cast<int>(std::lround(adv.width));
        CGRect box = CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationHorizontal, glyphs, nullptr, 1);
        if (box.size.width <= 0 || box.size.height <= 0) return g;
        int x0 = static_cast<int>(std::floor(box.origin.x)) - 1;
        int y0 = static_cast<int>(std::floor(box.origin.y)) - 1;
        int x1 = static_cast<int>(std::ceil(box.origin.x + box.size.width)) + 1;
        int y1 = static_cast<int>(std::ceil(box.origin.y + box.size.height)) + 1;
        g.width = x1 - x0;
        g.height = y1 - y0;
        g.left = x0;
        g.top = y1;  // pixels above the baseline
        g.alpha.assign(static_cast<size_t>(g.width) * g.height, 0);
        CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
        CGContextRef ctx = CGBitmapContextCreate(g.alpha.data(), static_cast<size_t>(g.width), static_cast<size_t>(g.height), 8,
                                                 static_cast<size_t>(g.width), gray, kCGImageAlphaNone);
        CGColorSpaceRelease(gray);
        if (!ctx) return g;
        CGContextSetGrayFillColor(ctx, 1.0, 1.0);
        CGContextSetShouldAntialias(ctx, true);
        CGContextSetShouldSmoothFonts(ctx, false);
        CGPoint pos = CGPointMake(-x0, -y0);
        CTFontDrawGlyphs(font, glyphs, &pos, 1, ctx);
        CGContextRelease(ctx);
        // Bitmap contexts are bottom-up: flip rows so row 0 is the top.
        for (int y = 0; y < g.height / 2; ++y)
            std::swap_ranges(g.alpha.begin() + static_cast<long>(y) * g.width, g.alpha.begin() + static_cast<long>(y + 1) * g.width,
                             g.alpha.begin() + static_cast<long>(g.height - 1 - y) * g.width);
        return g;
    }

    std::vector<std::string> families() override {
        std::vector<std::string> out;
        for (NSString* name in [[NSFontManager sharedFontManager] availableFontFamilies])
            if (![name hasPrefix:@"."]) out.push_back([name UTF8String]);
        std::sort(out.begin(), out.end());
        return out;
    }

private:
    CTFontRef base(const FontSpec& f) {
        auto it = fonts_.find(f);
        if (it != fonts_.end()) return it->second;
        CTFontRef font = nullptr;
        if (f.family) {
            NSFontTraitMask traits = (f.bold ? NSBoldFontMask : 0) | (f.italic ? NSItalicFontMask : 0);
            NSString* name = [NSString stringWithUTF8String:fontFamilyName(f.family).c_str()];
            NSFont* chosen = [[NSFontManager sharedFontManager] fontWithFamily:name traits:traits weight:(f.bold ? 9 : 5) size:f.size];
            if (!chosen) chosen = [[NSFontManager sharedFontManager] fontWithFamily:name traits:0 weight:5 size:f.size];
            if (chosen) font = static_cast<CTFontRef>(CFBridgingRetain(chosen));
        }
        if (font) {
        } else if (f.mono) {
            font = CTFontCreateWithName(CFSTR("Menlo"), f.size, nullptr);
        } else {
            NSFont* sys = f.bold ? [NSFont boldSystemFontOfSize:f.size] : [NSFont systemFontOfSize:f.size];
            font = static_cast<CTFontRef>(CFBridgingRetain(sys));
        }
        if (f.bold && f.mono && font) {
            CTFontRef b = CTFontCreateCopyWithSymbolicTraits(font, 0, nullptr, kCTFontBoldTrait, kCTFontBoldTrait);
            if (b) { CFRelease(font); font = b; }
        }
        if (f.italic && !f.family && font) {
            CTFontRef i = CTFontCreateCopyWithSymbolicTraits(font, 0, nullptr, kCTFontItalicTrait, kCTFontItalicTrait);
            if (i) { CFRelease(font); font = i; }
        }
        if (!font) font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, f.size, nullptr);
        fonts_[f] = font;
        return font;
    }

    CTFontRef fallbackFor(const FontSpec& f, uint32_t cp, const UniChar* chars, CFIndex n) {
        auto key = std::make_pair(f, cp);
        auto it = fallback_.find(key);
        if (it != fallback_.end()) return it->second;
        CFStringRef s = CFStringCreateWithCharacters(nullptr, chars, n);
        CTFontRef font = CTFontCreateForString(base(f), s, CFRangeMake(0, n));
        CFRelease(s);
        fallback_[key] = font;
        return font;
    }

    std::map<FontSpec, CTFontRef> fonts_;
    std::map<std::pair<FontSpec, uint32_t>, CTFontRef> fallback_;
};

}  // namespace

// ------------------------------------------------------------------ windows
class CocoaWindow : public PlatformWindow {
public:
    CocoaWindow(WindowEvents* e, NSWindow* w, HabaView* v, HabaWindowDelegate* d) : events(e), window(w), view(v), delegate(d) {}
    ~CocoaWindow() override {
        view.owner = nullptr;
        delegate.owner = nullptr;
        [window setDelegate:nil];
        [window orderOut:nil];
        [window close];
    }
    void setTitle(const std::string& t) override { [window setTitle:ns(t)]; }
    void present(const uint32_t* px, int w, int h) override {
        frame.assign(px, px + static_cast<size_t>(w) * h);
        fw = w;
        fh = h;
        [view setNeedsDisplay:YES];
        [view displayIfNeeded];
    }
    void show() override {
        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
    }
    void setCursor(Cursor c) override {
        cursor = c;
        applyCursor();
    }
    void applyCursor() {
        switch (cursor) {
            case Cursor::IBeam: [[NSCursor IBeamCursor] set]; break;
            case Cursor::Cross: [[NSCursor crosshairCursor] set]; break;
            case Cursor::SizeWE: [[NSCursor resizeLeftRightCursor] set]; break;
            case Cursor::Hand: [[NSCursor pointingHandCursor] set]; break;
            default: [[NSCursor arrowCursor] set]; break;
        }
    }
    void setMinimumSize(int w, int h) override { [window setContentMinSize:NSMakeSize(w, h)]; }
    void raise() override { [window makeKeyAndOrderFront:nil]; }

    WindowEvents* events;
    NSWindow* window;
    HabaView* view;
    HabaWindowDelegate* delegate;
    std::vector<uint32_t> frame;
    int fw = 0, fh = 0;
    Cursor cursor = Cursor::Arrow;
    NSInteger lastButtons = 0;
};

class CocoaPlatform : public Platform {
public:
    CocoaPlatform() {
        @autoreleasepool {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            appDelegate_ = [HabaAppDelegate new];
            [NSApp setDelegate:appDelegate_];
            // Minimal application menu so Cmd+Q / Cmd+H behave as on every Mac app; the editor's
            // own menu bar is drawn inside its window by the toolkit.
            NSMenu* bar = [NSMenu new];
            NSMenuItem* appItem = [NSMenuItem new];
            [bar addItem:appItem];
            NSMenu* appMenu = [NSMenu new];
            [appMenu addItemWithTitle:@"Hide" action:@selector(hide:) keyEquivalent:@"h"];
            [appMenu addItem:[NSMenuItem separatorItem]];
            [appMenu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
            [appItem setSubmenu:appMenu];
            [NSApp setMainMenu:bar];
            [NSApp finishLaunching];
        }
    }

    PlatformWindow* createWindow(WindowEvents* events, const std::string& title, int w, int h, PlatformWindow* owner) override {
        @autoreleasepool {
            NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable |
                                      NSWindowStyleMaskMiniaturizable;
            NSRect rect = NSMakeRect(0, 0, w, h);
            NSWindow* win = [[NSWindow alloc] initWithContentRect:rect styleMask:style backing:NSBackingStoreBuffered defer:NO];
            [win setReleasedWhenClosed:NO];
            HabaView* view = [[HabaView alloc] initWithFrame:rect];
            HabaWindowDelegate* delegate = [HabaWindowDelegate new];
            [win setContentView:view];
            [win setDelegate:delegate];
            [win setAcceptsMouseMovedEvents:YES];
            [win makeFirstResponder:view];
            auto* cw = new CocoaWindow(events, win, view, delegate);
            view.owner = cw;
            delegate.owner = cw;
            cw->setTitle(title);
            if (auto* o = static_cast<CocoaWindow*>(owner)) {  // centre dialogs over their owner
                NSRect of = [o->window frame];
                NSRect wf = [win frame];
                [win setFrameOrigin:NSMakePoint(NSMidX(of) - wf.size.width / 2, NSMaxY(of) - wf.size.height - (of.size.height - wf.size.height) / 3)];
            } else {
                [win center];
            }
            windows_.push_back(cw);
            return cw;
        }
    }

    void destroyWindow(PlatformWindow* pw) override {
        auto* w = static_cast<CocoaWindow*>(pw);
        windows_.erase(std::remove(windows_.begin(), windows_.end(), w), windows_.end());
        delete w;
    }

    bool pump(int timeoutMs) override {
        @autoreleasepool {
            NSDate* until = timeoutMs < 0 ? [NSDate distantFuture] : [NSDate dateWithTimeIntervalSinceNow:timeoutMs / 1000.0];
            NSEvent* e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
            while (e) {
                [NSApp sendEvent:e];
                e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantPast] inMode:NSDefaultRunLoopMode dequeue:YES];
            }
            [NSApp updateWindows];
        }
        if (gQuitRequested) {  // Cmd+Q / Dock "Quit": ask the main window (it may have unsaved changes)
            gQuitRequested = false;
            if (!windows_.empty()) windows_.front()->events->onCloseRequest();
        }
        return true;
    }

    std::string clipboardText() override {
        @autoreleasepool {
            return utf8([[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString]);
        }
    }

    void setClipboardText(const std::string& t) override {
        @autoreleasepool {
            NSPasteboard* pb = [NSPasteboard generalPasteboard];
            [pb clearContents];
            [pb setString:ns(t) forType:NSPasteboardTypeString];
        }
    }

    TextRasterizer& text() override { return text_; }

private:
    HabaAppDelegate* appDelegate_ = nil;
    std::vector<CocoaWindow*> windows_;
    CoreTextRasterizer text_;
};

std::unique_ptr<Platform> createCocoaPlatform() { return std::unique_ptr<Platform>(new CocoaPlatform()); }

// Helpers used by the Objective-C classes below.
void requestQuit() { gQuitRequested = true; }
Mods eventMods(NSEvent* e) { return modsFrom([e modifierFlags]); }
int eventKey(NSEvent* e) { return translateKey(e); }
std::string toUtf8(NSString* s) { return utf8(s); }

}  // namespace ui
}  // namespace haba

using namespace haba;
using namespace haba::ui;

@implementation HabaAppDelegate
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    (void)sender;
    requestQuit();  // the toolkit decides (unsaved changes) and quits its own loop
    return NSTerminateCancel;
}
@end

@implementation HabaWindowDelegate
- (BOOL)windowShouldClose:(NSWindow*)sender {
    (void)sender;
    if (self.owner) self.owner->events->onCloseRequest();  // the toolkit destroys the window when it agrees
    return NO;
}
- (void)windowDidResize:(NSNotification*)n {
    (void)n;
    if (!self.owner) return;
    NSSize s = [[self.owner->window contentView] bounds].size;
    self.owner->events->onResize(static_cast<int>(s.width), static_cast<int>(s.height));
}
- (void)windowDidBecomeKey:(NSNotification*)n {
    (void)n;
    if (self.owner) self.owner->events->onExpose();
}
@end

@implementation HabaView
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)e { (void)e; return YES; }

- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    CocoaWindow* w = self.owner;
    if (!w || w->frame.empty()) return;
    CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    // 0x00RRGGBB little-endian words = B,G,R,X bytes.
    CGDataProviderRef dp = CGDataProviderCreateWithData(nullptr, w->frame.data(), w->frame.size() * 4, nullptr);
    CGImageRef img = CGImageCreate(static_cast<size_t>(w->fw), static_cast<size_t>(w->fh), 8, 32, static_cast<size_t>(w->fw) * 4, cs,
                                   kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst, dp, nullptr, false,
                                   kCGRenderingIntentDefault);
    if (img) {
        CGContextSaveGState(ctx);
        // The view is flipped; CGContextDrawImage draws bottom-up, so flip back for the image.
        CGContextTranslateCTM(ctx, 0, w->fh);
        CGContextScaleCTM(ctx, 1, -1);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
        CGContextDrawImage(ctx, CGRectMake(0, 0, w->fw, w->fh), img);
        CGContextRestoreGState(ctx);
        CGImageRelease(img);
    }
    CGDataProviderRelease(dp);
    CGColorSpaceRelease(cs);
}

- (void)updateTrackingAreas {
    if (self.tracking) [self removeTrackingArea:self.tracking];
    self.tracking = [[NSTrackingArea alloc] initWithRect:[self bounds]
                                                 options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
                                                         NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                                                   owner:self
                                                userInfo:nil];
    [self addTrackingArea:self.tracking];
    [super updateTrackingAreas];
}

- (NSPoint)local:(NSEvent*)e { return [self convertPoint:[e locationInWindow] fromView:nil]; }

- (void)down:(NSEvent*)e button:(MouseButton)b {
    HabaView* keep = self;  // the handler may close the window
    CocoaWindow* w = keep.owner;
    if (!w) return;
    NSPoint p = [keep local:e];
    w->events->onMouseDown(b, static_cast<int>(p.x), static_cast<int>(p.y), eventMods(e), static_cast<int>([e clickCount]));
}
- (void)up:(NSEvent*)e button:(MouseButton)b {
    HabaView* keep = self;
    CocoaWindow* w = keep.owner;
    if (!w) return;
    NSPoint p = [keep local:e];
    w->events->onMouseUp(b, static_cast<int>(p.x), static_cast<int>(p.y), eventMods(e));
}
- (void)moved:(NSEvent*)e {
    HabaView* keep = self;
    CocoaWindow* w = keep.owner;
    if (!w) return;
    NSPoint p = [keep local:e];
    w->events->onMouseMove(static_cast<int>(p.x), static_cast<int>(p.y), eventMods(e), [NSEvent pressedMouseButtons] != 0);
    if (keep.owner) keep.owner->applyCursor();
}
- (void)mouseDown:(NSEvent*)e { [self down:e button:MouseButton::Left]; }
- (void)rightMouseDown:(NSEvent*)e { [self down:e button:MouseButton::Right]; }
- (void)otherMouseDown:(NSEvent*)e { [self down:e button:MouseButton::Middle]; }
- (void)mouseUp:(NSEvent*)e { [self up:e button:MouseButton::Left]; }
- (void)rightMouseUp:(NSEvent*)e { [self up:e button:MouseButton::Right]; }
- (void)otherMouseUp:(NSEvent*)e { [self up:e button:MouseButton::Middle]; }
- (void)mouseMoved:(NSEvent*)e { [self moved:e]; }
- (void)mouseDragged:(NSEvent*)e { [self moved:e]; }
- (void)rightMouseDragged:(NSEvent*)e { [self moved:e]; }
- (void)otherMouseDragged:(NSEvent*)e { [self moved:e]; }
- (void)mouseExited:(NSEvent*)e {
    (void)e;
    if (self.owner) self.owner->events->onMouseLeave();
}

- (void)scrollWheel:(NSEvent*)e {
    CocoaWindow* w = self.owner;
    if (!w) return;
    static CGFloat accum = 0;  // trackpads send many small precise deltas
    CGFloat dy = [e scrollingDeltaY];
    if ([e hasPreciseScrollingDeltas]) dy /= 10.0;
    accum += dy;
    int steps = static_cast<int>(accum);
    if (steps == 0) return;
    accum -= steps;
    NSPoint p = [self local:e];
    w->events->onWheel(steps, static_cast<int>(p.x), static_cast<int>(p.y), eventMods(e));
}

- (void)keyDown:(NSEvent*)e {
    HabaView* keep = self;
    CocoaWindow* w = keep.owner;
    if (!w) return;
    Mods m = eventMods(e);
    int key = eventKey(e);
    if (key != KeyNone) w->events->onKey(key, m);
    if (!keep.owner) return;  // closed by the key
    // Text (incl. dead keys and input methods) unless a shortcut modifier is held.
    if (!m.ctrl) [keep interpretKeyEvents:@[ e ]];
}

- (BOOL)performKeyEquivalent:(NSEvent*)e {
    // Cmd+letter shortcuts belong to the toolkit, except the application menu's Cmd+Q / Cmd+H.
    NSString* c = [e charactersIgnoringModifiers];
    if (([e modifierFlags] & NSEventModifierFlagCommand) && ([c isEqualToString:@"q"] || [c isEqualToString:@"h"]))
        return [super performKeyEquivalent:e];
    if ([[self window] firstResponder] == self && ([e modifierFlags] & NSEventModifierFlagCommand)) {
        [self keyDown:e];
        return YES;
    }
    return [super performKeyEquivalent:e];
}

// Swallow the "unhandled key" beep for keys that produced no text.
- (void)doCommandBySelector:(SEL)selector { (void)selector; }

// ---- NSTextInputClient
- (void)insertText:(id)string replacementRange:(NSRange)range {
    (void)range;
    NSString* s = [string isKindOfClass:[NSAttributedString class]] ? [string string] : string;
    self.marked = nil;
    if (self.owner && [s length]) self.owner->events->onText(toUtf8(s));
}
- (void)setMarkedText:(id)string selectedRange:(NSRange)sel replacementRange:(NSRange)rep {
    (void)sel;
    (void)rep;
    self.marked = [[NSMutableAttributedString alloc] initWithString:[string isKindOfClass:[NSAttributedString class]] ? [string string] : string];
}
- (void)unmarkText { self.marked = nil; }
- (NSRange)selectedRange { return NSMakeRange(NSNotFound, 0); }
- (NSRange)markedRange { return self.marked ? NSMakeRange(0, [self.marked length]) : NSMakeRange(NSNotFound, 0); }
- (BOOL)hasMarkedText { return self.marked != nil && [self.marked length] > 0; }
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)r actualRange:(NSRangePointer)a {
    (void)r;
    (void)a;
    return nil;
}
- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText { return @[]; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)a {
    (void)r;
    (void)a;
    NSRect f = [[self window] frame];
    return NSMakeRect(f.origin.x + 20, f.origin.y + 20, 1, 16);
}
- (NSUInteger)characterIndexForPoint:(NSPoint)p {
    (void)p;
    return NSNotFound;
}
@end
