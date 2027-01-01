// SPDX-License-Identifier: AGPL-3.0-or-later

#include "desktop.hpp"

#include "../support/processes.hpp"
#include "../support/xvfb.hpp"
#include "png_writer.hpp"

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <dlfcn.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace evenflow::test::ui {

namespace {

using support::HarnessError;
using support::Unavailable;

// libXtst, which makes the events. Loaded by hand: its headers are in a package
// few machines have, and without the library the tests skip.
class XTest {
public:
    XTest() : library_(::dlopen("libXtst.so.6", RTLD_NOW | RTLD_LOCAL))
    {
        if (library_ == nullptr) {
            throw Unavailable("libXtst is not installed");
        }
        find(key, "XTestFakeKeyEvent");
        find(button, "XTestFakeButtonEvent");
        find(motion, "XTestFakeMotionEvent");
    }
    // The library stays loaded: Xlib keeps what it registered with a display.

    int (*key)(::Display*, unsigned int code, Bool down, unsigned long delay) = nullptr;
    int (*button)(::Display*, unsigned int button, Bool down, unsigned long delay) = nullptr;
    int (*motion)(::Display*, int screen, int x, int y, unsigned long delay) = nullptr;

private:
    template <class Function>
    void find(Function& function, const char* name)
    {
        function = reinterpret_cast<Function>(::dlsym(library_, name));
        if (function == nullptr) {
            throw Unavailable(std::string("libXtst has no ") + name);
        }
    }
    void* library_;
};

std::string find_xvfb()
{
    std::string program = support::Xvfb::find();
    if (program.empty()) {
        throw Unavailable("no Xvfb on the PATH, nor one named by EVENFLOW_XVFB");
    }
    return program;
}

} // namespace

struct Desktop::Impl {
    explicit Impl(int scale)
        : width(scale > 1 ? 2500 * scale : 3000),
          height(scale > 1 ? 1000 * scale : 1100),
          server(find_xvfb(), width, height),
          display(XOpenDisplay(server.display().c_str()))
    {
        if (display == nullptr) {
            throw HarnessError("no connection to Xvfb");
        }
        // A window may go while it is being looked at.
        XSetErrorHandler([](::Display*, XErrorEvent*) { return 0; });
        if (scale > 1) {
            tell_scale(scale);
        }
        // On many keyboards Alt is Meta while Shift is held. Here it always is, whatever
        // layouts the machine has.
        KeySym alt[] = {XK_Alt_L, XK_Meta_L};
        XChangeKeyboardMapping(display, XKeysymToKeycode(display, XK_Alt_L), 2, alt, 1);
        XSync(display, False);
    }
    ~Impl() { XCloseDisplay(display); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    [[nodiscard]] Atom atom(const char* name) const { return XInternAtom(display, name, False); }
    [[nodiscard]] ::Window root() const { return DefaultRootWindow(display); }

    [[nodiscard]] std::string title_of(::Window window) const
    {
        Atom type = 0;
        int format = 0;
        unsigned long count = 0;
        unsigned long left = 0;
        unsigned char* data = nullptr;
        // JUCE sets no other property; the text is UTF-8 whatever it is called.
        if (XGetWindowProperty(display, window, XA_WM_NAME, 0, 256, False, AnyPropertyType, &type,
                               &format, &count, &left, &data) != Success
            || data == nullptr) {
            return {};
        }
        std::string title(reinterpret_cast<const char*>(data), count);
        XFree(data);
        return title;
    }

    [[nodiscard]] KeyCode code_of(const std::string& name) const
    {
        const KeySym symbol = XStringToKeysym(name.c_str());
        const KeyCode code = symbol == NoSymbol ? KeyCode{0} : XKeysymToKeycode(display, symbol);
        if (code == 0) {
            throw HarnessError("no key makes " + name);
        }
        return code;
    }
    void key(KeyCode code, bool down)
    {
        xtest.key(display, code, down ? True : False, 0);
        XSync(display, False);
    }

    // As a desktop's settings daemon does, by the XSETTINGS protocol.
    void tell_scale(int scale)
    {
        const std::string name = "Gdk/WindowScalingFactor";
        std::string settings;
        const auto number = [&settings](std::uint32_t value) {
            for (int byte = 0; byte < 4; ++byte, value >>= 8U) {
                settings += static_cast<char>(value & 0xffU);
            }
        };
        number(0); // least significant byte first
        number(1); // how often they changed
        number(1); // how many there are
        settings += '\0'; // a whole number
        settings += '\0';
        settings += static_cast<char>(name.size());
        settings += '\0';
        settings += name;
        settings.append((4 - name.size() % 4) % 4, '\0');
        number(1); // when it last changed
        number(static_cast<std::uint32_t>(scale));
        const ::Window owner = XCreateSimpleWindow(display, root(), 0, 0, 1, 1, 0, 0, 0);
        const Atom property = atom("_XSETTINGS_SETTINGS");
        XChangeProperty(display, owner, property, property, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(settings.data()),
                        static_cast<int>(settings.size()));
        XSetSelectionOwner(display, atom("_XSETTINGS_S0"), owner, CurrentTime);
        XSync(display, False);
    }

    // The size of the screen.
    int width; // room for a whole chain
    int height;
    XTest xtest;
    support::Xvfb server;
    ::Display* display;
    std::vector<Window> seen; // the windows there were when the keyboard was last given
};

Desktop::Desktop(int scale) : impl_(std::make_unique<Impl>(scale)) {}
Desktop::~Desktop() = default;

const std::string& Desktop::display() const
{
    return impl_->server.display();
}

void Desktop::move_to(Point to)
{
    impl_->xtest.motion(impl_->display, -1, to.x, to.y, 0);
    XSync(impl_->display, False);
}

void Desktop::press(Button button)
{
    impl_->xtest.button(impl_->display, static_cast<unsigned int>(button), True, 0);
    XSync(impl_->display, False);
}

void Desktop::release(Button button)
{
    impl_->xtest.button(impl_->display, static_cast<unsigned int>(button), False, 0);
    XSync(impl_->display, False);
}

void Desktop::turn_wheel(bool up)
{
    // The wheel is X's buttons 4 and 5.
    const unsigned int button = up ? 4 : 5;
    impl_->xtest.button(impl_->display, button, True, 0);
    impl_->xtest.button(impl_->display, button, False, 0);
    XSync(impl_->display, False);
}

void Desktop::key_down(const std::string& name)
{
    impl_->key(impl_->code_of(name), true);
}

void Desktop::key_up(const std::string& name)
{
    impl_->key(impl_->code_of(name), false);
}

void Desktop::type(char character)
{
    // Latin-1 characters are their own keysyms.
    const auto symbol = static_cast<KeySym>(static_cast<unsigned char>(character));
    const KeyCode code = XKeysymToKeycode(impl_->display, symbol);
    if (code == 0) {
        throw HarnessError(std::string("no key types ") + character);
    }
    const bool shifted = XkbKeycodeToKeysym(impl_->display, code, 0, 0) != symbol;
    const KeyCode shift = XKeysymToKeycode(impl_->display, XK_Shift_L);
    if (shifted) {
        impl_->key(shift, true);
    }
    impl_->key(code, true);
    impl_->key(code, false);
    if (shifted) {
        impl_->key(shift, false);
    }
}

std::vector<Desktop::Window> Desktop::windows() const
{
    std::vector<Window> found;
    ::Window root = 0;
    ::Window parent = 0;
    ::Window* children = nullptr;
    unsigned int count = 0;
    if (XQueryTree(impl_->display, impl_->root(), &root, &parent, &children, &count) == 0) {
        return found;
    }
    for (unsigned int n = 0; n < count; ++n) {
        XWindowAttributes attributes{};
        if (XGetWindowAttributes(impl_->display, children[n], &attributes) != 0
            && attributes.map_state == IsViewable) {
            found.push_back({.id = children[n], .title = impl_->title_of(children[n])});
        }
    }
    if (children != nullptr) {
        XFree(children);
    }
    return found;
}

void Desktop::ask_to_close(std::uint64_t window)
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

void Desktop::move_window(std::uint64_t window, Point to)
{
    XMoveWindow(impl_->display, window, to.x, to.y);
    XSync(impl_->display, False);
}

void Desktop::resize_window(std::uint64_t window, Point size)
{
    XResizeWindow(impl_->display, window, static_cast<unsigned int>(size.x),
                  static_cast<unsigned int>(size.y));
    XSync(impl_->display, False);
}

bool Desktop::activate_window_at(Point at)
{
    const auto all = windows();
    impl_->seen = all;
    for (auto window = all.rbegin(); window != all.rend(); ++window) {
        XWindowAttributes area{};
        if (XGetWindowAttributes(impl_->display, window->id, &area) == 0 || at.x < area.x
            || at.y < area.y || at.x >= area.x + area.width || at.y >= area.y + area.height) {
            continue;
        }
        ::Window has = None;
        int revert = 0;
        XGetInputFocus(impl_->display, &has, &revert);
        // Menus have no title, and leave the keyboard where it is.
        if (!window->title.empty() && has != window->id) {
            XRaiseWindow(impl_->display, window->id);
            // As a window manager does, with the windows that stay above it.
            for (const Window& other : all) {
                ::Window below = None;
                if (XGetTransientForHint(impl_->display, other.id, &below) != 0
                    && below == window->id) {
                    XRaiseWindow(impl_->display, other.id);
                }
            }
            XSetInputFocus(impl_->display, window->id, RevertToPointerRoot, CurrentTime);
            XSync(impl_->display, False);
            return true;
        }
        return false;
    }
    return false;
}

void Desktop::give_keyboard_to_the_top()
{
    const auto all = windows();
    const auto give = [this](const Window& window) {
        XSetInputFocus(impl_->display, window.id, RevertToPointerRoot, CurrentTime);
        XSync(impl_->display, False);
    };
    const auto was_there = std::exchange(impl_->seen, all);
    for (auto window = all.rbegin(); window != all.rend(); ++window) {
        if (!window->title.empty()
            && std::ranges::find(was_there, window->id, &Window::id) == was_there.end()) {
            give(*window);
            return;
        }
    }
    ::Window has = None;
    int revert = 0;
    XGetInputFocus(impl_->display, &has, &revert);
    if (has != None && has != static_cast<::Window>(PointerRoot) && has != impl_->root()) {
        return;
    }
    for (auto window = all.rbegin(); window != all.rend(); ++window) {
        if (!window->title.empty()) {
            give(*window);
            return;
        }
    }
}

void Desktop::drop_file(const std::filesystem::path& file, Point at)
{
    // The XDND protocol, from the side of the program the file comes from.
    std::uint64_t target = 0;
    for (const Window& window : windows()) {
        XWindowAttributes area{};
        if (!window.title.empty() && XGetWindowAttributes(impl_->display, window.id, &area) != 0
            && at.x >= area.x && at.y >= area.y && at.x < area.x + area.width
            && at.y < area.y + area.height) {
            target = window.id;
        }
    }
    if (target == 0) {
        throw HarnessError("there is no window to drop the file on");
    }
    const ::Window source =
        XCreateSimpleWindow(impl_->display, impl_->root(), 0, 0, 1, 1, 0, 0, 0);
    const Atom selection = impl_->atom("XdndSelection");
    const Atom uris = impl_->atom("text/uri-list");
    XSetSelectionOwner(impl_->display, selection, source, CurrentTime);
    const auto tell = [&](const char* what, long one, long two, long three, long four) {
        XEvent event{};
        event.xclient.type = ClientMessage;
        event.xclient.window = target;
        event.xclient.message_type = impl_->atom(what);
        event.xclient.format = 32;
        event.xclient.data.l[0] = static_cast<long>(source);
        event.xclient.data.l[1] = one;
        event.xclient.data.l[2] = two;
        event.xclient.data.l[3] = three;
        event.xclient.data.l[4] = four;
        XSendEvent(impl_->display, target, False, NoEventMask, &event);
        XSync(impl_->display, False);
    };
    constexpr long version = 3; // the newest JUCE takes
    move_to(at);
    tell("XdndEnter", version << 24, static_cast<long>(uris), 0, 0);
    tell("XdndPosition", 0, (static_cast<long>(at.x) << 16) | at.y, CurrentTime,
         static_cast<long>(impl_->atom("XdndActionCopy")));
    bool dropped = false;
    const std::string list = "file://" + file.string() + "\r\n";
    const bool taken = support::wait_until(
        [&] {
            bool finished = false;
            while (XPending(impl_->display) > 0) {
                XEvent event{};
                XNextEvent(impl_->display, &event);
                if (event.type == SelectionRequest) {
                    const XSelectionRequestEvent& asked = event.xselectionrequest;
                    XChangeProperty(impl_->display, asked.requestor, asked.property, asked.target,
                                    8, PropModeReplace,
                                    reinterpret_cast<const unsigned char*>(list.data()),
                                    static_cast<int>(list.size()));
                    XEvent answer{};
                    answer.xselection.type = SelectionNotify;
                    answer.xselection.requestor = asked.requestor;
                    answer.xselection.selection = asked.selection;
                    answer.xselection.target = asked.target;
                    answer.xselection.property = asked.property;
                    answer.xselection.time = asked.time;
                    XSendEvent(impl_->display, asked.requestor, False, NoEventMask, &answer);
                    XSync(impl_->display, False);
                } else if (event.type == ClientMessage
                           && event.xclient.message_type == impl_->atom("XdndStatus") && !dropped) {
                    dropped = true;
                    tell("XdndDrop", 0, CurrentTime, 0, 0);
                } else if (event.type == ClientMessage
                           && event.xclient.message_type == impl_->atom("XdndFinished")) {
                    finished = true;
                }
            }
            return finished;
        },
        std::chrono::seconds(5));
    XDestroyWindow(impl_->display, source);
    XSync(impl_->display, False);
    if (!taken) {
        throw HarnessError("the window took no notice of the file");
    }
}

std::string Desktop::colour_at(Point at) const
{
    XImage* const image =
        XGetImage(impl_->display, impl_->root(), at.x, at.y, 1, 1, AllPlanes, ZPixmap);
    if (image == nullptr) {
        throw HarnessError("the screen cannot be read");
    }
    const unsigned long pixel = XGetPixel(image, 0, 0) & 0xffffffUL;
    XDestroyImage(image);
    std::string digits;
    for (unsigned int shift = 24; shift > 0; shift -= 4) {
        digits.push_back("0123456789abcdef"[pixel >> (shift - 4) & 0xfU]);
    }
    return digits;
}

void Desktop::save_picture(const std::filesystem::path& file) const
{
    const int width = impl_->width;
    const int height = impl_->height;
    XImage* const image =
        XGetImage(impl_->display, impl_->root(), 0, 0, static_cast<unsigned int>(width),
                  static_cast<unsigned int>(height), AllPlanes, ZPixmap);
    if (image == nullptr) {
        throw HarnessError("the screen cannot be read");
    }
    std::vector<std::uint8_t> rgb;
    rgb.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const unsigned long pixel = XGetPixel(image, x, y);
            rgb.push_back(static_cast<std::uint8_t>(pixel >> 16U));
            rgb.push_back(static_cast<std::uint8_t>(pixel >> 8U));
            rgb.push_back(static_cast<std::uint8_t>(pixel));
        }
    }
    XDestroyImage(image);
    write_png(file, width, height, rgb);
}

} // namespace evenflow::test::ui
