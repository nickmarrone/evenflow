// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/voice_tuner.hpp>

#include <evenflow/engine/cv.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

namespace {

// How long a voltage and what it plays take to settle, over the way there and back.
constexpr double settle_seconds = 0.02;
// How long a gate is closed between two notes.
constexpr double closed_seconds = 0.005;
// How much longer than it takes to tell a pitch the tuner waits for one, and for one to be
// steady.
constexpr double wait_seconds = 1.5;
// How many polls the outputs may take to come free from the tuner before.
constexpr int most_waits = 100;

double hz_of(double note)
{
    return 440.0 * std::exp2((note - 69.0) / 12.0);
}

double asked_for(int note, const engine::PitchGateDevice& device)
{
    return (note - device.reference_note) / 12.0;
}

} // namespace

double VoiceTuner::Voice::was_cents() const
{
    double largest = 0.0;
    for (const Point& point : points) {
        largest = std::max(largest, std::abs(point.was_cents.value_or(0.0)));
    }
    return largest;
}

bool VoiceTuner::Drift::in_tune() const
{
    return std::ranges::all_of(cents, [](double off) { return std::abs(off) <= small_cents; });
}

std::optional<double> VoiceTuner::Drift::all_by() const
{
    if (cents.empty()) {
        return std::nullopt;
    }
    const auto [least, most] = std::ranges::minmax(cents);
    if (most - least > small_cents) {
        return std::nullopt;
    }
    return (least + most) / 2.0;
}

engine::PitchTable VoiceTuner::moved(engine::PitchTable table, double cents)
{
    for (engine::PitchTable::Point& point : table.points) {
        point.added -= cents / 1'200.0;
    }
    return table;
}

engine::PitchTable VoiceTuner::Voice::table() const
{
    engine::PitchTable table;
    for (const Point& point : points) {
        if (point.is_cents) {
            table.points.push_back({.volts = point.asked_volts, .added = point.added});
        }
    }
    return table;
}

std::string VoiceTuner::problem(const engine::PitchGateDevice& device, const Settings& settings)
{
    if (settings.voices.empty()) {
        return "Choose a voice to tune.";
    }
    for (std::size_t n = 0; n < settings.voices.size(); ++n) {
        const std::size_t voice = settings.voices[n];
        const std::string named = "Voice " + std::to_string(voice + 1);
        if (voice >= device.voices.size() || !device.voices[voice].pitch) {
            return named + " has no pitch output.";
        }
        for (std::size_t other = 0; other < n; ++other) {
            const std::size_t before = settings.voices[other];
            if (device.voices[before].pitch == device.voices[voice].pitch) {
                return named + " has the same pitch output as voice "
                       + std::to_string(before + 1) + ".";
            }
        }
    }
    if (settings.step < 1 || settings.lowest + settings.step > settings.highest) {
        return "Choose a highest note above the lowest one.";
    }
    // What hear_pitch() hears, from 16 Hz to 8 kHz, with room for an oscillator that is off.
    constexpr int c0 = 12;
    constexpr int c8 = 108;
    if (settings.lowest < c0 || settings.highest > c8) {
        return "Choose notes from C0 to C8: the pitch of others cannot be heard.";
    }
    return {};
}

VoiceTuner::Notes VoiceTuner::notes_within(const engine::CvOutput& pitch,
                                           const engine::PitchGateDevice& device)
{
    constexpr int c1 = 24;
    constexpr int c7 = 96;
    // Some room for what is added.
    constexpr double room = 0.97;
    const engine::CvCalibration& calibration = pitch.calibration;
    const double low = calibration.offset_volts - room * pitch.span_volts * calibration.gain;
    const double high = calibration.offset_volts + room * pitch.span_volts * calibration.gain;
    const int reference = device.reference_note;
    return {.lowest = std::max(c1, reference + static_cast<int>(std::ceil(12.0 * low))),
            .highest = std::min(c7, reference + static_cast<int>(std::floor(12.0 * high)))};
}

