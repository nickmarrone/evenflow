// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/tuner_model.hpp>

#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace evenflow::app {

namespace {

using Step = VoiceTuner::Step;
using Trouble = VoiceTuner::Trouble;

// With that many places, and never "-0".
std::string decimal(double value, int places, bool with_sign = false)
{
    const double scale = std::pow(10.0, places);
    double rounded = std::round(value * scale) / scale;
    if (rounded == 0.0) {
        rounded = 0.0;
    }
    std::array<char, 48> text{};
    (void)std::snprintf(text.data(), text.size(), with_sign && rounded > 0.0 ? "+%.*f" : "%.*f",
                        places, rounded);
    return text.data();
}

std::string cents_text(double cents)
{
    return decimal(cents, std::abs(cents) < 9.95 ? 1 : 0);
}

// The note a pitch is nearest to.
std::string note_of(double hz)
{
    const double note = 69.0 + 12.0 * std::log2(hz / 440.0);
    return pitch_name(std::clamp(static_cast<int>(std::lround(note)), 0, 127));
}

std::string voice_text(std::size_t voice)
{
    return "Voice " + std::to_string(voice + 1);
}

const engine::CvOutput* output_named(const engine::Engine& engine,
                                     const std::optional<std::string>& name)
{
    const auto& outputs = engine.connections().cv_outputs;
    const auto found =
        name ? std::ranges::find(outputs, *name, &engine::CvOutput::name) : outputs.end();
    return found != outputs.end() ? &*found : nullptr;
}

} // namespace

TunerModel::TunerModel(engine::Engine& engine, Links links)
    : engine_(engine), links_(std::move(links))
{
    if (const auto device = links_.device()) {
        device_ = *device;
    }
    for (std::size_t voice = 0; voice < device_.voices.size(); ++voice) {
        // Of two on one output, the first.
        const bool shared =
            std::ranges::any_of(settings_.voices, [this, voice](std::size_t earlier) {
                return device_.voices[earlier].pitch == device_.voices[voice].pitch;
            });
        if (!shared) {
            choose(voice, true);
        }
    }
    if (!settings_.voices.empty()) {
        const engine::PitchGateVoiceOutputs& first = device_.voices[settings_.voices.front()];
        const VoiceTuner::Notes notes =
            VoiceTuner::notes_within(*output_named(engine_, first.pitch), device_);
        settings_.lowest = notes.lowest;
        settings_.highest = notes.highest;
        name_ = first.pitch_table.value_or("Oscillator");
    }
    begin();
}

void TunerModel::begin()
{
    tuner_.reset(); // it lets go of the outputs before the next one takes them
    measured_.clear();
    compared_.clear();
    failed_.clear();
    const auto device = links_.device();
    if (!device) {
        problem_ = "The pitch and gate device is gone.";
        return;
    }
    device_ = *device;
    std::erase_if(settings_.voices, [this](std::size_t voice) { return !can_tune(voice); });
    problem_ = VoiceTuner::problem(device_, settings_);
    if (problem_.empty()) {
        settings_.round_trip_frames = links_.round_trip(settings_.input);
        tuner_ = std::make_unique<VoiceTuner>(engine_, device_, settings_);
    }
}

bool TunerModel::poll()
{
    if (!tuner_ || !tuner_->poll()) {
        return false;
    }
    if (tuner_->step() == Step::done) {
        measured_ = tuner_->voices();
    }
    return true;
}

void TunerModel::close()
{
    tuner_.reset();
}

// ---- What to tune ------------------------------------------------------------------------

bool TunerModel::can_tune(std::size_t voice) const
{
    return voice < device_.voices.size()
           && output_named(engine_, device_.voices[voice].pitch) != nullptr;
}

bool TunerModel::is_chosen(std::size_t voice) const
{
    return std::ranges::find(settings_.voices, voice) != settings_.voices.end();
}

