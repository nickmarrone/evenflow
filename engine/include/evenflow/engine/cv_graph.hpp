// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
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
        // Outputs read by no more than at() at the last frame of a block, unless a cable hears
        // them. What they do on the way there need not be kept.
        std::vector<std::size_t> only_shown{};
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
    // Between runs: on that frame of the clock, in the next one, the module begins anew
    // (CvModule::begins_anew()). Of several in one run the last counts.
    void begin_anew(std::size_t module, std::int64_t frame) noexcept EVENFLOW_REALTIME
    {
        nodes_[module].anew_at = frame;
        nodes_[module].anew = false;
    }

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

    // Calls `to(frame, value)` for the corners of the output in the first `frames` frames of the
    // block last run, in order: on the first, and where a line ends or another begins; the last
    // may be the frame after them. Between two it goes straight; of two on one frame that differ
    // it jumps.
    template <typename To>
    void corners(std::size_t module, std::size_t output, std::size_t frames, To&& to) const
        noexcept EVENFLOW_REALTIME
    {
        const Signal& signal = signals_[nodes_[module].first_signal + output];
        const std::int64_t last = block_start_ + static_cast<std::int64_t>(frames);
        std::int64_t line = signal.count;
        const std::int64_t oldest = std::max<std::int64_t>(
            0, signal.count - static_cast<std::int64_t>(signal.lines.size()));
        while (line > oldest && (line == signal.count || signal.line(line).start > block_start_)) {
            --line;
        }
        for (; line < signal.count && signal.line(line).start < last; ++line) {
            const Line& now = signal.line(line);
            const std::int64_t next =
                line + 1 < signal.count ? std::min(last, signal.line(line + 1).start) : last;
            const std::int64_t from = std::max(block_start_, now.start);
            if (next <= from) {
                continue; // over before it began
            }
            to(static_cast<std::size_t>(from - block_start_), now.at(from));
            if (now.end > from && now.end < next) {
                to(static_cast<std::size_t>(now.end - block_start_), now.to);
            }
            to(static_cast<std::size_t>(next - block_start_), now.at(next));
        }
    }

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
        bool only_shown = false;   // of the lines of a pass, the last is enough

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
        std::size_t feed = 0;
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
    // A signal that a node hears so much later, by however many cables.
    struct Feed {
        std::size_t signal = 0;
        std::int64_t delay = 0;
        std::int64_t line = -1; // the one that counts now, or none before something gets there
        double here = 0.0;      // where the stretch begins and ends
        double there = 0.0;
        std::int64_t folded = -1; // the line that is part of the sums in one_feed_

        // Where the line after that one starts.
        [[nodiscard]] std::int64_t next_start(const Signal& from_signal) const noexcept
            EVENFLOW_REALTIME;
    };
    struct Summed {
        std::size_t tap = 0;
        std::size_t column = 0; // of the inputs that are patched
        std::size_t feed = 0;   // in feeds_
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
        // Its cables go straight into inputs in volts, so that it may be a sum of them; and it
        // is one now.
        bool can_sum = false;
        bool sums = false;
        std::size_t first_gain = 0;  // in sum_gains_
        std::size_t first_feed = 0; // in feeds_: what it hears, each once
        std::size_t feeds = 0;
        std::vector<Summed> summed{}; // its cables, by the input they go to
        // Of a sum of which all but one feed stand: as far as that one is between these, each
        // output is `add` and `gain` times it, by one_feed_, once that is worked out.
        std::size_t moving = 0; // in feeds_
        bool folded = false;
        double feed_low = 0.0;
        double feed_high = 0.0;
        std::int64_t at = CvModule::never;    // where its last stretch began
        std::int64_t until = CvModule::never; // and ends
        bool stale = true;                    // it has to run whatever comes in
        bool carried = false;                 // it goes on from a graph before
        std::int64_t most_lines = 0;          // in a block
        std::int64_t room = 0;                // for lines, in what is left of this one
        std::int64_t kept = 0; // how far back its outputs are heard
        std::size_t stage = 0;
        std::size_t group = 0; // in groups_
        bool sleeps = false;
        // begin_anew(): the frame, and whether it has.
        std::int64_t anew_at = CvModule::never;
        bool anew = false;
        // The feeds that count now: all, or after CvStretch::only() that of one input, if any.
        std::size_t first_heard = 0;
        std::size_t heard = 0;
        std::size_t only_input = 0;
        bool choosy = false;
    };
    // Nodes that run one after the other, or in turns if they are a loop.
    struct Group {
        std::size_t first = 0; // in order_
        std::size_t count = 0;
        bool loop = false;
        std::size_t stage = 0;
        bool done = true; // in this block
        std::size_t asleep = 0; // how many of them: if all do there is nothing to run
    };

    void set_asleep(Node& node, bool sleeps) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::span<Feed> feeds_of(const Node& node) noexcept EVENFLOW_REALTIME
    {
        return std::span{feeds_}.subspan(node.first_feed, node.feeds);
    }
    [[nodiscard]] std::span<const Feed> feeds_of(const Node& node) const noexcept EVENFLOW_REALTIME
    {
        return std::span{feeds_}.subspan(node.first_feed, node.feeds);
    }
    // Those of them that count now.
    [[nodiscard]] std::span<Feed> heard_feeds(const Node& node) noexcept EVENFLOW_REALTIME
    {
        return std::span{feeds_}.subspan(node.first_heard, node.heard);
    }
    [[nodiscard]] std::span<const Feed> heard_feeds(const Node& node) const noexcept
        EVENFLOW_REALTIME
    {
        return std::span{feeds_}.subspan(node.first_heard, node.heard);
    }
    // All of them count again. What it has not heard may no longer be there.
    void hear_all(Node& node) noexcept EVENFLOW_REALTIME;
    // The time that is `frames` frames after the block's first.
    [[nodiscard]] ModulationTime time_after(std::int64_t frames) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double held(double volts) const noexcept EVENFLOW_REALTIME;
    void connect(const CvPatch& patch, std::size_t max_frames);
    void put_in_order();
    // What each node hears, once put_in_order() has set how late.
    void gather_feeds();
    void make_room(std::size_t max_frames);
    void run_group(Group& group) noexcept EVENFLOW_REALTIME;
    void run_node(Node& node, std::int64_t begin, std::int64_t end) noexcept EVENFLOW_REALTIME;
    // The lines that start before `end`, for a node that sums. False where it has to run.
    [[nodiscard]] bool sum_across(Node& node, std::int64_t from, std::int64_t end) noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] bool one_feed_across(Node& node, std::int64_t from, std::int64_t end) noexcept
        EVENFLOW_REALTIME;
    // Has the feeds that stand in one_feed_. False if more than one moves.
    [[nodiscard]] bool fold_feeds(Node& node) noexcept EVENFLOW_REALTIME;
    void work_out_one_feed(Node& node) noexcept EVENFLOW_REALTIME;
    // Its next stretch from there on, or false where it has to run for that.
    [[nodiscard]] bool sum_stretch(Node& node, std::int64_t start) noexcept EVENFLOW_REALTIME;
    void work_out(Node& node, std::int64_t frame) noexcept EVENFLOW_REALTIME;
    // Whether the node begins anew on this frame, which it then has. What it hears may say
    // several things on the frame, the first of them still of the note before; so it does in
    // each of its stretches there.
    [[nodiscard]] bool begins_anew(Node& node, std::int64_t frame) noexcept EVENFLOW_REALTIME;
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
    std::vector<Feed> feeds_;     // by the node that hears them
    std::size_t first_strength_ = 0;
    // Places in the patch, by id.
    std::vector<std::size_t> nodes_by_id_;
    std::vector<std::pair<std::uint64_t, std::size_t>> cables_by_id_;
    std::vector<Group> groups_; // in the order to run them
    std::vector<std::size_t> order_;
    std::vector<CvStretch::Input> read_; // by the input, those of the strengths not used
    std::vector<CvStretch::Output> written_;
    struct OfFeed {
        double add = 0.0;
        double gain = 0.0;
    };
    std::vector<OfFeed> one_feed_;            // by the signal
    std::vector<CvStretch::Sum> outputs_;    // by the signal
    std::vector<double> sum_gains_;
    std::vector<std::size_t> columns_;            // by the input
    std::vector<std::pair<double, double>> sums_; // of the inputs of one node
    CvStretch stretch_; // the one that is being worked out
    std::int64_t now_ = 0;
    std::int64_t block_start_ = 0;
    std::int64_t block_end_ = 0;
    std::int64_t to_song_ = 0; // from now_ to the song's frame
    std::int64_t glide_frames_ = 0;
    ModulationTime time_{}; // at block_start_
    double limit_ = cv_default_limit;
};

} // namespace evenflow::engine
