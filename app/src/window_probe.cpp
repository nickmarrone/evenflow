// SPDX-License-Identifier: AGPL-3.0-or-later

#include "window_probe.hpp"

#include "one_off.hpp"
#include "painted_parts.hpp"
#include "queued_input.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <juce_events/native/juce_EventLoopInternal_linux.h>

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

namespace {

juce::String role_name(juce::AccessibilityRole role)
{
    using Role = juce::AccessibilityRole;
    switch (role) {
    case Role::button: return "button";
    case Role::toggleButton: return "toggle";
    case Role::radioButton: return "radio";
    case Role::comboBox: return "choice";
    case Role::image: return "image";
    case Role::slider: return "slider";
    case Role::label: return "label";
    case Role::staticText: return "text";
    case Role::editableText: return "editor";
    case Role::menuItem: return "menu item";
    case Role::menuBar: return "menu bar";
    case Role::popupMenu: return "menu";
    case Role::table: return "table";
    case Role::tableHeader: return "table header";
    case Role::column: return "column";
    case Role::row: return "row";
    case Role::cell: return "cell";
    case Role::hyperlink: return "link";
    case Role::list: return "list";
    case Role::listItem: return "list item";
    case Role::tree: return "tree";
    case Role::treeItem: return "tree item";
    case Role::progressBar: return "progress";
    case Role::group: return "group";
    case Role::dialogWindow: return "dialog";
    case Role::window: return "window";
    case Role::scrollBar: return "scroll bar";
    case Role::tooltip: return "tooltip";
    case Role::splashScreen: return "splash";
    case Role::ignored: return "ignored";
    case Role::unspecified: break;
    }
    return "component";
}

juce::String escaped(const juce::String& text)
{
    return text.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "");
}

struct Line {
    int depth = 0;
    juce::String role;
    juce::String name;
    juce::String value;
    juce::String flags;
    juce::Rectangle<int> bounds;
    juce::String tip;
    juce::String colour;
    bool out_of_use = false;

    void write(juce::MemoryOutputStream& out) const
    {
        // The mouse works in the display's pixels.
        const auto pixels = juce::Desktop::getInstance().getDisplays().logicalToPhysical(bounds);
        out << depth << '\t' << escaped(role) << '\t' << escaped(name) << '\t' << escaped(value)
            << '\t' << flags << '\t' << pixels.getX() << '\t' << pixels.getY() << '\t'
            << pixels.getWidth() << '\t' << pixels.getHeight() << '\t' << escaped(tip) << '\t' << colour
            << '\n';
    }
};

// The part of `area`, in `component`'s coordinates, that no parent cuts off, on
// the screen, in JUCE's points.
juce::Rectangle<int> in_sight(const juce::Component& component, juce::Rectangle<int> area)
{
    const juce::Component* at = &component;
    while (at != nullptr) {
        area = area.getIntersection(at->getLocalBounds());
        const juce::Component* const parent = at->getParentComponent();
        area = parent != nullptr ? parent->getLocalArea(at, area) : at->localAreaToGlobal(area);
        at = parent;
    }
    return area;
}

bool covered(const juce::Component& component, juce::Rectangle<int> seen)
{
    // What lets clicks through leaves them to its parent.
    bool itself = true;
    bool children = true;
    component.getInterceptsMouseClicks(itself, children);
    if (!itself && !children && component.getParentComponent() != nullptr) {
        return covered(*component.getParentComponent(), seen);
    }
    const auto* const hit = juce::Desktop::getInstance().findComponentAt(seen.getCentre());
    return hit != &component && !component.isParentOf(hit);
}

// What a component says, as a screen reader would hear it.
void describe(juce::Component& component, Line& line)
{
    line.role = "component";
    line.name = component.getTitle();
    if (auto* const handler = component.getAccessibilityHandler()) {
        line.role = role_name(handler->getRole());
        if (line.name.isEmpty()) {
            line.name = handler->getTitle();
        }
        if (const auto* const value = handler->getValueInterface()) {
            line.value = value->getCurrentValueAsString();
        } else if (const auto* const text = handler->getTextInterface()) {
            line.value = text->getText({0, text->getTotalNumCharacters()});
        }
        const auto state = handler->getCurrentState();
        line.flags << (state.isChecked() ? "o" : "") << (state.isSelected() ? "s" : "");
    }
    if (const auto* const label = dynamic_cast<juce::Label*>(&component)) {
        line.value = label->getText();
    } else if (const auto* const button = dynamic_cast<juce::Button*>(&component)) {
        line.value = button->getButtonText();
        if (button->getToggleState() && !line.flags.contains("o")) {
            line.flags << "o";
        }
    }
    if (line.name.isEmpty()) {
        line.name = component.getName();
    }
    if (auto* const tip = dynamic_cast<juce::TooltipClient*>(&component)) {
        line.tip = tip->getTooltip();
    }
    // JUCE leaves a menu's disabled items out of what a screen reader finds.
    juce::Component* const parent = component.getParentComponent();
    const auto* const menu = parent != nullptr ? parent->getAccessibilityHandler() : nullptr;
    line.out_of_use = line.role == "ignored" && line.name.isNotEmpty() && menu != nullptr
                      && menu->getRole() == juce::AccessibilityRole::popupMenu;
    if (line.out_of_use) {
        line.role = role_name(juce::AccessibilityRole::menuItem);
    }
}