void TunerModel::choose(std::size_t voice, bool chosen)
{
    if (chosen == is_chosen(voice) || !can_tune(voice)) {
        return;
    }
    if (chosen) {
        settings_.voices.push_back(voice);
        std::ranges::sort(settings_.voices);
    } else {
        std::erase(settings_.voices, voice);
    }
    if (tuner_ || !problem_.empty()) {
        begin();
    }
}

void TunerModel::set_input(std::uint32_t input)
{
    if (input != settings_.input) {
        settings_.input = input;
        begin();
    }
}

bool TunerModel::set_lowest(const std::string& name)
{
    const std::optional<int> note = pitch_named(name);
    if (note && *note != settings_.lowest) {
        settings_.lowest = *note;
        begin();
    }
    return note.has_value();
}

bool TunerModel::set_highest(const std::string& name)
{
    const std::optional<int> note = pitch_named(name);
    if (note && *note != settings_.highest) {
        settings_.highest = *note;
        begin();
    }
    return note.has_value();
}

void TunerModel::set_semitones(int step)
{
    if (step != settings_.step) {
        settings_.step = step;
        begin();
    }
}

void TunerModel::set_name(const std::string& name)
{
    if (!name.empty()) {
        name_ = name;
    }
}

// ---- What it shows -----------------------------------------------------------------------

TunerModel::Stage TunerModel::stage() const noexcept
{
    if (!tuner_ || tuner_->step() == Step::by_hand || tuner_->step() == Step::stopped) {
        return Stage::by_hand;
    }
    return tuner_->step() == Step::done || tuner_->step() == Step::compared ? Stage::done
                                                                            : Stage::measures;
}

bool TunerModel::has_trouble() const noexcept
{
    return !problem_.empty() || !failed_.empty()
           || (tuner_ && (tuner_->step() == Step::trouble || tuner_->step() == Step::stopped));
}

bool TunerModel::was_compared() const noexcept
{
    return tuner_ && tuner_->step() == Step::compared;
}

std::optional<double> TunerModel::cents() const
{
    if (!tuner_ || tuner_->step() != Step::by_hand || !tuner_->heard()) {
        return std::nullopt;
    }
    return engine::cents_above(tuner_->heard()->hz, tuner_->wanted_hz());
}

std::string TunerModel::large() const
{
    if (!tuner_ || tuner_->step() == Step::stopped) {
        return "-";
    }
    switch (tuner_->step()) {
    case Step::by_hand: {
        const std::optional<double> off = cents();
        return off ? decimal(*off, 0, true) : "-";
    }
    case Step::done: {
        double largest = 0.0;
        for (const VoiceTuner::Voice& voice : tuner_->voices()) {
            largest = std::max(largest, voice.left_cents);
        }
        return decimal(largest, 1);
    }
    case Step::compared: {
        double largest = 0.0;
        for (const VoiceTuner::Drift& drift : tuner_->drifts()) {
            for (const double off : drift.cents) {
                largest = std::max(largest, std::abs(off));
            }
        }
        return decimal(largest, 1);
    }
    default:
        return pitch_name(tuner_->note());
    }
}

std::string TunerModel::below() const
{
    if (!tuner_ || tuner_->step() == Step::stopped) {
        return {};
    }
    switch (tuner_->step()) {
    case Step::by_hand: {
        const std::optional<double> off = cents();
        if (!off) {
            return "Nothing is heard";
        }
        return std::abs(*off) < 0.5 ? "cents: it is right"
               : *off > 0.0         ? "cents too high"
                                    : "cents too low";
    }
    case Step::done:
        return "cents is the largest error left";
    case Step::compared:
        return "cents is the largest error now";
    case Step::checking:
        return "Between the notes of the table";
    case Step::comparing:
        return "Three notes of each voice";
    case Step::measuring:
    case Step::trouble: {
        // What the last one came to.
        const VoiceTuner::Voice* const voice = shown_voice();
        if (tuner_->step() == Step::measuring && voice != nullptr) {
            for (std::size_t n = std::min(tuner_->point(), voice->points.size()); n > 0; --n) {
                const VoiceTuner::Point& point = voice->points[n - 1];
                if (point.is_cents) {
                    return pitch_name(point.note) + ": " + decimal(std::abs(*point.is_cents), 1)
                           + " cents off, was "
                           + cents_text(std::abs(point.was_cents.value_or(0.0)));
                }
            }
        }
        return {};
    }
    case Step::stopped:
        break;
    }
    return {};
}

