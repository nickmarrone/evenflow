// SPDX-License-Identifier: AGPL-3.0-or-later

#pragma once

#include <chrono>
#include <thread>

namespace evenflow::test {

// Waits for `done` to be true, as long as it takes up to a generous limit,
// and says whether it was. For conditions that come from another thread.
template <class Done>
[[nodiscard]] bool wait_until(Done&& done, std::chrono::seconds limit = std::chrono::seconds(120))
{
    const auto give_up = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= give_up) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

} // namespace evenflow::test
