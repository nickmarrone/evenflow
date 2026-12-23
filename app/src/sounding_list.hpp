// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"

#include <evenflow/app/perform_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// *Still sounding* (UI-105): what sounds though no clip plays it, and what would go on for
// ever, each with a button that clears it. As many as there is room for, and how many more.
//
// The model must outlive the list.
class SoundingList final : public juce::Component, public PaintsParts {
public:
    explicit SoundingList(PerformModel& model);
    ~SoundingList() override;
    SoundingList(const SoundingList&) = delete;
    SoundingList& operator=(const SoundingList&) = delete;
    SoundingList(SoundingList&&) = delete;
    SoundingList& operator=(SoundingList&&) = delete;

    // Looks what there is now, at the rate of the Grid's timer.
    void refresh();
    [[nodiscard]] bool empty() const noexcept { return shown_.empty(); }
    // Told why something was not cleared.
    std::function<void(const std::string&)> on_message;

    void paint(juce::Graphics& g) override;
    void resized() override;
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

private:
    // How many rows there is room for.
    [[nodiscard]] std::size_t room() const;
    [[nodiscard]] juce::Rectangle<int> row(std::size_t at) const;

    PerformModel& model_;
    std::vector<PerformModel::Still> shown_;
    std::vector<std::unique_ptr<juce::TextButton>> clear_; // one for each
    double last_ms_ = 0.0;
};

} // namespace evenflow::app
