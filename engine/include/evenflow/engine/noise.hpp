// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Noise (TOOL-60): a kind of module (modulator.hpp).

#include <evenflow/engine/cv_tool.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>

namespace evenflow::engine {

// White noise from -5 to +5 V: another value on every frame, each as likely as the others. It
// is the same each time the Project is played from the start (TOOL-7).
struct Noise {
    static constexpr int max_sequence = std::numeric_limits<int>::max();

    // Which of the sequences its id gives it it plays; reseeding picks another (RND-8).
    int sequence = 0;

    template <typename Self, typename Settings>
    static void describe(Self& noise, Settings& settings)
    {
        settings.whole("sequence", noise.sequence, 0, max_sequence);
    }

    [[nodiscard]] std::span<const EffectSetting> settings() const noexcept { return {}; }
    [[nodiscard]] std::size_t output_count() const noexcept { return 1; }
    [[nodiscard]] std::string output_name(std::size_t) const { return {}; }
    [[nodiscard]] static constexpr bool one_way(std::size_t) noexcept { return false; }
    [[nodiscard]] std::unique_ptr<CvModule> module(std::uint64_t seed) const;

    friend bool operator==(const Noise&, const Noise&) = default;
};
void check_settings(const Noise& noise);

} // namespace evenflow::engine