VoiceTuner::VoiceTuner(engine::Engine& engine, const engine::PitchGateDevice& device,
                       Settings settings)
    : engine_(engine), device_(device), settings_(std::move(settings)),
      sample_rate_(engine.device_rate())
{
    const auto place_of =
        [this](const std::optional<std::string>& name) -> std::optional<std::size_t> {
        const auto& outputs = engine_.connections().cv_outputs;
        if (!name || std::ranges::find(outputs, *name, &engine::CvOutput::name) == outputs.end()) {
            return std::nullopt;
        }
        const auto held = std::ranges::find(held_, *name);
        if (held != held_.end()) {
            return static_cast<std::size_t>(held - held_.begin());
        }
        held_.push_back(*name);
        return held_.size() - 1;
    };
    for (const engine::PitchGateVoiceOutputs& voice : device_.voices) {
        outputs_.push_back({.pitch = place_of(voice.pitch),
                            .gate = place_of(voice.gate),
                            .velocity = place_of(voice.velocity)});
    }
    if (!problem(device_, settings_).empty()) {
        step_ = Step::stopped;
        return;
    }
    for (const std::size_t voice : settings_.voices) {
        if (!outputs_[voice].pitch) {
            step_ = Step::stopped;
            return;
        }
        Voice& made = voices_.emplace_back();
        made.voice = voice;
        for (int note = settings_.lowest; note <= settings_.highest; note += settings_.step) {
            Point& point = made.points.emplace_back();
            point.note = note;
            point.asked_volts = asked_for(note, device_);
        }
    }
    (void)hold_outputs();
}

VoiceTuner::~VoiceTuner()
{
    if (holds_) {
        link().end();
    }
}

bool VoiceTuner::hold_outputs()
{
    holds_ = engine_.begin_oscillator_link(held_, settings_.input);
    if (holds_) {
        if (step_ == Step::comparing) {
            compare_voice();
        } else {
            (void)play(0.0);
            set_gate(true);
            listen_anew();
        }
    }
    return holds_;
}

double VoiceTuner::wanted_hz(double volts) const noexcept
{
    return hz_of(device_.reference_note + 12.0 * volts);
}

double VoiceTuner::wanted_hz() const noexcept
{
    return wanted_hz(0.0);
}

int VoiceTuner::note() const noexcept
{
    const Step step = step_ == Step::trouble ? before_ : step_;
    const bool checks = step == Step::checking || step == Step::comparing;
    if (checks && check_ < checks_.size()) {
        return device_.reference_note + static_cast<int>(std::lround(12.0 * checks_[check_]));
    }
    if (step_ == Step::by_hand || voice_ >= voices_.size()
        || point_ >= voices_[voice_].points.size()) {
        return device_.reference_note;
    }
    return voices_[voice_].points[point_].note;
}

// ---- What is played and heard ------------------------------------------------------------

bool VoiceTuner::play(double volts)
{
    if (!link().set(*outputs_[voices_[voice_].voice].pitch, volts)) {
        return false;
    }
    volts_ = volts;
    return true;
}

void VoiceTuner::set_gate(bool open)
{
    const Outputs& outputs = outputs_[voices_[voice_].voice];
    if (outputs.gate) {
        (void)link().set(*outputs.gate, open ? device_.gate_volts : 0.0);
    }
    if (outputs.velocity) {
        (void)link().set(*outputs.velocity, open ? device_.velocity_max_volts : 0.0);
    }
}

void VoiceTuner::listen_anew()
{
    sound_.clear();
    (void)link().take(sound_);
    sound_.clear();
    // What was played before this is on its way still: in the block that runs now, in the
    // next one, and in the cables.
    left_out_ = settings_.round_trip_frames + 2 * std::size_t{engine_.device_block_frames()}
                + static_cast<std::size_t>(settle_seconds * sample_rate_);
    listened_ = 0;
    looked_at_ = 0;
    moved_.reset();
}

