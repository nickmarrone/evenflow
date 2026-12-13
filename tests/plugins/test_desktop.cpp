// SPDX-License-Identifier: AGPL-3.0-or-later

#include "test_desktop.hpp"

#ifdef __linux__

#include "../support/xvfb.hpp"
#include "host/scoped_log.hpp"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <optional>
#include <stdexcept>

namespace evenflow::test {

namespace {

namespace tp = evenflow::test_plugins;

// A variable that has another value, or none, for now.
class Changed {
public:
    Changed(const char* name, const std::optional<std::string>& value) : name_(name)
    {
        if (const char* const old = std::getenv(name); old != nullptr) {
            old_ = old;
        }
        put(value);
    }
    ~Changed() { put(old_); }
    Changed(const Changed&) = delete;
    Changed& operator=(const Changed&) = delete;

private:
    void put(const std::optional<std::string>& value)
    {
        value ? tp::set_environment(name_, *value) : tp::clear_environment(name_);
    }
    const char* name_;
    std::optional<std::string> old_;
};

} // namespace

struct TestDesktop::Impl {
    explicit Impl(const std::string& program)
        : server(program, 1024, 768), x11("DISPLAY", server.display()), wayland("WAYLAND_DISPLAY", std::nullopt),
          display(XOpenDisplay(server.display().c_str()))
    {
        if (display == nullptr) {
            throw std::runtime_error("no connection to Xvfb");
        }
        // A window may go while it is being looked at.
        XSetErrorHandler([](::Display*, XErrorEvent*) { return 0; });
    }
    ~Impl() { XCloseDisplay(display); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    [[nodiscard]] Atom atom(const char* name) const { return XInternAtom(display, name, False); }

    [[nodiscard]] std::string title_of(::Window window) const
    {
        Atom type = 0;
        int format = 0;
        unsigned long count = 0;
        unsigned long left = 0;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(display, window, atom("_NET_WM_NAME"), 0, 256, False,
                               atom("UTF8_STRING"), &type, &format, &count, &left, &data) != Success
            || data == nullptr) {
            return {};
        }
        std::string title(reinterpret_cast<const char*>(data), count);
        XFree(data);
        return title;
    }

    support::Xvfb server;
    Changed x11;
    Changed wayland;
    ::Display* display;
};

TestDesktop::TestDesktop()
{
    const std::string program = support::Xvfb::find();
    if (program.empty()) {
        SKIP("no Xvfb for the plugin editors' windows");
    }
    impl_ = std::make_unique<Impl>(program);
}

TestDesktop::~TestDesktop() = default;

TestDesktop::Window TestDesktop::find(const std::string& title) const
{
    ::Display* const display = impl_->display;
    ::Window root = 0;
    ::Window parent = 0;
    ::Window* children = nullptr;
    unsigned int count = 0;
    Window found;
    // No window manager here puts them into frames.
    if (XQueryTree(display, DefaultRootWindow(display), &root, &parent, &children, &count) == 0) {
        return found;
    }
    for (unsigned int n = 0; n < count && found.id == 0; ++n) {
        XWindowAttributes attributes{};
        if (impl_->title_of(children[n]) != title
            || XGetWindowAttributes(display, children[n], &attributes) == 0) {
            continue;
        }
        ::Window above = 0;
        (void)XGetTransientForHint(display, children[n], &above);
        found = {.id = children[n],
                 .mapped = attributes.map_state == IsViewable,
                 .width = static_cast<std::uint32_t>(attributes.width),
                 .height = static_cast<std::uint32_t>(attributes.height),
                 .above = above};
    }
    if (children != nullptr) {
        XFree(children);
    }
    return found;
}

std::uint64_t TestDesktop::make_window()
{
    ::Display* const display = impl_->display;
    const ::Window window =
        XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 64, 64, 0, 0, 0);
    XSync(display, False);
    return window;
}

void TestDesktop::ask_to_close(std::uint64_t window)
{
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = window;
    event.xclient.message_type = impl_->atom("WM_PROTOCOLS");
    event.xclient.format = 32;
    event.xclient.data.l[0] = static_cast<long>(impl_->atom("WM_DELETE_WINDOW"));
    XSendEvent(impl_->display, window, False, NoEventMask, &event);
    XSync(impl_->display, False);
}

void TestDesktop::resize(std::uint64_t window, std::uint32_t width, std::uint32_t height)
{
    XResizeWindow(impl_->display, window, width, height);
    XSync(impl_->display, False);
}

} // namespace evenflow::test

#else

namespace evenflow::test {

struct TestDesktop::Impl {};

TestDesktop::TestDesktop() = default;
TestDesktop::~TestDesktop() = default;

} // namespace evenflow::test

#endif
