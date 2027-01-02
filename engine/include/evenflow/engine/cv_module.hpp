// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_range.hpp>
#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace evenflow::engine {

// What every CV module is behind (ADR 0024). CV is in volts, and an octave is always 1 V.

// CV is worked out on every such frame, and goes in a straight line in between (TOOL-38).
inline constexpr std::int64_t cv_point_frames = 16;

// How far a signal goes either way, so that a loop cannot grow for ever (TOOL-42): what a
// Project has unless it says otherwise, and what it can say.
inline constexpr double cv_default_limit = 10.0;
inline constexpr double cv_lowest_limit = 5.0;
inline constexpr double cv_highest_limit = 100.0;

// A gate that is on, and where an input takes it to go on and off (TOOL-3).
inline constexpr double cv_gate_volts = 10.0;
inline constexpr double cv_gate_on_above = 2.0;
inline constexpr double cv_gate_off_below = 1.0;

// What an input is.
enum class CvInputKind : std::uint8_t {
    voltage, // up to the Project's limit
    gate,    // a voltage that is read as on or off
    // A place on a control's travel, from 0 to 1, which is what a cable moves (TOOL-44): the
    // module makes its hertz or seconds of it.
    control,
    choice, // the same of a switch or a list
    place,  // on a travel, or beyond it, and what changes there jumps
};

struct CvInputPort {
    CvInputKind kind = CvInputKind::voltage;

    // What changes there comes in over a few milliseconds, rather than at once.
    [[nodiscard]] constexpr bool glides() const noexcept
    {
        return kind == CvInputKind::voltage || kind == CvInputKind::control;
    }
};

struct CvPorts {
    std::span<const CvInputPort> inputs{};
    std::span<const CvRange> outputs{};
    // It may ask to run on every frame for long: there is room for that.
    bool every_frame = false;
};

// An input over a stretch: a straight line, and on or off if it is a gate.
struct CvReading {
    double from = 0.0;
    double to = 0.0;
    bool on = false;
    // It went on, or off, at the stretch's first frame. One that is struck again does both,
    // in two stretches on the same frame of which the first has no length.
    bool rose = false;
    bool fell = false;
};

class CvGraph;

// Where a module is run: from a frame to the next one at which anything has to be worked out,
// at most to the next point. The end is a plan: when something jumps before it, the next
// stretch starts there, and elapsed() says how far this one came.
class CvStretch {
public:
    // Counts on through stops and jumps of the transport.
    [[nodiscard]] std::int64_t frame() const noexcept EVENFLOW_REALTIME { return frame_; }
    [[nodiscard]] std::int64_t length() const noexcept EVENFLOW_REALTIME { return length_; }
    // Frames since the last stretch began. 0 in the first one of all.
    [[nodiscard]] std::int64_t elapsed() const noexcept EVENFLOW_REALTIME { return elapsed_; }

    // Where the song is at the first frame: `tick` and `into_tick` are of that frame. When it
    // goes anywhere else than on, or at another tempo, a new stretch starts.
    [[nodiscard]] const ModulationTime& time() const noexcept EVENFLOW_REALTIME
    {
        if (!time_) {
            time_ = later(*block_time_, into_block_);
        }
        return *time_;
    }

    // time().starts, for those that need no more of it.
    [[nodiscard]] bool song_starts() const noexcept EVENFLOW_REALTIME
    {
        return into_block_ == 0 && block_time_->starts;
    }

    [[nodiscard]] CvReading in(std::size_t input) const noexcept EVENFLOW_REALTIME
    {
        const Input& read = inputs_[input];
        if (read.waits) {
            work_out(input);
        }
        double to = read.to;
        if (length_ < planned_ && read.to != read.from) {
            to = read.from
                 + (read.to - read.from) * static_cast<double>(length_)
                       / static_cast<double>(planned_);
        }
        return {
            .from = read.from, .to = to, .on = read.on, .rose = read.rose, .fell = read.fell};
    }
    // Nothing moves the input, and it is what it was in the module's last stretch: what was
    // made of it then still holds.
    [[nodiscard]] bool stands(std::size_t input) const noexcept EVENFLOW_REALTIME
    {
        return settled_ && !inputs_[input].patched;
    }
    // Of its first `count` inputs, each.
    [[nodiscard]] bool all_stand(std::size_t count) const noexcept EVENFLOW_REALTIME
    {
        return settled_ && first_patched_ >= count;
    }
    // Whether a cable goes in there.
    [[nodiscard]] bool patched(std::size_t input) const noexcept EVENFLOW_REALTIME
    {
        return inputs_[input].patched;
    }
    // Where the output has got to: the end of its last line, as far as that came.
    [[nodiscard]] double last(std::size_t output) const noexcept EVENFLOW_REALTIME
    {
        return outputs_[output].last;
    }