void VoiceTuner::strike(double volts)
{
    if (!play(volts)) {
        fail(Trouble::beyond_span);
        return;
    }
    set_gate(false);
    listen_anew();
    left_out_ = static_cast<std::size_t>(closed_seconds * sample_rate_);
    opens_ = true;
}

bool VoiceTuner::poll()
{
    if (step_ == Step::done || step_ == Step::compared || step_ == Step::stopped) {
        return false;
    }
    if (!holds_) {
        if (hold_outputs() || ++waited_ < most_waits) {
            return false;
        }
        stop();
        return true;
    }
    if (!link().running()) {
        stop();
        return true;
    }
    const std::size_t before = sound_.size();
    if (!link().take(sound_)) {
        // There is a hole in it.
        const bool opens = opens_;
        listen_anew();
        opens_ = opens;
        return false;
    }
    if (step_ == Step::trouble) {
        sound_.clear();
        return false;
    }
    const std::size_t dropped = std::min(left_out_, sound_.size());
    left_out_ -= dropped;
    sound_.erase(sound_.begin(), sound_.begin() + static_cast<std::ptrdiff_t>(dropped));
    listened_ += sound_.size() - before; // of which none is there while some are left out
    if (opens_) {
        if (left_out_ == 0) {
            opens_ = false;
            set_gate(true);
            listen_anew();
        }
        return false;
    }
    if (step_ == Step::by_hand) {
        const std::size_t looked = looked_at_;
        hear_by_hand();
        return looked_at_ != looked;
    }
    const bool checks = step_ == Step::checking || step_ == Step::comparing;
    const double wanted =
        checks
            ? wanted_hz(checks_[check_])
            : wanted_hz(voices_[voice_].points[point_].asked_volts);
    const auto pitch = steady_pitch(wanted);
    if (!pitch) {
        return step_ == Step::trouble;
    }
    if (checks) {
        const double cents = engine::cents_above(pitch->hz, wanted);
        largest_ = std::max(largest_, std::abs(cents));
        if (step_ == Step::comparing) {
            drifts_[voice_].cents.push_back(cents);
        }
        next_check();
    } else {
        hear_point(*pitch);
    }
    return true;
}

void VoiceTuner::hear_by_hand()
{
    // A little less exact, so that it follows the knob.
    const auto frames = static_cast<std::size_t>(
        sample_rate_ * std::max(engine::HeardPitch::least_seconds, 8.0 / wanted_hz()));
    if (sound_.size() < frames
        || listened_ - looked_at_ < static_cast<std::size_t>(0.1 * sample_rate_)) {
        return;
    }
    looked_at_ = listened_;
    sound_.erase(sound_.begin(), sound_.end() - static_cast<std::ptrdiff_t>(frames));
    heard_ = engine::hear_pitch(sound_, sample_rate_);
}

std::optional<engine::HeardPitch> VoiceTuner::steady_pitch(double wanted)
{
    // Some more, for one that is too low.
    const double seconds = 1.05
                           * std::max(engine::HeardPitch::least_seconds,
                                      engine::HeardPitch::least_periods / wanted);
    const auto frames = static_cast<std::size_t>(seconds * sample_rate_);
    if (sound_.size() < frames || (looked_at_ > 0 && listened_ - looked_at_ < frames / 4)) {
        return std::nullopt;
    }
    looked_at_ = listened_;
    sound_.erase(sound_.begin(), sound_.end() - static_cast<std::ptrdiff_t>(frames));
    const auto pitch = engine::hear_pitch(sound_, sample_rate_);
    if (pitch && pitch->steady()) {
        return pitch;
    }
    if (pitch) {
        moved_ = pitch->moves_cents;
    } else {
        moved_.reset();
    }
    if (static_cast<double>(listened_) > (seconds + wait_seconds) * sample_rate_) {
        fail(moved_ ? Trouble::not_steady : Trouble::nothing_heard, moved_.value_or(0.0));
    }
    return std::nullopt;
}

// ---- One voice after another -------------------------------------------------------------

