// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace evenflow::engine {

// The settings that a CV module has made of its inputs, kept for as long as those stand still:
// where the stretch begins and where it ends.
template <typename Kind>
struct CvKeptSettings {
    Kind from{};
    Kind to{};
    bool known = false;
};

} // namespace evenflow::engine
