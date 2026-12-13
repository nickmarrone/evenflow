// SPDX-License-Identifier: AGPL-3.0-or-later

// Editor windows under X11, or XWayland in a Wayland session (PLG-31).

#include "editor_window.hpp"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace evenflow::sandbox {

namespace {

class X11System;

class X11Window final : public EditorWindow {
public:
    X11Window(X11System& system, WindowSize size, const std::string& title, std::uint64_t owner);
    ~X11Window() override;

    [[nodiscard]] std::uintptr_t handle() const override { return window_; }
    void set_title(const std::string& title) override;
    void resize(WindowSize size) override;
    void set_resizable(bool resizable) override;
    void show() override;
    void hide() override;
    [[nodiscard]] bool take_close() override { return std::exchange(close_, false); }
    [[nodiscard]] std::optional<WindowSize> take_size() override
    {
        return std::exchange(new_size_, std::nullopt);
    }

    void handle_event(const XEvent& event);

private:
    void set_hints();

    X11System& system_;
    Window window_ = 0;
    WindowSize size_;
    bool resizable_ = false;
    bool shown_ = false;
    // Where the user had it when it was hidden.
    bool placed_ = false;
    int x_ = 0;
    int y_ = 0;
    bool close_ = false;
    std::optional<WindowSize> new_size_;
};

class X11System final : public WindowSystem {
public:
    ~X11System() override
    {
        if (display_ != nullptr) {
            XCloseDisplay(display_);
        }
    }

    std::unique_ptr<EditorWindow> make(WindowSize size, const std::string& title,
                                       std::uint64_t owner) override
    {
        connect();
        return std::make_unique<X11Window>(*this, size, title, owner);
    }

    double scale() override
    {
        connect();
        const char* const text = XGetDefault(display_, "Xft", "dpi");
        const double dpi = text != nullptr ? std::strtod(text, nullptr) : 0.0;
        return dpi > 0.0 ? std::clamp(dpi / 96.0, 0.5, 8.0) : 1.0;
    }

    void pump() override
    {
        while (display_ != nullptr && XPending(display_) > 0) {
            XEvent event;
            XNextEvent(display_, &event);
            const auto found = windows_.find(event.xany.window);
            if (found != windows_.end()) {
                found->second->handle_event(event);
            }
        }
    }

    [[nodiscard]] Display* display() const { return display_; }
    [[nodiscard]] Atom atom(const char* name) { return XInternAtom(display_, name, False); }
    void add(Window window, X11Window& editor) { windows_[window] = &editor; }
    void remove(Window window) { windows_.erase(window); }

private:
    // With the first editor, so that a Sandbox runs without a desktop until then.
    void connect()
    {
        if (display_ != nullptr) {
            return;
        }
        // Plugins may use Xlib from threads of their own.
        XInitThreads();
        display_ = XOpenDisplay(nullptr);
        if (display_ == nullptr) {
            throw std::runtime_error("there is no X11 display to show the editor on");
        }
        // Xlib ends the program on an error otherwise, and a plugin's window that is
        // gone a moment too early is one.
        XSetErrorHandler([](Display*, XErrorEvent*) { return 0; });
    }