// Something to press, move, choose from or type in, and no part of one: a slider has
// buttons and a field of its own.
bool is_control(const juce::Component& component)
{
    for (const auto* at = component.getParentComponent(); at != nullptr; at = at->getParentComponent()) {
        if (dynamic_cast<const juce::Slider*>(at) != nullptr
            || dynamic_cast<const juce::ComboBox*>(at) != nullptr
            || dynamic_cast<const juce::ScrollBar*>(at) != nullptr) {
            return false;
        }
    }
    const auto* const editor = dynamic_cast<const juce::TextEditor*>(&component);
    return dynamic_cast<const juce::Button*>(&component) != nullptr
           || dynamic_cast<const juce::Slider*>(&component) != nullptr
           || dynamic_cast<const juce::ComboBox*>(&component) != nullptr
           || (editor != nullptr && !editor->isReadOnly());
}

// What Tab goes to in the window that is described (TEST-11).
using Reached = std::vector<juce::Component*>;

void describe_tree(juce::Component& component, int depth, const Reached& reached,
                   juce::MemoryOutputStream& out, bool keys_nowhere = false)
{
    if (!component.isVisible()) {
        return;
    }
    Line line;
    line.depth = depth;
    line.bounds = in_sight(component, component.getLocalBounds());
    if (line.bounds.isEmpty()) {
        return; // scrolled out of sight, or with no room
    }
    describe(component, line);
    const bool blocked = component.isCurrentlyBlockedByAnotherModalComponent();
    line.flags << (component.isEnabled() && !line.out_of_use ? "e" : "")
               << (component.hasKeyboardFocus(false) ? "f" : "")
               << (covered(component, line.bounds) ? "c" : "") << (blocked ? "b" : "")
               << (keys_nowhere ? "n" : "");
    if (is_control(component)) {
        const auto* const handler = component.getAccessibilityHandler();
        line.flags << (component.getTitle().isEmpty()
                               && (handler == nullptr || handler->getTitle().isEmpty())
                           ? "u"
                           : "")
                   << (component.isEnabled() && !blocked
                               && !component.hasKeyboardFocus(true)
                               && std::ranges::none_of(reached,
                                                       [&component](const juce::Component* each) {
                                                           return each == &component
                                                                  || component.isParentOf(each);
                                                       })
                           ? "x"
                           : "");
    }
    line.write(out);
    if (const auto* const painter = dynamic_cast<const PaintsParts*>(&component)) {
        for (const PaintedPart& part : painter->painted_parts()) {
            Line painted{.depth = depth + 1, .role = part.role, .name = part.name, .value = part.value,
                         .flags = {}, .bounds = in_sight(component, part.bounds), .tip = {},
                         .colour = part.colour ? part.colour->toDisplayString(false)
                                               : juce::String()};
            if (painted.bounds.isEmpty()) {
                continue;
            }
            painted.flags << (component.isEnabled() ? "e" : "") << (part.on ? "o" : "")
                          << (part.selected ? "s" : "") << (part.pending ? "p" : "")
                          << (covered(component, painted.bounds) ? "c" : "") << (blocked ? "b" : "");
            painted.write(out);
        }
    }
    for (auto* const child : component.getChildren()) {
        describe_tree(*child, depth + 1, reached, out);
    }
}

void send_all(int connection, const void* data, std::size_t size)
{
    const auto* from = static_cast<const char*>(data);
    while (size > 0) {
        const ssize_t sent = ::send(connection, from, size, MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent <= 0) {
            return; // whoever asked has gone
        }
        from += sent;
        size -= static_cast<std::size_t>(sent);
    }
}

} // namespace

