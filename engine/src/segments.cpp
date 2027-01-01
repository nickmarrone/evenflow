// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/segments.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {
namespace {

using Segment = Segments::Segment;

constexpr std::array<EffectSettingChoice, segment_kind_words.size()> kind_choices{{
    {.word = "ramp", .name = "Ramp"},
    {.word = "hold", .name = "Hold"},
    {.word = "wait", .name = "Wait"},
}};

constexpr double quarter = 13.0; // its place in the lengths

constexpr std::array<EffectSetting, Segments::segment> own_settings{{
    detail::gate_input("gate", "Gate", Segments::max_volts),
    {.key = "from_zero", .name = "From Zero", .type = EffectSetting::Type::flag},
    {.key = "by_steps", .name = "Steps", .type = EffectSetting::Type::flag},
    {.key = "direction",
     .name = "Direction",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(detail::direction_choices.size() - 1),
     .choices = detail::direction_choices},
    {.key = "loop", .name = "Loop", .type = EffectSetting::Type::flag},
    {.key = "loop_first",
     .name = "Loop From",
     .min = 1.0,
     .max = static_cast<double>(Segments::max_segments),
     .initial = 1.0},
    {.key = "loop_last",
     .name = "Loop To",
     .min = 1.0,
     .max = static_cast<double>(Segments::max_segments),
     .initial = 1.0},
    {.key = "for_ever", .name = "For Ever", .type = EffectSetting::Type::flag},
}};
constexpr std::array<EffectSetting, Segment::count> segment_settings{{
    {.key = "kind",
     .name = "Kind",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(kind_choices.size() - 1),
     .choices = kind_choices},
    detail::volts_input("level", "Level", Segments::max_volts),
    detail::time_setting("time_s", "Time", Segments::max_seconds, 0.1),
    {.key = "synced", .name = "Sync", .type = EffectSetting::Type::flag},
    detail::cycle_setting("length", "Length", quarter),
    detail::bend_setting("bend", "Bend"),
    detail::time_setting("glide_s", "Glide", Segments::max_seconds),
    {.key = "until_off", .name = "Until Off", .type = EffectSetting::Type::flag},
}};
constexpr auto segment_text = detail::numbered_text<Segments::max_segments>(segment_settings);
constexpr auto segments_settings =
    detail::joined(own_settings, detail::numbered(segment_settings, segment_text));

// How far something that takes a number of frames has got, from 0 to 1. The number may change on
// the way: then what is left of it takes as much longer.
class Progress {
public:
    // `over` frames ago, less than one of them.
    void start(double frames, double over) noexcept EVENFLOW_REALTIME
    {
        whole_ = frames;
        base_ = frames > 0.0 ? over / frames : 1.0;
        since_ = 0;
    }
    void go_on(std::int64_t frames) noexcept EVENFLOW_REALTIME { since_ += frames; }
    void set(double frames) noexcept EVENFLOW_REALTIME
    {
        if (frames != whole_) {
            base_ = at(0);
            since_ = 0;
            whole_ = frames;
        }
    }
    // So many frames from now.
    [[nodiscard]] double at(std::int64_t frames) const noexcept EVENFLOW_REALTIME
    {
        return left() <= static_cast<double>(frames) + slack
                   ? 1.0
                   : base_ + static_cast<double>(since_ + frames) / whole_;
    }
    // In frames: below 0 once it is over.
    [[nodiscard]] double left() const noexcept EVENFLOW_REALTIME
    {
        return (1.0 - base_) * whole_ - static_cast<double>(since_);
    }
    [[nodiscard]] bool over() const noexcept EVENFLOW_REALTIME { return left() <= slack; }
    // The whole frames until it is.
    [[nodiscard]] std::int64_t whole_left() const noexcept EVENFLOW_REALTIME
    {
        return std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(left() - slack)));
    }

private:
    static constexpr double slack = 1.0e-6; // rounding, in frames

    double whole_ = 0.0; // in frames
    double base_ = 1.0;
    std::int64_t since_ = 0;
};