    Display* display_ = nullptr;
    std::map<Window, X11Window*> windows_;
};

X11Window::X11Window(X11System& system, WindowSize size, const std::string& title,
                     std::uint64_t owner)
    : system_(system), size_(size)
{
    Display* const display = system_.display();
    const int screen = DefaultScreen(display);
    window_ = XCreateSimpleWindow(display, RootWindow(display, screen), 0, 0,
                                  std::max(size.width, 1u), std::max(size.height, 1u), 0, 0,
                                  BlackPixel(display, screen));
    system_.add(window_, *this);
    XSelectInput(display, window_, StructureNotifyMask);

    Atom closes = system_.atom("WM_DELETE_WINDOW");
    XSetWMProtocols(display, window_, &closes, 1);
    const auto process = static_cast<unsigned long>(getpid());
    XChangeProperty(display, window_, system_.atom("_NET_WM_PID"), XA_CARDINAL, 32,
                    PropModeReplace, reinterpret_cast<const unsigned char*>(&process), 1);
    char name[] = "plugin-editor";
    char group[] = "Evenflow";
    XClassHint hint{name, group};
    XSetClassHint(display, window_, &hint);
    if (owner != 0) {
        XSetTransientForHint(display, window_, static_cast<Window>(owner));
    }
    set_title(title);
    set_hints();
    // The plugin finds the window through a connection of its own.
    XSync(display, False);
}

X11Window::~X11Window()
{
    system_.remove(window_);
    XDestroyWindow(system_.display(), window_);
    XSync(system_.display(), False);
}

// This and the changes below wait for the X server to have made them, so that
// they are there for the app and the plugin, which have connections of their own.
void X11Window::set_title(const std::string& title)
{
    Display* const display = system_.display();
    // The older name, for a window manager that reads no other, is not for all text.
    XStoreName(display, window_, title.c_str());
    XChangeProperty(display, window_, system_.atom("_NET_WM_NAME"), system_.atom("UTF8_STRING"), 8,
                    PropModeReplace, reinterpret_cast<const unsigned char*>(title.data()),
                    static_cast<int>(title.size()));
    XSync(display, False);
}

void X11Window::set_hints()
{
    XSizeHints* const hints = XAllocSizeHints();
    if (hints == nullptr) {
        return;
    }
    if (!resizable_) {
        hints->flags |= PMinSize | PMaxSize;
        hints->min_width = hints->max_width = static_cast<int>(size_.width);
        hints->min_height = hints->max_height = static_cast<int>(size_.height);
    }
    if (placed_) {
        hints->flags |= USPosition;
        hints->x = x_;
        hints->y = y_;
    }
    XSetWMNormalHints(system_.display(), window_, hints);
    XFree(hints);
}

void X11Window::resize(WindowSize size)
{
    size.width = std::max(size.width, 1u);
    size.height = std::max(size.height, 1u);
    new_size_.reset();
    if (size == size_) {
        return;
    }
    size_ = size;
    set_hints();
    XResizeWindow(system_.display(), window_, size.width, size.height);
    XSync(system_.display(), False);
}

void X11Window::set_resizable(bool resizable)
{
    resizable_ = resizable;
    set_hints();
}

void X11Window::show()
{
    Display* const display = system_.display();
    if (!shown_) {
        shown_ = true;
        if (placed_) {
            set_hints();
            XMoveWindow(display, window_, x_, y_);
        }
        XMapRaised(display, window_);
    } else {
        // The window manager brings it to the front; without one, X does.
        XRaiseWindow(display, window_);
        XEvent event{};
        event.xclient.type = ClientMessage;
        event.xclient.window = window_;
        event.xclient.message_type = system_.atom("_NET_ACTIVE_WINDOW");
        event.xclient.format = 32;
        event.xclient.data.l[0] = 2; // the user asked for it
        event.xclient.data.l[1] = CurrentTime;
        XSendEvent(display, DefaultRootWindow(display), False,
                   SubstructureRedirectMask | SubstructureNotifyMask, &event);
    }
    XSync(display, False);
}

void X11Window::hide()
{
    if (!std::exchange(shown_, false)) {
        return;
    }
    Display* const display = system_.display();
    // Its place is that of its frame, if the window manager gave it one.
    Window frame = window_;
    for (;;) {
        Window root = 0;
        Window parent = 0;
        Window* children = nullptr;
        unsigned int count = 0;
        if (XQueryTree(display, frame, &root, &parent, &children, &count) == 0) {
            break;
        }
        if (children != nullptr) {
            XFree(children);
        }
        if (parent == root || parent == 0) {
            break;
        }
        frame = parent;
    }
    XWindowAttributes attributes{};
    if (XGetWindowAttributes(display, frame, &attributes) != 0) {
        placed_ = true;
        x_ = attributes.x;
        y_ = attributes.y;
    }
    XWithdrawWindow(display, window_, DefaultScreen(display));
    XSync(display, False);
}

void X11Window::handle_event(const XEvent& event)
{
    if (event.type == ConfigureNotify) {
        const WindowSize size{static_cast<std::uint32_t>(event.xconfigure.width),
                              static_cast<std::uint32_t>(event.xconfigure.height)};
        if (size != size_) {
            size_ = size;
            new_size_ = size;
        }
    } else if (event.type == ClientMessage
               && static_cast<Atom>(event.xclient.data.l[0]) == system_.atom("WM_DELETE_WINDOW")) {
        close_ = true;
    }
}

} // namespace

std::unique_ptr<WindowSystem> make_window_system(std::function<void()>)
{
    return std::make_unique<X11System>(); // whose pump() never stays
}

} // namespace evenflow::sandbox