std::string TunerModel::heard_text() const
{
    if (!cents()) {
        return {};
    }
    const double hz = tuner_->heard()->hz;
    return note_of(hz) + ", " + decimal(hz, hz < 100.0 ? 2 : 1) + " Hz";
}

std::size_t TunerModel::voice_now() const noexcept
{
    return settings_.voices[std::min(tuner_->voice(), settings_.voices.size() - 1)];
}

std::string TunerModel::headline() const
{
    if (!failed_.empty()) {
        return "The table could not be kept";
    }
    if (!tuner_) {
        return problem_.empty() ? std::string() : "It cannot begin";
    }
    switch (tuner_->step()) {
    case Step::by_hand:
        return voice_text(voice_now()) + " is at 0 V";
    case Step::stopped:
        return "The tuner has stopped";
    case Step::trouble:
        switch (tuner_->trouble()) {
        case Trouble::nothing_heard:
            return "Nothing is heard";
        case Trouble::not_steady:
            return "The pitch is not steady";
        case Trouble::does_not_move:
            return "The pitch does not follow the voltage";
        case Trouble::wrong_way:
            return "The pitch goes down as the voltage goes up";
        case Trouble::octave_off:
            return "It is more than an octave off";
        case Trouble::beyond_span:
            return "The output cannot give that voltage";
        }
        return {};
    default:
        return {};
    }
}

std::string TunerModel::advice() const
{
    if (!failed_.empty()) {
        return failed_;
    }
    if (!tuner_) {
        return problem_;
    }
    if (tuner_->step() == Step::stopped) {
        return "The audio changed, or all sound was stopped. Nothing was kept.";
    }
    if (tuner_->step() != Step::trouble) {
        return {};
    }
    switch (tuner_->trouble()) {
    case Trouble::nothing_heard:
        return "Is the oscillator in this input, and its volume up?";
    case Trouble::not_steady:
        return "Is vibrato or a filter on? It moves by " + cents_text(tuner_->moves_cents())
               + " cents.";
    case Trouble::does_not_move:
        return "Is the cable in the 1 V/octave input?";
    case Trouble::wrong_way:
        return "Is the voltage inverted on its way?";
    case Trouble::octave_off:
        return "Turn the oscillator nearer to the note.";
    case Trouble::beyond_span:
        return "Skip this note, or stop and choose fewer notes.";
    }
    return {};
}