    // Ends the stretch after so many frames, if that is earlier: something jumps there. in()
    // then goes by the new end. With 0 the outputs have a value for no time at all, and the
    // module runs again on the same frame: that is how a gate is struck again.
    void cut(std::int64_t frames) noexcept EVENFLOW_REALTIME
    {
        length_ = std::clamp<std::int64_t>(frames, 0, length_);
    }

    // For a module whose outputs go in straight lines as long as its inputs do: the stretch
    // may then go on over the points, to where the first of its inputs' lines ends, or for
    // ever if they all stand. Before cut(); in() goes by the new end. Nothing changes where
    // something bends on its way in.
    void lengthen() noexcept EVENFLOW_REALTIME;

    // The output goes in a straight line, `to` being its value at the end of the stretch.
    // One that is not set stays where it was.
    void out(std::size_t output, double from, double to) noexcept EVENFLOW_REALTIME
    {
        outputs_[output].from = from;
        outputs_[output].to = to;
    }
    void out(std::size_t output, double value) noexcept EVENFLOW_REALTIME
    {
        out(output, value, value);
    }

    // The outputs stay as they are until an input moves or the module wakes. If all inputs
    // stand still it is not run before that.
    void rest() noexcept EVENFLOW_REALTIME { rests_ = true; }
    // Until the module wakes by itself only this input counts, or none: it does not run for the
    // others, and they may not be read before that.
    void only(std::optional<std::size_t> input) noexcept EVENFLOW_REALTIME
    {
        only_said_ = true;
        only_ = input;
    }
    // For a module that adds up what comes in, each input by a steady gain: as long as nothing
    // else moves and it does not wake, each output is a sum of the patched inputs, all in volts.
    // False where that cannot be used now. Else every output starts from 0, and the module says
    // the rest with add() and gain(), which count up. Where an output would leave what within()
    // says, the module runs.
    [[nodiscard]] bool sums() noexcept EVENFLOW_REALTIME;
    void add(std::size_t output, double volts) noexcept EVENFLOW_REALTIME
    {
        sums_[output].add += volts;
    }
    void within(std::size_t output, double low, double high) noexcept EVENFLOW_REALTIME
    {
        sums_[output].low = low;
        sums_[output].high = high;
    }
    void gain(std::size_t output, std::size_t input, double gain) noexcept EVENFLOW_REALTIME
    {
        if (const std::size_t column = columns_[input]; column < summed_) {
            sum_gains_[output * summed_ + column] += gain;
        }
    }

private:
    friend class CvGraph;
    // The time that is so many frames after `time`.
    [[nodiscard]] static ModulationTime later(ModulationTime time, std::int64_t frames) noexcept
        EVENFLOW_REALTIME
    {
        if (frames > 0) {
            time.starts = false;
            if (time.playing) {
                const double into =
                    time.into_tick + static_cast<double>(frames) * time.ticks_per_frame;
                const double whole = std::floor(into);
                time.tick += static_cast<Tick>(whole);
                time.into_tick = into - whole;
            }
        }
        return time;
    }
    void work_out(std::size_t input) const noexcept EVENFLOW_REALTIME;
    struct Input {
        double from = 0.0;
        double to = 0.0;
        bool on = false;
        bool rose = false;
        bool fell = false;
        bool patched = false; // a cable goes in
        bool waits = false;   // to be worked out, once somebody asks
    };
    // An output that is a sum: its part that stands, and where it stops being one.
    struct Sum {
        double add = 0.0;
        double low = -std::numeric_limits<double>::infinity();
        double high = std::numeric_limits<double>::infinity();
    };
    struct Output {
        double last = 0.0;
        double from = 0.0;
        double to = 0.0;
    };