struct WindowProbe::Impl {
    explicit Impl(std::string at) : path(std::move(at))
    {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (path.size() >= sizeof(address.sun_path)) {
            return;
        }
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
        listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (listener < 0) {
            return;
        }
        if (::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0
            || ::listen(listener, 4) != 0) {
            ::close(listener);
            listener = -1;
            return;
        }
        // On the message thread, where the components may be looked at.
        juce::LinuxEventLoop::registerFdCallback(listener, [this](int fd) {
            const int connection = ::accept4(fd, nullptr, nullptr, SOCK_CLOEXEC);
            if (connection < 0) {
                return;
            }
            // A test that stops reading, or asks nothing, does not hold the app up for long.
            const timeval most{.tv_sec = 2, .tv_usec = 0};
            (void)::setsockopt(connection, SOL_SOCKET, SO_SNDTIMEO, &most, sizeof(most));
            (void)::setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, &most, sizeof(most));
            answer(connection, question_of(connection));
        });
    }

    // What is asked, up to the end of its line.
    static std::string question_of(int connection)
    {
        std::string question;
        char letter = 0;
        while (question.size() < 16 && ::read(connection, &letter, 1) == 1 && letter != '\n') {
            question += letter;
        }
        return question;
    }

    static void tell(int connection, const juce::String& text)
    {
        send_all(connection, text.toRawUTF8(), text.getNumBytesAsUTF8());
        ::close(connection);
    }

    void answer(int connection, const std::string& question)
    {
        if (question == "handled") {
            handled.add(connection);
        } else if (question == "shown") {
            shown.add(connection);
        } else if (question == "pending") {
            tell(connection, pending());
        } else {
            tell(connection, everything());
        }
    }

    static juce::String everything()
    {
        juce::MemoryOutputStream description;
        auto& desktop = juce::Desktop::getInstance();
        for (int n = 0; n < desktop.getNumComponents(); ++n) {
            juce::Component& window = *desktop.getComponent(n);
            // Typing goes to this window, and to nothing in it. An open menu takes the keys
            // without having the focus.
            const auto* const peer = window.getPeer();
            const bool keys_nowhere = peer != nullptr && peer->isFocused()
                                      && juce::Component::getCurrentlyFocusedComponent() == nullptr
                                      && juce::Component::getNumCurrentlyModalComponents() == 0;
            describe_tree(window, 0, juce::KeyboardFocusTraverser().getAllComponents(&window),
                          description, keys_nowhere);
        }
        return description.toUTF8();
    }

    // Whether input, messages or timers wait for the message thread: all come to it through
    // files that it polls, but for what Xlib has read already.
    static bool something_waits()
    {
        std::vector<pollfd> files;
        for (const int file : juce::LinuxEventLoopInternal::getRegisteredFds()) {
            files.push_back({.fd = file, .events = POLLIN, .revents = 0});
        }
        return ::poll(files.data(), files.size(), 0) > 0 || QueuedInput::waits();
    }

    static int longest_refresh(const juce::Component& component)
    {
        if (!component.isVisible()) {
            return 0;
        }
        int longest = component.getProperties().getWithDefault(refresh_ms_property,
                                                               usual_refresh_ms);
        for (const auto* const child : component.getChildren()) {
            longest = std::max(longest, longest_refresh(*child));
        }
        return longest;
    }

    // JUCE lets its timers run in the order in which they are due: once this one has, so has
    // every one that looks anew within that time.
    void begin_refresh()
    {
        int longest = usual_refresh_ms;
        auto& desktop = juce::Desktop::getInstance();
        for (int n = 0; n < desktop.getNumComponents(); ++n) {
            longest = std::max(longest, longest_refresh(*desktop.getComponent(n)));
        }
        refreshed = false;
        refresh.startTimer(longest);
    }

    [[nodiscard]] juce::String pending() const
    {
        juce::StringArray names;
        if (something_waits()) {
            names.add("input or messages that wait");
        }
        for (const std::string& each : OneOff::coming()) {
            names.add(juce::String(each));
        }
        if (!refreshed) {
            names.add("the views look anew");
        }
        return names.joinIntoString(", ");
    }

    struct OnTimer final : juce::Timer {
        explicit OnTimer(std::function<void()> callback) : act(std::move(callback)) {}
        void timerCallback() override { act(); }
        std::function<void()> act;
    };

    // Those who wait for a moment at which a condition holds, looked for again and again.
    struct Waiting {
        Waiting(std::function<bool()> condition, std::function<juce::String()> answer)
            : holds(std::move(condition)), says(std::move(answer)), again([this] { look(); })
        {
        }
        ~Waiting()
        {
            for (const int connection : connections) {
                ::close(connection);
            }
        }
        Waiting(const Waiting&) = delete;
        Waiting& operator=(const Waiting&) = delete;
        Waiting(Waiting&&) = delete;
        Waiting& operator=(Waiting&&) = delete;
        void add(int connection)
        {
            connections.push_back(connection);
            again.startTimer(1);
        }
        void look()
        {
            if (!holds()) {
                return;
            }
            again.stopTimer();
            const juce::String text = says();
            for (const int connection : std::exchange(connections, {})) {
                tell(connection, text);
            }
        }
        std::function<bool()> holds;
        std::function<juce::String()> says;
        std::vector<int> connections;
        OnTimer again;
    };

    ~Impl()
    {
        if (listener >= 0) {
            juce::LinuxEventLoop::unregisterFdCallback(listener);
            ::close(listener);
            ::unlink(path.c_str());
        }
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    std::string path;
    int listener = -1;
    bool refreshed = true; // each view that is in sight, since a step was last handled
    OnTimer refresh{[this] {
        refresh.stopTimer();
        refreshed = true;
    }};
    Waiting handled{[] { return !something_waits() && OneOff::coming().empty(); },
                    [this] {
                        begin_refresh();
                        return juce::String("handled\n");
                    }};
    Waiting shown{[this] {
                      return refreshed && !something_waits() && OneOff::coming().empty();
                  },
                  [] { return juce::String("shown\n"); }};
};

WindowProbe::WindowProbe()
{
    if (const char* const path = std::getenv("EVENFLOW_WINDOW_PROBE"); path != nullptr) {
        impl_ = std::make_unique<Impl>(path);
    }
}

WindowProbe::~WindowProbe() = default;

} // namespace evenflow::app
