// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/copied_clips.hpp>

namespace evenflow::app {

std::size_t CopiedClips::count() const noexcept
{
    std::size_t all = 0;
    for (const Row& row : rows) {
        all += row.clips.size();
    }
    return all;
}

std::string left_out(std::size_t clips)
{
    if (clips == 0) {
        return {};
    }
    return (clips == 1 ? std::string("1 clip was") : std::to_string(clips) + " clips were")
           + " left out: there is no track of the kind below.";
}

} // namespace evenflow::app