void VoiceTuner::go_on()
{
    if (step_ == Step::by_hand && holds_) {
        begin_voice();
    }
}

void VoiceTuner::begin_voice()
{
    step_ = Step::measuring;
    point_ = 0;
    played_.clear();
    begin_point();
}

double VoiceTuner::expected_addition(double asked_volts) const
{
    // It goes on as the points before it did.
    const Point* last = nullptr;
    const Point* one_before = nullptr;
    for (const Point& point : voices_[voice_].points) {
        if (point.is_cents) {
            one_before = std::exchange(last, &point);
        }
    }
    if (last == nullptr) {
        const double by_hand =
            voice_ == 0 && heard_ ? engine::cents_above(heard_->hz, wanted_hz()) : 0.0;
        return std::abs(by_hand) < 100.0 ? -by_hand / 1'200.0 : 0.0;
    }
    if (one_before == nullptr) {
        return last->added;
    }
    return last->added
           + (last->added - one_before->added) * (asked_volts - last->asked_volts)
                 / (last->asked_volts - one_before->asked_volts);
}

void VoiceTuner::begin_point()
{
    step_ = Step::measuring;
    tries_ = 0;
    best_cents_.reset();
    Point& point = voices_[voice_].points[point_];
    point.was_cents.reset();
    strike(point.asked_volts + expected_addition(point.asked_volts));
}

std::optional<VoiceTuner::Trouble> VoiceTuner::odd_answer(const Played& now) const
{
    // Set against the last voltage that was a semitone away or more.
    const auto before =
        std::find_if(played_.rbegin(), played_.rend(), [&now](const Played& played) {
            return std::abs(played.volts - now.volts) >= 0.08;
        });
    if (before == played_.rend()) {
        return std::nullopt;
    }
    const double octaves_per_volt = (now.octaves - before->octaves) / (now.volts - before->volts);
    if (octaves_per_volt < -0.1) {
        return Trouble::wrong_way;
    }
    if (octaves_per_volt < 0.25) {
        return Trouble::does_not_move;
    }
    return std::nullopt;
}

