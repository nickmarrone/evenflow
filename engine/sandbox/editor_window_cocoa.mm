// SPDX-License-Identifier: AGPL-3.0-or-later

// Editor windows under macOS. Compiled with automatic reference counting.

#include "editor_window.hpp"

#import <Cocoa/Cocoa.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

// What a window tells of its user.
@interface EvenflowEditorDelegate : NSObject <NSWindowDelegate>
@property(nonatomic) BOOL wantsToClose;
@property(nonatomic) BOOL resized;
@end

@implementation EvenflowEditorDelegate
- (BOOL)windowShouldClose:(NSWindow*)sender
{
    (void)sender;
    self.wantsToClose = YES;
    return NO;
}
- (void)windowDidResize:(NSNotification*)notification
{
    (void)notification;
    self.resized = YES;
}
@end

namespace evenflow::sandbox {

namespace {

NSString* text_of(const std::string& text)
{
    NSString* const result = [NSString stringWithUTF8String:text.c_str()];
    return result != nil ? result : @"";
}

NSSize size_of(WindowSize size)
{
    return NSMakeSize(static_cast<CGFloat>(size.width), static_cast<CGFloat>(size.height));
}

class CocoaWindow final : public EditorWindow {
public:
    CocoaWindow(WindowSize size, const std::string& title) : size_(size)
    {
        const NSSize inside = size_of(size);
        const NSRect area = NSMakeRect(0, 0, inside.width, inside.height);
        window_ = [[NSWindow alloc] initWithContentRect:area
                                              styleMask:fixed_style
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
        if (window_ == nil) {
            throw std::runtime_error("cannot make a window for the editor");
        }
        window_.releasedWhenClosed = NO;
        delegate_ = [[EvenflowEditorDelegate alloc] init];
        window_.delegate = delegate_;
        view_ = [[NSView alloc] initWithFrame:area];
        window_.contentView = view_;
        set_title(title);
        [window_ center];
    }

    ~CocoaWindow() override
    {
        window_.delegate = nil;
        [window_ close];
    }

    [[nodiscard]] std::uintptr_t handle() const override
    {
        return reinterpret_cast<std::uintptr_t>((__bridge void*)view_);
    }

    void set_title(const std::string& title) override { window_.title = text_of(title); }

    void resize(WindowSize size) override
    {
        size_ = size;
        // It grows downwards, as elsewhere.
        const NSRect before = window_.frame;
        [window_ setContentSize:size_of(size)];
        const NSRect after = window_.frame;
        [window_ setFrameTopLeftPoint:NSMakePoint(after.origin.x, NSMaxY(before))];
        delegate_.resized = NO;
    }

    void set_resizable(bool resizable) override
    {
        window_.styleMask = resizable ? (fixed_style | NSWindowStyleMaskResizable) : fixed_style;
    }

    void show() override
    {
        [NSApp activateIgnoringOtherApps:YES];
        [window_ makeKeyAndOrderFront:nil];
    }

    void hide() override { [window_ orderOut:nil]; }

    [[nodiscard]] bool take_close() override
    {
        const bool wants = delegate_.wantsToClose == YES;
        delegate_.wantsToClose = NO;
        return wants;
    }

    [[nodiscard]] std::optional<WindowSize> take_size() override
    {
        if (delegate_.resized == NO) {
            return std::nullopt;
        }
        delegate_.resized = NO;
        const NSSize inside = view_.frame.size;
        const WindowSize size{static_cast<std::uint32_t>(std::max(inside.width, 1.0)),
                              static_cast<std::uint32_t>(std::max(inside.height, 1.0))};
        if (size == size_) {
            return std::nullopt;
        }
        size_ = size;
        return size;
    }

private:
    static constexpr NSWindowStyleMask fixed_style =
        NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable;

    NSWindow* window_ = nil;
    NSView* view_ = nil;
    EvenflowEditorDelegate* delegate_ = nil;
    WindowSize size_;
};

class CocoaSystem final : public WindowSystem {
public:
    explicit CocoaSystem(std::function<void()> tick) : tick_(std::move(tick)) {}

    ~CocoaSystem() override { [timer_ invalidate]; }

    std::unique_ptr<EditorWindow> make(WindowSize size, const std::string& title,
                                       std::uint64_t) override
    {
        @autoreleasepool {
            start();
            return std::make_unique<CocoaWindow>(size, title);
        }
    }

    double scale() override { return 1.0; }

    void pump() override
    {
        @autoreleasepool {
            if (timer_ == nil) {
                // No window yet: only what plugins wait for on the main thread.
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, false);
                return;
            }
            for (int n = 0; n < 200; ++n) {
                NSEvent* const event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                          untilDate:[NSDate distantPast]
                                                             inMode:NSDefaultRunLoopMode
                                                            dequeue:YES];
                if (event == nil) {
                    break;
                }
                [NSApp sendEvent:event];
            }
            [NSApp updateWindows];
        }
    }

private:
    // Makes this process one that shows windows, with no icon in the Dock.
    void start()
    {
        if (timer_ != nil) {
            return;
        }
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        timer_ = [NSTimer timerWithTimeInterval:0.01
                                        repeats:YES
                                          block:^(NSTimer*) {
                                            tick_();
                                          }];
        // Those of a menu and of dragging a window too.
        [NSRunLoop.mainRunLoop addTimer:timer_ forMode:NSRunLoopCommonModes];
    }

    std::function<void()> tick_;
    NSTimer* timer_ = nil;
};

} // namespace

std::unique_ptr<WindowSystem> make_window_system(std::function<void()> tick)
{
    return std::make_unique<CocoaSystem>(std::move(tick));
}

} // namespace evenflow::sandbox