    std::int64_t frame_ = 0;
    std::int64_t length_ = 0;
    std::int64_t elapsed_ = 0;
    bool settled_ = false; // no input has changed since the last stretch but by a cable
    bool rests_ = false;
    bool only_said_ = false;
    std::optional<std::size_t> only_{};
    // Worked out for those who ask.
    const ModulationTime* block_time_ = nullptr;
    std::int64_t into_block_ = 0;
    mutable std::optional<ModulationTime> time_{};
    std::int64_t planned_ = 0; // the length that `to` of the inputs is for
    std::span<Input> inputs_{};
    std::size_t first_patched_ = 0;
    const CvGraph* graph_ = nullptr;
    std::size_t node_ = 0; // in the graph
    std::span<Output> outputs_{};
    bool sums_said_ = false;
    std::size_t summed_ = 0;              // how many inputs are patched
    std::span<Sum> sums_{};               // of each output
    std::span<double> sum_gains_{};       // of each output, for each of those inputs
    std::span<const std::size_t> columns_{}; // which of those an input is
};

class CvClipModulation;
class CvEnvelope;
class CvFollower;
class CvFromDevice;
class CvHeldNotes;
class CvNoteLog;
class GateSequencerPlaces;

// What a module has to do with the engine besides its cables: what is handed to it before each
// run, and what is read from it. Each names the module itself, or a part of it.
struct CvLinks {
    CvHeldNotes* hears = nullptr;                // notes come to it
    CvNoteLog* sends = nullptr;                  // and from it
    CvFollower* follower = nullptr;              // the sound that it follows
    CvClipModulation* plays = nullptr;           // the clips that play
    CvFromDevice* from_device = nullptr;         // an input of the audio device
    const CvEnvelope* envelope = nullptr;        // it says when a voice is through (VOX-7)
    const GateSequencerPlaces* places = nullptr; // the steps that show
};

// A module knows its ports, and nothing of what is connected to them. Its settings are inputs
// as well, so whatever can be set can be patched.
class CvModule {
public:
    static constexpr std::int64_t never = std::numeric_limits<std::int64_t>::max();

    CvModule() = default;
    virtual ~CvModule() = default;
    CvModule(const CvModule&) = delete;
    CvModule& operator=(const CvModule&) = delete;

    // The same for as long as it lives.
    [[nodiscard]] virtual CvPorts ports() const noexcept = 0;

    // UI thread, once, before anything else. No run() of the graph is longer than `max_frames`.
    virtual void prepare(double /*sample_rate*/, std::size_t /*max_frames*/) {}

    virtual void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME = 0;

    // The next frame at which something reaches it from elsewhere than its inputs, such as a
    // note. It is run there. What lies in the past counts as now.
    [[nodiscard]] virtual std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME
    {
        return never;
    }

    // An edit has put it into a graph that runs already, so it may have to start softly.
    virtual void joins() noexcept EVENFLOW_REALTIME {}

    // It is the copy for a voice that a note has just taken (TOOL-75): what the note before left
    // in it is gone, and it goes on as a new one would. Only its random values go on, or each
    // note would have the same. Its outputs were at 0 then, and its gates off. False if there is
    // nothing to forget, or what starts it sees to that.
    [[nodiscard]] virtual bool begins_anew() noexcept EVENFLOW_REALTIME { return false; }

    // UI thread, once it is made.
    [[nodiscard]] virtual CvLinks links() noexcept { return {}; }

    // Goes on where `previous` was, which is of the same type.
    virtual void take_over_from(const CvModule& /*previous*/) noexcept EVENFLOW_REALTIME {}
    // Which input or output of `previous` one of its own was, where an edit has moved them, or
    // none if it is new.
    [[nodiscard]] virtual std::optional<std::size_t>
    input_before(std::size_t input, const CvModule& /*previous*/) const noexcept EVENFLOW_REALTIME
    {
        return input;
    }
    [[nodiscard]] virtual std::optional<std::size_t>
    output_before(std::size_t output, const CvModule& /*previous*/) const noexcept EVENFLOW_REALTIME
    {
        return output;
    }
};

} // namespace evenflow::engine
