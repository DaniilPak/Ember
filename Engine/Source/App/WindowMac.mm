#include "App/Window.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cctype>

@interface EmberView : NSView
@end

@implementation EmberView
- (CALayer*)makeBackingLayer
{
    return [CAMetalLayer layer];
}
- (BOOL)wantsUpdateLayer
{
    return YES;
}
- (BOOL)acceptsFirstResponder
{
    return YES;
}
@end

@interface EmberWindowDelegate : NSObject <NSWindowDelegate> {
@public
    bool closed;
}
@end

@implementation EmberWindowDelegate
- (void)windowWillClose:(NSNotification*)notification
{
    closed = true;
}
@end

// Receives clicks on the menu's rows.
@interface EmberMenuTarget : NSObject {
@public
    int chosen;
}
- (void)rowClicked:(NSButton*)sender;
@end

@implementation EmberMenuTarget
- (void)rowClicked:(NSButton*)sender
{
    chosen = static_cast<int>(sender.tag);
}
@end

namespace ember {
namespace {

constexpr int kKeyUp = 1, kKeyDown = 2, kKeyReturn = 13, kKeyEscape = 27;

// Keys are identified by where they sit on the keyboard, not by the character they type,
// so W A S D work the same with a Russian or Korean layout selected. Indexed by macOS
// virtual key code; 0 where the code has no entry.
constexpr unichar kKeyForCode[128] = {
    'a', 's', 'd', 'f', 'h', 'g', 'z', 'x', 'c', 'v', 0, 'b', 'q', 'w', 'e', 'r',           // 0..15
    'y', 't', '1', '2', '3', '4', '6', '5', '=', '9', '7', '-', '8', '0', ']', 'o',         // 16..31
    'u', '[', 'i', 'p', 13, 'l', 'j', '\'', 'k', ';', '\\', ',', '/', 'n', 'm', '.',       // 32..47
    9, ' ', '`', 127, 0, 27, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                 // 48..63
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0,                                        // 64..79 (76: keypad Enter)
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                        // 80..95
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                                        // 96..111
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, NSLeftArrowFunctionKey, NSRightArrowFunctionKey, NSDownArrowFunctionKey, NSUpArrowFunctionKey, 0, // 112..127
};
constexpr unsigned short kNoKeyCode = 0xFFFF;

unichar KeyOf(NSEvent* event)
{
    unsigned short code = event.keyCode;
    if (code < 128 && kKeyForCode[code] != 0) return kKeyForCode[code];
    NSString* chars = event.charactersIgnoringModifiers;
    return chars.length > 0 ? [chars characterAtIndex:0] : 0;
}

class WindowMac final : public Window {
public:
    WindowMac(const char* title, uint32_t width, uint32_t height)
    {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

        NSRect rect = NSMakeRect(0, 0, width, height);
        NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                  NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable;
        window_ = [[NSWindow alloc] initWithContentRect:rect styleMask:style backing:NSBackingStoreBuffered defer:NO];
        window_.releasedWhenClosed = NO;
        window_.title = [NSString stringWithUTF8String:title];

        view_ = [[EmberView alloc] initWithFrame:rect];
        view_.wantsLayer = YES;
        window_.contentView = view_;

        delegate_ = [[EmberWindowDelegate alloc] init];
        window_.delegate = delegate_;

        window_.acceptsMouseMovedEvents = YES;
        [window_ center];
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        [NSApp finishLaunching];
        [NSApp activateIgnoringOtherApps:YES];

        UpdateDrawableSize();
    }

    ~WindowMac() override { SetMouseCaptured(false); }

    bool PumpEvents() override
    {
        for (bool& pressed : input_.keysPressed) pressed = false;
        input_.mouseDeltaX = 0.0f;
        input_.mouseDeltaY = 0.0f;
        input_.scroll = 0.0f;

        for (;;) {
            NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES];
            if (!event) break;

            switch (event.type) {
            case NSEventTypeKeyDown:
            case NSEventTypeKeyUp: {
                bool down = event.type == NSEventTypeKeyDown;
                unichar c = KeyOf(event);
                if (c != 0) {
                    if (menu_ != nil) {
                        if (down) MenuKey(c);
                    } else if (c < 256) {
                        int key = std::tolower(static_cast<int>(c));
                        if (down && (event.modifierFlags & NSEventModifierFlagCommand) && key == 'q') delegate_->closed = true;
                        if (down && !event.isARepeat) input_.keysPressed[key] = true;
                        input_.keys[key] = down;
                    }
                }
                continue; // not forwarded: unhandled key events make the system beep
            }
            case NSEventTypeLeftMouseDown:
                input_.mouseDown = true;
                break;
            case NSEventTypeLeftMouseUp:
                input_.mouseDown = false;
                break;
            case NSEventTypeRightMouseDown:
                input_.rightMouseDown = true;
                break;
            case NSEventTypeRightMouseUp:
                input_.rightMouseDown = false;
                break;
            case NSEventTypeFlagsChanged:
                input_.shift = (event.modifierFlags & NSEventModifierFlagShift) != 0;
                break;
            case NSEventTypeRightMouseDragged:
            case NSEventTypeLeftMouseDragged:
                input_.mouseDeltaX += static_cast<float>(event.deltaX);
                input_.mouseDeltaY += static_cast<float>(event.deltaY);
                break;
            case NSEventTypeMouseMoved:
                if (mouseCaptured_) {
                    input_.mouseDeltaX += static_cast<float>(event.deltaX);
                    input_.mouseDeltaY += static_cast<float>(event.deltaY);
                }
                break;
            case NSEventTypeScrollWheel:
                input_.scroll += static_cast<float>(event.scrollingDeltaY);
                break;
            default:
                break;
            }
            [NSApp sendEvent:event];
        }

