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

namespace ember {
namespace {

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

        [window_ center];
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view_];
        [NSApp finishLaunching];
        [NSApp activateIgnoringOtherApps:YES];

        UpdateDrawableSize();
    }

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
                NSString* chars = event.charactersIgnoringModifiers;
                if (chars.length > 0) {
                    unichar c = [chars characterAtIndex:0];
                    if (c < 256) {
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
            case NSEventTypeLeftMouseDragged:
                input_.mouseDeltaX += static_cast<float>(event.deltaX);
                input_.mouseDeltaY += static_cast<float>(event.deltaY);
                break;
            case NSEventTypeScrollWheel:
                input_.scroll += static_cast<float>(event.scrollingDeltaY);
                break;
            default:
                break;
            }
            [NSApp sendEvent:event];
        }

        if (input_.keysPressed[27]) delegate_->closed = true;
        UpdateDrawableSize();
        return !delegate_->closed;
    }

    void* NativeLayer() const override { return (__bridge void*)view_.layer; }

    void DrawableSize(uint32_t& width, uint32_t& height) const override
    {
        width = width_;
        height = height_;
    }

private:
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
    uint32_t width_ = 0;
    uint32_t height_ = 0;
};

} // namespace

std::unique_ptr<Window> Window::Create(const char* title, uint32_t width, uint32_t height)
{
    return std::make_unique<WindowMac>(title, width, height);
}

} // namespace ember
