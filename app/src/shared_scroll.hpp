// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace evenflow::app {

// The sideways scroll position that the Grid and the mixer share, so each
// strip stays under its column. Whoever scrolls sets it; every view that
// listens follows, clamping to its own width.
class SharedScroll {
public:
    class Listener {
    public:
        virtual ~Listener() = default;
        virtual void scroll_moved() = 0;
    };

    [[nodiscard]] int x() const noexcept { return x_; }

    void set_x(int x)
    {
        if (x == x_) {
            return;
        }
        x_ = x;
        for (Listener* listener : listeners_) {
            listener->scroll_moved();
        }
    }

    // The first Return in sight, which scroll apart from the tracks (UI-71).
    [[nodiscard]] std::size_t first_return() const noexcept { return first_return_; }

    void set_first_return(std::size_t first)
    {
        if (first == first_return_) {
            return;
        }
        first_return_ = first;
        for (Listener* listener : listeners_) {
            listener->scroll_moved();
        }
    }

    void add(Listener& listener) { listeners_.push_back(&listener); }
    void remove(Listener& listener)
    {
        listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), &listener),
                         listeners_.end());
    }

private:
    int x_ = 0;
    std::size_t first_return_ = 0;
    std::vector<Listener*> listeners_;
};

} // namespace evenflow::app
