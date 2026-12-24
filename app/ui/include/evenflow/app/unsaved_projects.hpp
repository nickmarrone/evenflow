// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <filesystem>
#include <functional>
#include <utility>
#include <vector>

namespace evenflow::app {

// The folders of Projects that were never saved, in one of Evenflow's own (REC-28). Each keeps
// what is imported and recorded until the first save, and after a crash until the user has
// said what to do with it.
class UnsavedProjects {
public:
    explicit UnsavedProjects(std::filesystem::path root) : root_(std::move(root)) {}

    // Claims a folder for this run of the app, before it is there: false if another run has it.
    // Two runs may look here at the same moment.
    using Claim = std::function<bool(const std::filesystem::path&)>;

    // Makes the folder for a new one. Throws std::filesystem::filesystem_error if it cannot.
    [[nodiscard]] std::filesystem::path make(const Claim& claim) const;

    // Those that a crash has left and that can be opened again, the latest first. One that
    // nothing was recorded in is removed. `free` says whether no other run has it.
    [[nodiscard]] std::vector<std::filesystem::path> left_over(const Claim& free) const;

private:
    std::filesystem::path root_;
};

} // namespace evenflow::app