std::string TunerModel::text() const
{
    if (!tuner_) {
        return {};
    }
    switch (tuner_->step()) {
    case Step::by_hand: {
        const double wanted = tuner_->wanted_hz();
        std::string said = "It should be " + pitch_name(device_.reference_note) + ", "
                           + decimal(wanted, 2) + " Hz. Within "
                           + decimal(VoiceTuner::near_cents, 0) + " cents will do.";
        const bool all_have_gates =
            std::ranges::all_of(device_.voices, [this](const engine::PitchGateVoiceOutputs& each) {
                return !each.pitch || output_named(engine_, each.gate) != nullptr;
            });
        if (!all_have_gates && device_.voices.size() > 1) {
            said += "\nA voice has no gate output, so it sounds all the time: mute those that are "
                    "not being tuned.";
        }
        for (const std::size_t each : settings_.voices) {
            const engine::CvOutput* const output =
                output_named(engine_, device_.voices[each].pitch);
            if (output != nullptr && output->calibration == engine::CvCalibration{}) {
                said += "\n" + output->name
                        + " is not calibrated. That is fine, but calibrating it later makes the "
                          "table wrong.";
                break;
            }
        }
        return said;
    }
    case Step::trouble:
        return tuner_->point() == 0 ? std::string()
                                    : "The notes before it are kept until you stop.";
    case Step::done: {
        std::string said;
        for (const VoiceTuner::Voice& each : tuner_->voices()) {
            if (!said.empty()) {
                said += "\n";
            }
            said += each.table().points.size() < engine::PitchTable::least_points
                        ? voice_text(each.voice) + " has fewer than two notes: no table is kept."
                        : voice_text(each.voice) + " went from " + cents_text(each.was_cents())
                              + " cents to " + cents_text(each.left_cents) + ".";
        }
        return said;
    }
    case Step::compared: {
        std::string said;
        for (const VoiceTuner::Drift& drift : tuner_->drifts()) {
            if (!said.empty()) {
                said += "\n";
            }
            said += voice_text(drift.voice);
            if (drift.cents.empty()) {
                said += " was not heard. Tune it again.";
            } else if (drift.in_tune()) {
                said += " is in tune.";
            } else if (const std::optional<double> off = drift.all_by()) {
                said += std::string(" is ") + cents_text(std::abs(*off)) + " cents too "
                        + (*off > 0.0 ? "high" : "low")
                        + " all over, as when it gets warmer: its table can be moved by that.";
            } else {
                said += " is off by more at one note than at another. Tune it again.";
            }
        }
        return said;
    }
    default:
        return {};
    }
}

std::string TunerModel::progress_text() const
{
    return tuner_ ? "Voice " + std::to_string(tuner_->voice() + 1) + " of "
                        + std::to_string(settings_.voices.size())
                  : std::string();
}

std::string TunerModel::note_text() const
{
    const VoiceTuner::Voice* const voice = shown_voice();
    if (voice == nullptr || stage() != Stage::measures || !measured_.empty()
        || tuner_->point() >= voice->points.size()) {
        return {};
    }
    return "Note " + std::to_string(tuner_->point() + 1) + " of "
           + std::to_string(voice->points.size());
}

double TunerModel::progress() const
{
    const VoiceTuner::Voice* const voice = shown_voice();
    return voice == nullptr || voice->points.empty()
               ? 0.0
               : static_cast<double>(tuner_->point()) / static_cast<double>(voice->points.size());
}

const VoiceTuner::Voice* TunerModel::shown_voice() const noexcept
{
    if (!measured_.empty()) {
        return &measured_.front();
    }
    return tuner_ && tuner_->voice() < tuner_->voices().size() ? &tuner_->voices()[tuner_->voice()]
                                                               : nullptr;
}

bool TunerModel::asks_for_name() const noexcept
{
    return stage() == Stage::done && !measured_.empty();
}

// ---- What it does ------------------------------------------------------------------------

std::vector<engine::PitchTable> TunerModel::tables_in_use() const
{
    std::vector<engine::PitchTable> tables;
    for (const std::size_t voice : settings_.voices) {
        const engine::PitchGateVoiceOutputs& outputs = device_.voices[voice];
        const engine::CvOutput* const pitch = output_named(engine_, outputs.pitch);
        if (pitch == nullptr || !outputs.pitch_table) {
            return {};
        }
        const auto table =
            std::ranges::find(pitch->pitch_tables, *outputs.pitch_table, &engine::PitchTable::name);
        if (table == pitch->pitch_tables.end()) {
            return {};
        }
        tables.push_back(*table);
    }
    return tables;
}

// Those that were measured, or are in use, moved where the oscillator has moved. Empty if a
// voice is to be tuned again.
std::vector<engine::PitchTable> TunerModel::tables_to_keep() const
{
    std::vector<engine::PitchTable> tables = compared_;
    if (!was_compared()) {
        tables.clear();
        for (const VoiceTuner::Voice& voice : measured_) {
            tables.push_back(voice.table());
        }
        return tables;
    }
    const std::vector<VoiceTuner::Drift>& drifts = tuner_->drifts();
    for (std::size_t n = 0; n < tables.size(); ++n) {
        const std::optional<double> off = drifts[n].all_by();
        if (drifts[n].cents.empty() || (!drifts[n].in_tune() && !off)) {
            return {};
        }
        if (!drifts[n].in_tune()) {
            tables[n] = VoiceTuner::moved(std::move(tables[n]), *off);
        }
    }
    return tables;
}

