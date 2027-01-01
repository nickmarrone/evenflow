// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <string>
#include <vector>

namespace evenflow::app {

// Something the window still does by itself a little later, set off by what its user did. It
// says so here, for the tests of the window: a step is not done before it is (window_probe.hpp).
// Message thread only.
class OneOff {
public:
    explicit OneOff(std::string what) : what_(std::move(what)) {}
    ~OneOff() { set(false); }
    OneOff(const OneOff&) = delete;
    OneOff& operator=(const OneOff&) = delete;
    OneOff(OneOff&&) = delete;
    OneOff& operator=(OneOff&&) = delete;

    void set(bool comes)
    {
        std::erase(all(), this);
        if (comes) {
            all().push_back(this);
        }
    }
    [[nodiscard]] static std::vector<std::string> coming()
    {
        std::vector<std::string> names;
        for (const OneOff* const each : all()) {
            names.push_back(each->what_);
        }
        return names;
    }

private:
    static std::vector<const OneOff*>& all()
    {
        static std::vector<const OneOff*> them;
        return them;
    }
    std::string what_;
};

// How long after a change a view can go on showing what was, where that is longer than a
// thirtieth of a second: it looks anew on a timer. For the tests of the window too.
inline constexpr int usual_refresh_ms = 34;
inline const juce::Identifier refresh_ms_property{"refreshMs"};

inline void set_refresh_ms(juce::Component& view, int ms)
{
    view.getProperties().set(refresh_ms_property, ms);
}

} // namespace evenflow::app