class CvSegments final : public detail::CvKindModule {
public:
    CvSegments(const Segments& tool, std::uint64_t seed)
        : CvKindModule(tool, detail::gate_at(Segments::gates)), count_(tool.segments.size()),
          seed_(detail::seed_for(seed, tool.sequence))
    {
        for (const Segment& each : tool.segments) {
            ids_.push_back(each.id);
        }
    }

    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        sample_rate_ = sample_rate;
        pulse_.prepare(sample_rate);
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        pulse_.go_on(stretch);
        time_.go_on(stretch.elapsed());
        glide_.go_on(stretch.elapsed());
        now_ = stretch.last(Segments::curve);
        if (place_) {
            read_kind(stretch);
            set_times(stretch);
        }
        const bool by_steps = is_on(stretch, Segments::steps);
        hear_gate(stretch, by_steps);
        // Those that take no time are over at once; if all are, it is at the next one after each
        // round of them.
        std::size_t passed = 0;
        while (place_ && !by_steps && is_over(stretch)) {
            now_ = value_at(stretch, 0);
            leave(stretch);
            if (++passed > count_) {
                stretch.cut(1);
                break;
            }
        }

        if (place_ && passed <= count_ && moves_straight(stretch)) {
            stretch.lengthen();
        }
        stretch.out(Segments::end, pulse_.volts(stretch));
        if (place_) {
            if (!by_steps && kind_ != SegmentKind::wait && !time_.over()) {
                stretch.cut(time_.whole_left());
            }
            if (!way().over()) {
                stretch.cut(way().whole_left());
            }
            const double from = value_at(stretch, 0);
            const double to = value_at(stretch, stretch.length());
            stretch.out(Segments::curve, from, to);
            put_slopes(stretch, Segments::rise, Segments::fall, from, to);
        } else {
            stretch.out(Segments::curve, now_);
            put_slopes(stretch, Segments::rise, Segments::fall, now_, now_);
        }
        for (std::size_t n = 0; n < count_; ++n) {
            stretch.out(Segments::gate + n, place_ == n ? cv_gate_volts : 0.0);
        }
        const bool stays =
            !place_
            || (way().over() && (by_steps || kind_ == SegmentKind::wait));
        if (stays && !pulse_.on()) {
            stretch.rest();
        }
    }
    [[nodiscard]] bool begins_anew() noexcept EVENFLOW_REALTIME override
    {
        begun_ = false;
        played_ = 0;
        place_.reset();
        anew_ = false;
        pulse_.stop();
        return true;
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvSegments&>(previous);
        begun_ = was.begun_;
        started_ = was.started_;
        played_ = was.played_;
        from_ = was.from_;
        time_ = was.time_;
        glide_ = was.glide_;
        pulse_.take_over_from(was.pulse_);
        place_.reset();
        if (was.place_) {
            // It goes on in its segment wherever that is now, or in the one in its place.
            const auto found = std::ranges::find(ids_, was.ids_[*was.place_]);
            if (found != ids_.end()) {
                place_ = static_cast<std::size_t>(found - ids_.begin());
            } else {
                place_ = std::min(*was.place_, count_ - 1);
                anew_ = true;
            }
        }
    }
    // Those of a segment go with it.
    [[nodiscard]] std::optional<std::size_t>
    input_before(std::size_t input, const CvModule& previous) const noexcept
        EVENFLOW_REALTIME override
    {
        if (input < Segments::segment) {
            return input;
        }
        const auto place = place_before((input - Segments::segment) / Segment::count, previous);
        return place ? std::optional(Segments::segment + *place * Segment::count
                                     + (input - Segments::segment) % Segment::count)
                     : std::nullopt;
    }
    [[nodiscard]] std::optional<std::size_t>
    output_before(std::size_t output, const CvModule& previous) const noexcept
        EVENFLOW_REALTIME override
    {
        if (output < Segments::gate) {
            return output;
        }
        const auto place = place_before(output - Segments::gate, previous);
        return place ? std::optional(Segments::gate + *place) : std::nullopt;
    }