TunerModel::Button TunerModel::bright() const
{
    if (!tuner_ || tuner_->step() == Step::stopped) {
        return {.press = Press::tune_again, .text = "Try again"};
    }
    switch (tuner_->step()) {
    case Step::by_hand:
        return {.press = Press::go_on, .text = "Go on", .enabled = tuner_->heard().has_value()};
    case Step::trouble:
        return {.press = Press::try_again, .text = "Try again"};
    case Step::done:
        return std::ranges::any_of(tables_to_keep(),
                                   [](const engine::PitchTable& table) {
                                       return table.points.size()
                                              >= engine::PitchTable::least_points;
                                   })
                   ? Button{.press = Press::keep, .text = "Keep"}
                   : Button{.press = Press::tune_again, .text = "Tune again"};
    case Step::compared: {
        const std::vector<engine::PitchTable> tables = tables_to_keep();
        if (tables.empty()) {
            return {.press = Press::tune_again, .text = "Tune again"};
        }
        const bool moves = tables != compared_;
        if (measured_.empty() && !moves) {
            return {.press = Press::close, .text = "Close"};
        }
        return {.press = Press::keep, .text = moves ? "Move the table" : "Keep"};
    }
    default:
        return {.press = Press::stop, .text = "Stop"};
    }
}

std::vector<TunerModel::Button> TunerModel::others() const
{
    std::vector<Button> buttons;
    const Step step = tuner_ ? tuner_->step() : Step::stopped;
    if (step == Step::trouble) {
        buttons.push_back({.press = Press::stop, .text = "Stop"});
        buttons.push_back({.press = Press::skip, .text = "Skip this note"});
        return buttons;
    }
    const bool plays =
        step == Step::measuring || step == Step::checking || step == Step::comparing;
    if (plays || bright().press == Press::close) {
        return buttons;
    }
    buttons.push_back({.press = Press::close, .text = "Cancel"});
    if ((step == Step::by_hand && !tables_in_use().empty())
        || (step == Step::done && bright().press == Press::keep)) {
        buttons.push_back({.press = Press::check, .text = "Check"});
    }
    return buttons;
}

void TunerModel::press(Press press)
{
    switch (press) {
    case Press::go_on:
        if (tuner_ && tuner_->heard()) {
            tuner_->go_on();
        }
        break;
    case Press::stop:
    case Press::tune_again:
        begin();
        break;
    case Press::try_again:
        if (tuner_) {
            tuner_->try_again();
        }
        break;
    case Press::skip:
        if (tuner_) {
            tuner_->skip();
            if (tuner_->step() == Step::done) {
                measured_ = tuner_->voices();
            }
        }
        break;
    case Press::check: {
        std::vector<engine::PitchTable> tables =
            measured_.empty() ? tables_in_use() : tables_to_keep();
        if (std::ranges::any_of(tables, [](const engine::PitchTable& table) {
                return table.points.size() < engine::PitchTable::least_points;
            })) {
            break;
        }
        tuner_.reset();
        compared_ = std::move(tables);
        tuner_ = std::make_unique<VoiceTuner>(engine_, device_, settings_);
        tuner_->compare(compared_);
        break;
    }
    case Press::keep: {
        std::vector<Kept> kept;
        const std::vector<engine::PitchTable> tables = tables_to_keep();
        for (std::size_t n = 0; n < tables.size(); ++n) {
            if (tables[n].points.size() >= engine::PitchTable::least_points) {
                kept.push_back({.voice = settings_.voices[n], .table = tables[n]});
                if (!measured_.empty()) {
                    kept.back().table.name = name_;
                }
            }
        }
        failed_ = links_.keep(kept);
        break;
    }
    case Press::close:
        break;
    }
}

} // namespace evenflow::app
