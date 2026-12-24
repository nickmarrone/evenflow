// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <vector>

namespace evenflow::engine {

// Turns CV down or over and moves it up or down (TOOL-8, TOOL-9): each channel puts out its
// input times its level, and its offset on top. The output after the last channel's is Mix,
// the sum of them all.
class CvAttenuverter final : public CvModule {
public:
    static constexpr std::size_t most_channels = 8;
    static constexpr double most_offset = 10.0; // in volts, either way

    enum Input : std::size_t { signal, level, offset, inputs }; // of each channel

    struct Channel {
        double level = 1.0;  // from -1 to +1
        double offset = 0.0; // in volts
    };

    // Throws std::invalid_argument unless there are 1 to 8 channels.
    explicit CvAttenuverter(std::size_t channels, CvRange range = cv_bipolar);

    [[nodiscard]] static constexpr std::size_t input(std::size_t channel, Input which) noexcept
    {
        return channel * inputs + which;
    }
    [[nodiscard]] static std::vector<double> settings_of(const std::vector<Channel>& channels);
    [[nodiscard]] std::size_t mix() const noexcept { return channels_; }

    [[nodiscard]] CvPorts ports() const noexcept override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;

private:
    std::size_t channels_;
    std::vector<CvInputPort> in_;
    std::vector<CvRange> out_;
};

} // namespace evenflow::engine