private:
    // Where a segment was.
    [[nodiscard]] std::optional<std::size_t>
    place_before(std::size_t place, const CvModule& previous) const noexcept EVENFLOW_REALTIME
    {
        const std::vector<int>& were = static_cast<const CvSegments&>(previous).ids_;
        const auto found = std::ranges::find(were, ids_[place]);
        return found != were.end()
                   ? std::optional(static_cast<std::size_t>(found - were.begin()))
                   : std::nullopt;
    }
    [[nodiscard]] static std::size_t input(std::size_t place, Segment::Setting setting) noexcept
        EVENFLOW_REALTIME
    {
        return Segments::segment + place * Segment::count + setting;
    }
    [[nodiscard]] double of(const CvStretch& stretch, Segment::Setting setting) const noexcept
        EVENFLOW_REALTIME
    {
        return value(stretch, input(*place_, setting)).first;
    }
    [[nodiscard]] bool is_on(const CvStretch& stretch, std::size_t setting) const noexcept
        EVENFLOW_REALTIME
    {
        return value(stretch, setting).first >= 0.5;
    }
    void read_kind(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        kind_ = static_cast<SegmentKind>(static_cast<int>(of(stretch, Segment::type) + 0.5));
    }
    // What its value moves by.
    [[nodiscard]] const Progress& way() const noexcept EVENFLOW_REALTIME
    {
        return kind_ == SegmentKind::ramp ? time_ : glide_;
    }

    // Those of the loop, or all.
    struct Range {
        std::size_t first = 0;
        std::size_t last = 0;
        bool looped = false;
    };
    [[nodiscard]] Range range(const CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        if (!is_on(stretch, Segments::looped)) {
            return {.last = count_ - 1};
        }
        const auto place = [&](Segments::Setting setting) noexcept EVENFLOW_REALTIME {
            const long one = std::lround(value(stretch, setting).first) - 1;
            return std::min(static_cast<std::size_t>(std::max(one, 0L)), count_ - 1);
        };
        const std::size_t first = place(Segments::loop_from);
        return {.first = first,
                .last = std::max(first, place(Segments::loop_to)),
                .looped = true};
    }

    // In frames, by the settings of the segment as they are now.
    [[nodiscard]] double segment_frames(const CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        return of(stretch, Segment::sync) >= 0.5
                   ? detail::synced_frames(stretch.time(), of(stretch, Segment::note))
                   : of(stretch, Segment::time) * sample_rate_;
    }
    [[nodiscard]] double glide_frames(const CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        return of(stretch, Segment::glides) * sample_rate_;
    }
    void set_times(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        if (std::exchange(anew_, false)) {
            enter(stretch, *place_, 0.0);
            return;
        }
        time_.set(segment_frames(stretch));
        glide_.set(glide_frames(stretch));
    }

    // From the value it has.
    void enter(const CvStretch& stretch, std::size_t place, double over) noexcept
        EVENFLOW_REALTIME
    {
        place_ = place;
        read_kind(stretch);
        from_ = now_;
        time_.start(segment_frames(stretch), over);
        glide_.start(glide_frames(stretch), over);
    }
    // At the end of a segment, or where a gate moves it on.
    void go_to(const CvStretch& stretch, std::size_t place, double over = 0.0) noexcept
        EVENFLOW_REALTIME
    {
        if (place < count_) {
            enter(stretch, place, over);
        } else {
            place_.reset(); // it stays where it is
            pulse_.strike();
        }
    }
    void leave(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        // The part of a frame that is too much is taken off the next, so that none is lost.
        const double over =
            kind_ == SegmentKind::wait ? 0.0 : std::clamp(-time_.left(), 0.0, 1.0);
        const Range loop = range(stretch);
        const bool round = loop.looped && *place_ == loop.last
                           && (is_on(stretch, Segments::ever)
                               || !stretch.patched(Segments::gates)
                               || stretch.in(Segments::gates).on);
        if (round && loop.first == 0 && loop.last == count_ - 1) {
            pulse_.strike(); // that was a cycle (TOOL-66)
        }
        go_to(stretch, round ? loop.first : *place_ + 1, over);
    }
    [[nodiscard]] bool is_over(const CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        if (kind_ != SegmentKind::wait) {
            return time_.over();
        }
        return of(stretch, Segment::off) >= 0.5 && stretch.patched(Segments::gates)
               && !stretch.in(Segments::gates).on;
    }

    void hear_gate(const CvStretch& stretch, bool by_steps) noexcept EVENFLOW_REALTIME
    {
        const CvReading gate = stretch.in(Segments::gates);
        const bool patched = stretch.patched(Segments::gates);
        const bool song_starts = stretch.song_starts() && started_ != stretch.frame();
        if (song_starts) {
            started_ = stretch.frame();
            played_ = 0;
        }
        if (by_steps) {
            if (gate.rose) {
                step(stretch);
            }
            return;
        }
        if (patched ? gate.rose : song_starts || !begun_) {
            begun_ = true;
            if (patched && place_ && kind_ == SegmentKind::wait
                && of(stretch, Segment::off) < 0.5) {
                leave(stretch); // that is what it waits for
                return;
            }
            now_ = is_on(stretch, Segments::zero) ? 0.0 : now_;
            enter(stretch, 0, 0.0);
        } else if (patched && gate.fell && place_ && !is_on(stretch, Segments::ever)) {
            if (const Range loop = range(stretch); loop.looped && *place_ <= loop.last) {
                go_to(stretch, loop.last + 1);
            }
        }
    }
    void step(const CvStretch& stretch) noexcept EVENFLOW_REALTIME
    {
        const Range steps = range(stretch);
        const std::size_t count = steps.last - steps.first + 1;
        const auto direction =
            static_cast<StepDirection>(std::lround(value(stretch, Segments::order).first));
        if (played_ > 0 && played_ % steps_in_a_round(direction, count) == 0) {
            pulse_.strike();
        }
        if (played_ == 0 && is_on(stretch, Segments::zero)) {
            now_ = 0.0;
        }
        enter(stretch, steps.first + step_played(direction, count, played_++, seed_), 0.0);
    }

    // So many frames from now.
    [[nodiscard]] double value_at(const CvStretch& stretch, std::int64_t frames) const noexcept
        EVENFLOW_REALTIME
    {
        const CvReading level = stretch.in(input(*place_, Segment::volts));
        const double to = frames > 0 ? level.to : level.from; // at the end, that is
        const double part = way().at(frames);
        if (part >= 1.0) {
            return to;
        }
        const double bend =
            kind_ == SegmentKind::ramp ? of(stretch, Segment::bends) : 0.0;
        return from_ + (to - from_) * bent(part, bend);
    }
    [[nodiscard]] bool moves_straight(const CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        const bool moves = !way().over();
        if (moves && kind_ == SegmentKind::ramp && of(stretch, Segment::bends) != 0.0) {
            return false;
        }
        for (std::size_t n = 0; n < Segments::segment; ++n) {
            if (n != Segments::gates && !stretch.stands(n)) {
                return false;
            }
        }
        for (std::size_t n = 0; n < Segment::count; ++n) {
            const auto setting = static_cast<Segment::Setting>(n);
            // What it follows once it is there may move.
            if ((setting != Segment::volts || moves) && !stretch.stands(input(*place_, setting))) {
                return false;
            }
        }
        return true;
    }

    std::size_t count_;
    std::vector<int> ids_;
    std::uint64_t seed_;
    double sample_rate_ = 48000.0;
    bool begun_ = false;
    std::int64_t started_ = never;     // the frame at which the song did
    std::uint64_t played_ = 0;         // how many steps since then
    std::optional<std::size_t> place_; // the segment that runs
    SegmentKind kind_ = SegmentKind::ramp; // its own, in this stretch
    bool anew_ = false;                // another has come in its place
    double now_ = 0.0;
    double from_ = 0.0; // its value as the segment started
    Progress time_;
    Progress glide_;
    CvPulse pulse_; // at the end of the last
};

