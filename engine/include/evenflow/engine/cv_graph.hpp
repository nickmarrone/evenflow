// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

// What a CvGraph is made of. Ids say what is the same after an edit.
struct CvPatch {
    struct Module {
        std::uint64_t id = 0;
        std::unique_ptr<CvModule> module{};
        // The steady voltage under each input's cables. What is not given is 0.
        std::vector<double> settings{};
        // The stage of a block from which it can run, as what it hears of the sound is made
        // in the one before. What hears it runs no earlier.
        std::size_t stage = 0;
    };
    struct Cable {
        std::uint64_t id = 0;
        std::uint64_t from = 0; // a module
        std::size_t output = 0;
        // A module and its input; or another cable, whose strength it moves.
        std::uint64_t to = 0;
        std::size_t input = 0;
        bool to_strength = false;
        // From -1 to +1. 1 lets the voltage through as it is.
        double strength = 1.0;
        // What a volt counts for there: other than 1 only where it goes to no voltage.
        double per_volt = 1.0;
        // How many frames later it gets there, for what moves a sound that is late itself.
        std::size_t delay = 0;
        // It closes a loop through the sound, so what comes from it is not there yet when it
        // is needed: it is a whole block late, and puts nothing in order.
        bool behind = false;
        // What it carries until something has got there, in volts; or what will get there
        // first, for what is held back and in no loop.
        double before = 0.0;
        bool first = false;
    };
    std::vector<Module> modules{};
    std::vector<Cable> cables{};
};

// Runs CV modules and carries CV between them (ADR 0024, TOOL-2, TOOL-5, TOOL-38, TOOL-39).
//
// - A module runs after all that it hears, so a chain adds no delay. Where a loop closes, the
//   cable is cv_point_frames late, whatever the buffer.
// - What comes out does not depend on how the time is cut into blocks.
// - What an edit changes at an input glides there; at a gate it jumps.
class CvGraph {
public:
    struct Format {
        double sample_rate = 48000.0;
        std::size_t max_frames = 0;
        // Every input and output stops there, in volts either way.
        double limit = cv_default_limit;
    };

    // Throws std::invalid_argument if a cable goes nowhere, an id comes twice, or the limit is
    // none that a Project can have.
    CvGraph(CvPatch patch, const Format& format);
    ~CvGraph();
    CvGraph(const CvGraph&) = delete;
    CvGraph& operator=(const CvGraph&) = delete;

    // Before the first run(): goes on where `previous` was.
    void take_over_from(const CvGraph& previous) noexcept EVENFLOW_REALTIME;

    // At most max_frames. `song_frame` is where the block starts in the song: the points lie on
    // the frames there that cv_point_frames divides. `time` is of its first frame.
    void run(std::size_t frames, std::int64_t song_frame, const ModulationTime& time = {}) noexcept
        EVENFLOW_REALTIME;

    // The same in stages, for modules that hear a sound made in the same block: start(), then
    // reach() for one stage after another, and finish() for all that is left.
    void start(std::size_t frames, std::int64_t song_frame,
               const ModulationTime& time = {}) noexcept EVENFLOW_REALTIME;
    void reach(std::size_t stage) noexcept EVENFLOW_REALTIME;
    void finish() noexcept EVENFLOW_REALTIME;
    // The stage that a module's outputs are there from.
    [[nodiscard]] std::size_t stage_of(std::size_t module) const noexcept EVENFLOW_REALTIME
    {
        return nodes_[module].stage;
    }

    // Between runs: a module that sleeps does not run, and its outputs stay where they are.
    void sleep(std::size_t module, bool sleeps) noexcept EVENFLOW_REALTIME;

    // For the audio thread, between runs. `module` is its place in the patch.
    void set(std::size_t module, std::size_t input, double volts) noexcept EVENFLOW_REALTIME;

    // The output on each frame of the block last run or started, from its first.
    void read(std::size_t module, std::size_t output, std::span<double> values) const noexcept
        EVENFLOW_REALTIME;

    // The same on one frame of it.
    [[nodiscard]] double at(std::size_t module, std::size_t output, std::size_t frame) const
        noexcept EVENFLOW_REALTIME;
    // The one value it has all through the block, if it has only one.
    [[nodiscard]] std::optional<double> steady(std::size_t module, std::size_t output) const
        noexcept EVENFLOW_REALTIME;
    // The frames of the block on which the output jumps, as many as fit; how many that is.
    [[nodiscard]] std::size_t jumps(std::size_t module, std::size_t output,
                                    std::span<std::size_t> frames) const noexcept
        EVENFLOW_REALTIME;

    // The frame of the clock that modules see at which the next run() starts.
    [[nodiscard]] std::int64_t now() const noexcept EVENFLOW_REALTIME { return now_; }

private:
    friend class CvStretch;

    // A piece of a signal: a straight line, or a value for no time at all.
    struct Line {
        std::int64_t start = 0;
        std::int64_t end = 0;
        double from = 0.0;
        double to = 0.0;
        double slope = 0.0; // for each frame

        [[nodiscard]] static Line over(std::int64_t start, std::int64_t end, double from,
                                       double to) noexcept EVENFLOW_REALTIME;
        [[nodiscard]] double at(std::int64_t frame) const noexcept EVENFLOW_REALTIME;
    };
    // What an output puts out: its newest lines, in a ring.
    struct Signal {
        std::vector<Line> lines{}; // a power of two of them
        std::int64_t count = 0;    // ever

