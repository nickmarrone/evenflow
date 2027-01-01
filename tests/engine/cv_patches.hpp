// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Patches of CV modules for the tests, and what comes out of them.

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/cv_graph.hpp>
#include <evenflow/engine/module_kind.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::test {

using namespace evenflow::engine;

inline constexpr std::array<CvRange, 1> one_output{cv_bipolar};
inline constexpr std::array<CvInputPort, 1> one_input{};
inline constexpr std::array<CvInputPort, 1> one_gate{CvInputPort{.kind = CvInputKind::gate}};

// Its input, as it is.
class Through final : public CvModule {
public:
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.inputs = one_input, .outputs = one_output};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        ++runs;
        const CvReading in = stretch.in(0);
        stretch.out(0, in.from, in.to);
    }
    int runs = 0;
};

// Rises by `per_frame`, and starts anew every `period` frames.
class Saw final : public CvModule {
public:
    Saw(std::int64_t period, double per_frame, bool every_frame = false)
        : period_(period), per_frame_(per_frame), every_frame_(every_frame)
    {}
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.outputs = one_output, .every_frame = every_frame_};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        at_ = (at_ + stretch.elapsed()) % period_;
        stretch.cut(every_frame_ ? 1 : period_ - at_);
        stretch.out(0, static_cast<double>(at_) * per_frame_,
                    static_cast<double>(at_ + stretch.length()) * per_frame_);
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        at_ = static_cast<const Saw&>(previous).at_;
    }

private:
    std::int64_t period_;
    double per_frame_;
    bool every_frame_;
    std::int64_t at_ = 0;
};

// Gates at given frames, `length` long. One that starts while it is on is struck again.
class Gates final : public CvModule {
public:
    Gates(std::vector<std::int64_t> starts, std::int64_t length)
        : starts_(std::move(starts)), length_(length)
    {}
    [[nodiscard]] CvPorts ports() const noexcept override { return {.outputs = one_output}; }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        if (next_ < starts_.size() && starts_[next_] <= stretch.frame()) {
            if (on_ && !fallen_) {
                fallen_ = true;
                stretch.cut(0);
                stretch.out(0, 0.0);
                return;
            }
            on_ = true;
            fallen_ = false;
            off_at_ = stretch.frame() + length_;
            ++next_;
        } else if (on_ && stretch.frame() >= off_at_) {
            on_ = false;
        }
        stretch.out(0, on_ ? cv_gate_volts : 0.0);
    }
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        const std::int64_t start = next_ < starts_.size() ? starts_[next_] : never;
        return on_ ? std::min(start, off_at_) : start;
    }

private:
    std::vector<std::int64_t> starts_;
    std::int64_t length_;
    std::size_t next_ = 0;
    std::int64_t off_at_ = 0;
    bool on_ = false;
    bool fallen_ = false;
};

// Where the song is: at 48 kHz and 125 BPM a frame is 3.5 ticks.
struct Song {
    bool playing = false;
    std::int64_t frame = 0; // at the first frame heard
    double ticks_per_frame = 3.5;

    [[nodiscard]] ModulationTime at(std::size_t later) const
    {
        const double tick = static_cast<double>(frame + (playing ? static_cast<std::int64_t>(later) : 0))
                            * ticks_per_frame;
        return {.seconds_per_frame = 1.0 / 48000.0,
                .ticks_per_frame = ticks_per_frame,
                .tick = static_cast<Tick>(std::floor(tick)),
                .into_tick = tick - std::floor(tick),
                .playing = playing};
    }
};

struct Built {
    CvPatch patch{};

    template <typename Module, typename... Arguments>
    Module& add(std::vector<double> settings, Arguments&&... arguments)
    {
        auto module = std::make_unique<Module>(std::forward<Arguments>(arguments)...);
        Module& made = *module;
        patch.modules.push_back({.id = patch.modules.size() + 1,
                                 .module = std::move(module),
                                 .settings = std::move(settings)});
        return made;
    }
    // As it runs in a Project.
    template <ModuleKind Kind>
    void add_tool(const Kind& tool, std::uint64_t seed = 1,
                  const std::vector<CvInput>& device_inputs = {}, const Tuning* tuning = nullptr)
    {
        patch.modules.push_back({.id = patch.modules.size() + 1,
                                 .module = tool.module({.seed = seed, .device_inputs = &device_inputs,
                                                        .tuning = tuning}),
                                 .settings = cv_inputs_of(tool)});
    }
    // By their places in the patch.
    void join(std::size_t from, std::size_t to, double strength = 1.0)
    {
        patch.cables.push_back({.id = 100 + patch.cables.size(),
                                .from = from + 1,
                                .to = to + 1,
                                .strength = strength});
    }
    [[nodiscard]] std::unique_ptr<CvGraph> graph(std::size_t max_frames = 128,
                                                 double limit = cv_default_limit)
    {
        return std::make_unique<CvGraph>(std::move(patch),
                                         CvGraph::Format{.sample_rate = 48000.0,
                                                         .max_frames = max_frames,
                                                         .limit = limit});
    }
};

// What the module puts out, run in blocks of the lengths given, over and over.
inline std::vector<double> heard(CvGraph& graph, std::size_t module, std::size_t frames,
                          std::span<const std::size_t> blocks, std::int64_t song = 0,
                          const Song& in = {}, std::size_t output = 0)
{
    std::vector<double> all(frames);
    std::size_t at = 0;
    for (std::size_t n = 0; at < frames; ++n) {
        const std::size_t block = std::min(blocks[n % blocks.size()], frames - at);
        graph.run(block, song + static_cast<std::int64_t>(at), in.at(at));
        graph.read(module, output, std::span{all}.subspan(at, block));
        at += block;
    }
    return all;
}
inline std::vector<double> heard(CvGraph& graph, std::size_t module, std::size_t frames)
{
    constexpr std::array<std::size_t, 1> blocks{128};
    return heard(graph, module, frames, blocks);
}

// The frames where a gate goes on, from the second on.
inline std::vector<std::size_t> ups(const std::vector<double>& gate)
{
    std::vector<std::size_t> all;
    for (std::size_t n = 1; n < gate.size(); ++n) {
        if (gate[n - 1] < cv_gate_volts && gate[n] == cv_gate_volts) {
            all.push_back(n);
        }
    }
    return all;
}

} // namespace evenflow::test