std::optional<std::size_t> place_of(const Segments& tool, int id)
{
    const auto found = std::ranges::find(tool.segments, id, &Segment::id);
    return found != tool.segments.end()
               ? std::optional(static_cast<std::size_t>(found - tool.segments.begin()))
               : std::nullopt;
}

// Which segments a loop is round, while they are changed.
class LoopKept {
public:
    explicit LoopKept(Segments& tool) : tool_(tool)
    {
        const auto count = static_cast<int>(tool.segments.size());
        const int first = std::clamp(tool.loop_first, 1, count);
        for (int n = first; n <= std::clamp(tool.loop_last, first, count); ++n) {
            ids_.push_back(tool.segments[static_cast<std::size_t>(n - 1)].id);
        }
    }
    LoopKept(const LoopKept&) = delete;
    LoopKept& operator=(const LoopKept&) = delete;
    ~LoopKept()
    {
        int first = 0;
        int last = 0;
        for (std::size_t n = 0; n < tool_.segments.size(); ++n) {
            if (std::ranges::count(ids_, tool_.segments[n].id) > 0) {
                last = static_cast<int>(n) + 1;
                first = first == 0 ? last : first;
            }
        }
        tool_.loop = tool_.loop && first > 0;
        tool_.loop_first = std::max(first, 1);
        tool_.loop_last = std::max(last, 1);
    }

private:
    Segments& tool_;
    std::vector<int> ids_;
};

} // namespace