        [[nodiscard]] const Line& line(std::int64_t number) const noexcept EVENFLOW_REALTIME;
        void add(const Line& line) noexcept EVENFLOW_REALTIME;
    };
    // A cable where it goes in.
    struct Tap {
        std::uint64_t cable = 0;
        std::uint64_t from = 0; // the module's id, and its output
        std::size_t output = 0;
        std::size_t node = 0;
        std::size_t signal = 0;
        std::size_t strength = 0; // an input
        double per_volt = 1.0;
        std::int64_t delay = 0;
        bool behind = false;
        double before = 0.0;
        bool first = false;
        std::int64_t line = -1; // the one that counts now

        // Where the one after it starts.
        [[nodiscard]] std::int64_t next_start(const Signal& from_signal) const noexcept
            EVENFLOW_REALTIME;
    };
    struct Input {
        double base = 0.0;
        double low = -cv_default_limit;
        double high = cv_default_limit;
        CvInputPort port{};
        bool on = false;
        std::size_t first_tap = 0;
        std::size_t taps = 0;
        // What is left of a change: on its way to 0.
        Line glide{};
        // An edit changed it: it glides from there, once what it hears has run.
        bool changed = false;
        double before = 0.0;
        // Nothing moves it, and this is what it is.
        bool still = false;
        double value = 0.0;
        // Nothing moves the strengths of what goes in, so in a stretch it is a straight line.
        bool straight = false;
    };
    struct Node {
        std::uint64_t id = 0;
        std::unique_ptr<CvModule> module{};
        std::size_t first_input = 0;
        std::size_t inputs = 0;
        std::size_t first_signal = 0;
        std::size_t signals = 0;
        // Its inputs, each before the strengths of what goes into it; and all their taps.
        std::vector<std::size_t> all_inputs{};
        std::vector<std::size_t> all_taps{};
        std::vector<std::size_t> patched{}; // its own inputs that a cable goes into
        bool settled = false;               // the others stand, and have been read
        bool follows = false;                 // all its outputs follow its one cable
        std::int64_t at = CvModule::never;    // where its last stretch began
        std::int64_t until = CvModule::never; // and ends
        bool stale = true;                    // it has to run whatever comes in
        bool carried = false;                 // it goes on from a graph before
        std::int64_t most_lines = 0;          // in a block
        std::int64_t room = 0;                // for lines, in what is left of this one
        std::int64_t kept = 0; // how far back its outputs are heard
        std::size_t stage = 0;
        bool sleeps = false;
    };
    // Nodes that run one after the other, or in turns if they are a loop.
    struct Group {
        std::size_t first = 0; // in order_
        std::size_t count = 0;
        bool loop = false;
        std::size_t stage = 0;
        bool done = true; // in this block
    };

    // The time that is `frames` frames after the block's first.
    [[nodiscard]] ModulationTime time_after(std::int64_t frames) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double held(double volts) const noexcept EVENFLOW_REALTIME;
    void connect(const CvPatch& patch, std::size_t max_frames);
    void put_in_order();
    void make_room(std::size_t max_frames);
    void run_group(Group& group) noexcept EVENFLOW_REALTIME;
    void run_node(Node& node, std::int64_t begin, std::int64_t end) noexcept EVENFLOW_REALTIME;
    // The lines that start before `end`, for a node that follows. False where it has to run.
    [[nodiscard]] bool carry_across(Node& node, std::int64_t from, std::int64_t end) noexcept
        EVENFLOW_REALTIME;
    void work_out(Node& node, std::int64_t frame) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double value_of(const Input& input, std::int64_t frame) const noexcept
        EVENFLOW_REALTIME;
    // What a cable carries until something has got there.
    [[nodiscard]] double before(const Tap& tap) const noexcept EVENFLOW_REALTIME;
    // The length of a stretch that starts there, as far as all that comes in is straight; 0
    // where something is not. What is read at its end goes to `read`.
    [[nodiscard]] std::int64_t straight_for(const Node& node, std::int64_t frame,
                                            std::span<CvStretch::Input> read) const noexcept
        EVENFLOW_REALTIME;
    // The same on two frames, between which nothing starts or ends; and before what is
    // beyond the limits is cut off.
    [[nodiscard]] std::pair<double, double> sums_of(const Input& input, std::int64_t from,
                                                    std::int64_t to) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] std::pair<double, double> ends_of(const Input& input, std::int64_t from,
                                                    std::int64_t to) const noexcept
        EVENFLOW_REALTIME;
    // Nothing that comes in changes, unless something starts.
    [[nodiscard]] bool stand_still(const Node& node) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double without_glide(const Input& input, std::int64_t frame) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] std::int64_t next_point(std::int64_t frame) const noexcept EVENFLOW_REALTIME;
    // Goes on where `was` was, `before` being its graph.
    void carry(Input& input, const Input& was, const CvGraph& before) noexcept EVENFLOW_REALTIME;

    std::vector<Node> nodes_;     // as in the patch
    std::vector<Signal> signals_; // each node's outputs, one after the other
    std::vector<Input> inputs_;   // each node's, and then the strength of each cable
    std::vector<Tap> taps_;       // by the input they go to
    std::size_t first_strength_ = 0;
    // Places in the patch, by id.
    std::vector<std::size_t> nodes_by_id_;
    std::vector<std::pair<std::uint64_t, std::size_t>> cables_by_id_;
    std::vector<Group> groups_; // in the order to run them
    std::vector<std::size_t> order_;
    std::vector<CvStretch::Input> read_; // by the input, those of the strengths not used
    std::vector<CvStretch::Output> written_;
    std::vector<CvStretch::Follow> follows_; // by the signal
    std::int64_t now_ = 0;
    std::int64_t block_start_ = 0;
    std::int64_t block_end_ = 0;
    std::int64_t to_song_ = 0; // from now_ to the song's frame
    std::int64_t glide_frames_ = 0;
    ModulationTime time_{}; // at block_start_
    double limit_ = cv_default_limit;
};

} // namespace evenflow::engine
