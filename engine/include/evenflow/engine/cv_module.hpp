// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/modulation_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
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

// The usual range of an output (TOOL-43), in volts.
struct CvRange {
    double low = -5.0;
    double high = 5.0;

    [[nodiscard]] constexpr bool unipolar() const noexcept { return low >= 0.0; }
    friend bool operator==(const CvRange&, const CvRange&) = default;
};
inline constexpr CvRange cv_unipolar{.low = 0.0, .high = 10.0};
inline constexpr CvRange cv_bipolar{.low = -5.0, .high = 5.0};

// What an input is.
enum class CvInputKind : std::uint8_t {
    voltage, // up to the Project's limit
    gate,    // a voltage that is read as on or off
    // A place on a control's travel, from 0 to 1, which is what a cable moves (TOOL-44): the
    // module makes its hertz or seconds of it.
    control,
    choice, // the same of a switch or a list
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
    [[nodiscard]] const ModulationTime& time() const noexcept EVENFLOW_REALTIME { return time_; }

    [[nodiscard]] CvReading in(std::size_t input) const noexcept EVENFLOW_REALTIME;
    // Where the output has got to: the end of its last line, as far as that came.
    [[nodiscard]] double last(std::size_t output) const noexcept EVENFLOW_REALTIME;

    // Ends the stretch after so many frames, if that is earlier: something jumps there. in()
    // then goes by the new end. With 0 the outputs have a value for no time at all, and the
    // module runs again on the same frame: that is how a gate is struck again.
    void cut(std::int64_t frames) noexcept EVENFLOW_REALTIME;

    // The output goes in a straight line, `to` being its value at the end of the stretch.
    // One that is not set stays where it was.
    void out(std::size_t output, double from, double to) noexcept EVENFLOW_REALTIME;
    void out(std::size_t output, double value) noexcept EVENFLOW_REALTIME
    {
        out(output, value, value);
    }

private:
    friend class CvGraph;
    struct Input {
        double from = 0.0;
        double to = 0.0;
        bool on = false;
        bool rose = false;
        bool fell = false;
    };
    struct Output {
        double last = 0.0;
        double from = 0.0;
        double to = 0.0;
    };

    std::int64_t frame_ = 0;
    std::int64_t length_ = 0;
    std::int64_t elapsed_ = 0;
    ModulationTime time_{};
    std::int64_t planned_ = 0; // the length that `to` of the inputs is for
    std::span<const Input> inputs_{};
    std::span<Output> outputs_{};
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

    // Goes on where `previous` was, which is of the same type.
    virtual void take_over_from(const CvModule& /*previous*/) noexcept EVENFLOW_REALTIME {}
};

} // namespace evenflow::engine