void check_settings(const Segments& tool)
{
    detail::check_for_project(tool);
    std::set<int> ids;
    for (const Segment& each : tool.segments) {
        if (!ids.insert(each.id).second) {
            throw std::invalid_argument("Project: two segments have the same id");
        }
    }
}

Segments Segments::usual()
{
    Segments tool;
    tool.segments = {
        {.id = 1, .level = 10.0, .time_s = 0.1},
        {.id = 2, .kind = SegmentKind::wait, .level = 5.0, .glide_s = 0.2, .until_off = true},
        {.id = 3, .time_s = 0.5}};
    return tool;
}

bool Segments::insert(std::size_t at, Segment made)
{
    if (segments.size() == max_segments) {
        return false;
    }
    const LoopKept kept(*this);
    made.id = 1 + std::ranges::max_element(segments, {}, &Segment::id)->id;
    segments.insert(segments.begin()
                        + static_cast<std::ptrdiff_t>(std::min(at, segments.size())),
                    made);
    return true;
}

bool Segments::remove(std::size_t at)
{
    if (segments.size() == 1 || at >= segments.size()) {
        return false;
    }
    const LoopKept kept(*this);
    segments.erase(segments.begin() + static_cast<std::ptrdiff_t>(at));
    return true;
}

void Segments::move(std::size_t from, std::size_t to)
{
    const LoopKept kept(*this);
    const Segment moved = segments.at(from);
    segments.erase(segments.begin() + static_cast<std::ptrdiff_t>(from));
    segments.insert(segments.begin()
                        + static_cast<std::ptrdiff_t>(std::min(to, segments.size())),
                    moved);
}

std::optional<std::size_t> Segments::moved_setting(const Segments& now, std::size_t setting) const
{
    if (setting < segment) {
        return setting;
    }
    const std::size_t place = (setting - segment) / Segment::count;
    if (place >= segments.size()) {
        return std::nullopt;
    }
    const auto to = place_of(now, segments[place].id);
    return to ? std::optional(segment + *to * Segment::count
                              + (setting - segment) % Segment::count)
              : std::nullopt;
}

std::optional<std::size_t> Segments::moved_output(const Segments& now, std::size_t output) const
{
    if (output < gate) {
        return output;
    }
    const std::size_t place = output - gate;
    const auto to =
        place < segments.size() ? place_of(now, segments[place].id) : std::nullopt;
    return to ? std::optional(gate + *to) : std::nullopt;
}

std::span<const EffectSetting> Segments::settings() const noexcept
{
    return std::span<const EffectSetting>(segments_settings)
        .first(segment + segments.size() * Segment::count);
}

std::string Segments::output_name(std::size_t output) const
{
    return output == curve ? "Curve"
           : output == rise ? "Rise"
           : output == fall ? "Fall"
           : output == end ? "EOC"
                           : "Gate " + std::to_string(output - gate + 1);
}

std::unique_ptr<CvModule> Segments::module(const ModuleMaking& making) const
{
    return std::make_unique<CvSegments>(*this, making.seed);
}

} // namespace evenflow::engine