void VoiceTuner::hear_point(const engine::HeardPitch& pitch)
{
    Point& point = voices_[voice_].points[point_];
    const Played now{.volts = volts_, .octaves = std::log2(pitch.hz / wanted_hz())};
    const double cents = 1'200.0 * (now.octaves - point.asked_volts);
    const bool set_against = std::ranges::any_of(played_, [&now](const Played& played) {
        return std::abs(played.volts - now.volts) >= 0.08;
    });
    const std::optional<Trouble> odd = odd_answer(now);
    // How far a volt takes it here.
    double octaves_per_volt = 1.0;
    if (!played_.empty() && std::abs(played_.back().volts - now.volts) > 0.002) {
        octaves_per_volt = std::clamp((now.octaves - played_.back().octaves)
                                          / (now.volts - played_.back().volts),
                                      0.5, 2.0);
    }
    played_.push_back(now);
    if (odd) {
        fail(*odd);
        return;
    }
    if (std::abs(cents) > 1'200.0) {
        // Whether it hears the voltage at all is known only from another one.
        if (set_against || !play(volts_ - std::copysign(0.25, cents))) {
            fail(Trouble::octave_off);
        } else {
            listen_anew();
        }
        return;
    }
    if (!point.was_cents) {
        point.was_cents = cents - 1'200.0 * octaves_per_volt * (volts_ - point.asked_volts);
    }
    ++tries_;
    if (!best_cents_ || std::abs(cents) < std::abs(*best_cents_)) {
        best_cents_ = cents;
        best_added_ = volts_ - point.asked_volts;
    }
    if (std::abs(cents) <= right_cents || tries_ == most_tries) {
        point.is_cents = best_cents_;
        point.added = best_added_;
        next_point();
        return;
    }
    if (!play(volts_ - cents / 1'200.0 / octaves_per_volt)) {
        fail(Trouble::beyond_span);
        return;
    }
    listen_anew();
}

void VoiceTuner::next_point()
{
    ++point_;
    if (point_ < voices_[voice_].points.size()) {
        begin_point();
    } else {
        begin_check();
    }
}

void VoiceTuner::begin_check()
{
    const engine::PitchTable table = voices_[voice_].table();
    checks_.clear();
    check_ = 0;
    largest_ = 0.0;
    for (std::size_t n = 1; n < table.points.size(); ++n) {
        const double from = 12.0 * table.points[n - 1].volts;
        const double to = 12.0 * table.points[n].volts;
        // One between the two, now next to the one, now to the other.
        if (to - from > 1.5) {
            checks_.push_back((n % 2 == 0 ? from + 1.0 : to - 1.0) / 12.0);
        }
    }
    if (checks_.empty()) {
        for (const Point& point : voices_[voice_].points) {
            largest_ = std::max(largest_, std::abs(point.is_cents.value_or(0.0)));
        }
        finish_voice();
        return;
    }
    step_ = Step::checking;
    play_check();
}

engine::PitchTable VoiceTuner::checked_table() const
{
    const Step step = step_ == Step::trouble ? before_ : step_;
    return step == Step::comparing ? tables_[voice_] : voices_[voice_].table();
}

void VoiceTuner::play_check()
{
    const double asked = checks_[check_];
    strike(asked + checked_table().added_at(asked));
}

void VoiceTuner::compare(std::vector<engine::PitchTable> tables)
{
    if (step_ != Step::by_hand || tables.size() != voices_.size()
        || std::ranges::any_of(tables, [](const engine::PitchTable& table) {
               return table.points.size() < engine::PitchTable::least_points;
           })) {
        return;
    }
    tables_ = std::move(tables);
    for (const Voice& voice : voices_) {
        drifts_.push_back({.voice = voice.voice});
    }
    step_ = Step::comparing;
    if (holds_) {
        compare_voice();
    }
}

void VoiceTuner::compare_voice()
{
    const engine::PitchTable& table = tables_[voice_];
    const double from = table.points.front().volts;
    const double span = table.points.back().volts - from;
    checks_.clear();
    check_ = 0;
    // Not the lowest notes, which take long.
    for (const double part : {0.3, 0.6, 0.9}) {
        checks_.push_back(std::round(12.0 * (from + part * span)) / 12.0);
    }
    play_check();
}

void VoiceTuner::next_check()
{
    ++check_;
    if (check_ < checks_.size()) {
        play_check();
    } else {
        finish_voice();
    }
}

void VoiceTuner::finish_voice()
{
    const bool compares = step_ == Step::comparing;
    if (!compares) {
        voices_[voice_].left_cents = largest_;
    }
    set_gate(false);
    if (voice_ + 1 < voices_.size()) {
        ++voice_;
        if (compares) {
            compare_voice();
        } else {
            begin_voice();
        }
        return;
    }
    step_ = compares ? Step::compared : Step::done;
    link().end();
    holds_ = false;
}

// ---- When it does not work ---------------------------------------------------------------

void VoiceTuner::fail(Trouble trouble, double moves_cents)
{
    before_ = step_;
    trouble_ = trouble;
    moves_cents_ = moves_cents;
    opens_ = false;
    step_ = Step::trouble;
}

void VoiceTuner::try_again()
{
    if (step_ != Step::trouble) {
        return;
    }
    // The user may have changed the oscillator.
    played_.clear();
    step_ = before_;
    if (step_ != Step::measuring) {
        play_check();
    } else {
        begin_point();
    }
}

void VoiceTuner::skip()
{
    if (step_ != Step::trouble) {
        return;
    }
    step_ = before_;
    if (step_ != Step::measuring) {
        next_check();
    } else {
        next_point();
    }
}

void VoiceTuner::stop()
{
    if (step_ == Step::done || step_ == Step::compared) {
        return;
    }
    step_ = Step::stopped;
    voices_.clear();
    heard_.reset();
    if (holds_) {
        link().end();
        holds_ = false;
    }
}

} // namespace evenflow::app