        // Key-up events are lost while another app has focus; don't leave keys stuck down.
        if (!NSApp.isActive) {
            for (bool& held : input_.keys) held = false;
            input_.mouseDown = input_.rightMouseDown = input_.shift = false;
            SetMouseCaptured(false);
        }

        if (menu_ != nil) {
            if (menuTarget_->chosen >= 0) {
                menuChoice_ = menuTarget_->chosen;
                CloseMenu();
            }
            input_ = InputState(); // the picture behind the menu gets no input
        }
        UpdateDrawableSize();
        return !delegate_->closed;
    }

    void* NativeLayer() const override { return (__bridge void*)view_.layer; }

    void OpenMenu(const char* title, const std::vector<std::string>& items, int selected) override
    {
        CloseMenu();
        SetMouseCaptured(false); // the menu takes clicks
        const CGFloat rowHeight = 38, width = 340, pad = 18, titleHeight = 34;
        const CGFloat height = pad * 2 + titleHeight + rowHeight * static_cast<CGFloat>(items.size());

        NSVisualEffectView* panel = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
        panel.material = NSVisualEffectMaterialHUDWindow;
        panel.blendingMode = NSVisualEffectBlendingModeWithinWindow;
        panel.state = NSVisualEffectStateActive;
        panel.appearance = [NSAppearance appearanceNamed:NSAppearanceNameVibrantDark];
        panel.wantsLayer = YES;
        panel.layer.cornerRadius = 14;
        panel.layer.masksToBounds = YES;
        panel.autoresizingMask = NSViewMinXMargin | NSViewMaxXMargin | NSViewMinYMargin | NSViewMaxYMargin; // stays centred

        NSTextField* heading = [NSTextField labelWithString:[NSString stringWithUTF8String:title]];
        heading.font = [NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
        heading.textColor = [NSColor secondaryLabelColor];
        heading.frame = NSMakeRect(pad + 10, height - pad - 22, width - pad * 2 - 20, 18);
        [panel addSubview:heading];

        menuTarget_ = [[EmberMenuTarget alloc] init];
        menuTarget_->chosen = -1;
        menuRows_ = [NSMutableArray array];
        for (size_t i = 0; i < items.size(); ++i) {
            NSString* label = [NSString stringWithFormat:@"%zu    %s", i + 1, items[i].c_str()];
            NSButton* row = [NSButton buttonWithTitle:label target:menuTarget_ action:@selector(rowClicked:)];
            row.bordered = NO;
            row.alignment = NSTextAlignmentLeft;
            row.font = [NSFont systemFontOfSize:16 weight:NSFontWeightMedium];
            row.contentTintColor = [NSColor labelColor];
            row.tag = static_cast<NSInteger>(i);
            row.wantsLayer = YES;
            row.layer.cornerRadius = 8;
            row.frame = NSMakeRect(pad, height - pad - titleHeight - rowHeight * static_cast<CGFloat>(i + 1) + 3, width - pad * 2, rowHeight - 6);
            [panel addSubview:row];
            [menuRows_ addObject:row];
        }

        NSRect bounds = view_.bounds;
        [panel setFrameOrigin:NSMakePoint(NSMidX(bounds) - width / 2, NSMidY(bounds) - height / 2)];
        [view_ addSubview:panel];
        menu_ = panel;
        menuSelected_ = items.empty() ? 0 : (selected < 0 ? 0 : (selected >= static_cast<int>(items.size()) ? static_cast<int>(items.size()) - 1 : selected));
        HighlightMenuRow();
    }

    void CloseMenu() override
    {
        if (menu_ == nil) return;
        [menu_ removeFromSuperview];
        menu_ = nil;
        menuRows_ = nil;
        menuTarget_ = nil;
        [window_ makeFirstResponder:view_];
    }

    bool MenuOpen() const override { return menu_ != nil; }

    int TakeMenuChoice() override
    {
        int choice = menuChoice_;
        menuChoice_ = -1;
        return choice;
    }

    void RequestClose() override { delegate_->closed = true; }

    void SetMouseCaptured(bool captured) override
    {
        const bool capture = captured && menu_ == nil && NSApp.isActive && window_.isKeyWindow;
        if (capture == mouseCaptured_) return;
        mouseCaptured_ = capture;
        if (capture) {
            // Park the pointer over the middle of the view, so clicks land in the window.
            NSRect frame = [window_ convertRectToScreen:[view_ convertRect:view_.bounds toView:nil]];
            CGFloat screenTop = NSScreen.screens.firstObject.frame.size.height; // Quartz counts from the top
            CGWarpMouseCursorPosition(CGPointMake(NSMidX(frame), screenTop - NSMidY(frame)));
            CGAssociateMouseAndMouseCursorPosition(false);
            [NSCursor hide];
        } else {
            CGAssociateMouseAndMouseCursorPosition(true);
            [NSCursor unhide];
        }
    }

    void SetTitle(const char* title) override { window_.title = [NSString stringWithUTF8String:title]; }

    void InjectKey(int key, bool down) override
    {
        unichar c = key == kKeyUp ? NSUpArrowFunctionKey : (key == kKeyDown ? NSDownArrowFunctionKey : static_cast<unichar>(key));
        NSString* chars = [NSString stringWithCharacters:&c length:1];
        unsigned short code = kNoKeyCode; // the physical key that gives this character, if any
        for (unsigned short i = 0; i < 128; ++i) {
            if (kKeyForCode[i] == c) code = i;
        }
        {
            NSEvent* event = [NSEvent keyEventWithType:(down ? NSEventTypeKeyDown : NSEventTypeKeyUp)
                                              location:NSZeroPoint
                                         modifierFlags:0
                                             timestamp:NSProcessInfo.processInfo.systemUptime
                                          windowNumber:window_.windowNumber
                                               context:nil
                                            characters:chars
                           charactersIgnoringModifiers:chars
                                             isARepeat:NO
                                               keyCode:code];
            [NSApp postEvent:event atStart:NO];
        }
    }

    void DrawableSize(uint32_t& width, uint32_t& height) const override
    {
        width = width_;
        height = height_;
    }

private:
    void MenuKey(unichar c)
    {
        const int rows = static_cast<int>(menuRows_.count);
        if (c == kKeyEscape) {
            CloseMenu();
        } else if (rows == 0) {
            return;
        } else if (c == NSUpArrowFunctionKey || c == 'w') {
            menuSelected_ = (menuSelected_ + rows - 1) % rows;
            HighlightMenuRow();
        } else if (c == NSDownArrowFunctionKey || c == 's') {
            menuSelected_ = (menuSelected_ + 1) % rows;
            HighlightMenuRow();
        } else if (c == kKeyReturn || c == NSEnterCharacter || c == ' ') {
            menuTarget_->chosen = menuSelected_;
        } else if (c >= '1' && c < '1' + rows) {
            menuTarget_->chosen = c - '1';
        }
    }

    void HighlightMenuRow()
    {
        for (NSUInteger i = 0; i < menuRows_.count; ++i) {
            NSButton* row = menuRows_[i];
            bool on = static_cast<int>(i) == menuSelected_;
            row.layer.backgroundColor = on ? [NSColor.controlAccentColor colorWithAlphaComponent:0.85].CGColor : NSColor.clearColor.CGColor;
        }
    }

    void UpdateDrawableSize()
    {
        NSSize size = [view_ convertSizeToBacking:view_.bounds.size];
        uint32_t w = size.width < 1 ? 1 : static_cast<uint32_t>(size.width);
        uint32_t h = size.height < 1 ? 1 : static_cast<uint32_t>(size.height);
        if (w == width_ && h == height_) return;
        width_ = w;
        height_ = h;
        CAMetalLayer* layer = (CAMetalLayer*)view_.layer;
        layer.contentsScale = window_.backingScaleFactor;
        layer.drawableSize = CGSizeMake(w, h);
    }

    NSWindow* window_ = nil;
    EmberView* view_ = nil;
    EmberWindowDelegate* delegate_ = nil;
    NSView* menu_ = nil; // the open menu's panel, or nil
    NSMutableArray<NSButton*>* menuRows_ = nil;
    EmberMenuTarget* menuTarget_ = nil;
    int menuSelected_ = 0;
    int menuChoice_ = -1;
    bool mouseCaptured_ = false;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
};

} // namespace

std::unique_ptr<Window> Window::Create(const char* title, uint32_t width, uint32_t height)
{
    return std::make_unique<WindowMac>(title, width, height);
}

} // namespace ember
