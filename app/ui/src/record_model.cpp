// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/record_model.hpp>

#include <algorithm>
#include <exception>
#include <utility>
#include <vector>

namespace evenflow::app {
namespace {

// After so many polls without a word from the engine, no audio is running.
constexpr int most_polls = 10;

std::string names_of(const engine::Project& project, const engine::Recording::Written& written)
{
    const std::vector<engine::TrackId>& tracks = written.tracks;
    constexpr std::size_t most = 4;
    std::string names;
    for (std::size_t n = 0; n < std::min(tracks.size(), most); ++n) {
        names += n == 0 ? "" : ", ";
        names += tracks[n] == engine::main_track ? "Main" : project.track(tracks[n]).name;
    }
    if (tracks.size() > most) {
        names += " and " + std::to_string(tracks.size() - most) + " more";
    }
    if (written.tempo) {
        names += tracks.empty() ? "the tempo" : ", and the tempo";
    }
    return names;
}

} // namespace

RecordModel::State RecordModel::state() const noexcept
{
    return !recording_ || ending_    ? State::off
           : recording_->begun() ? State::records
                                 : State::waits;
}

void RecordModel::toggle()
{
    if (recording_) {
        if (!ending_) {
            engine_.set_recording(false);
            ending_ = 0;
        }
        return;
    }
    if (editor_.holds_back()) {
        return;
    }
    result_.reset();
    recording_.emplace();
    engine_.set_recording(true);
}

void RecordModel::drain()
{
    while (const auto event = engine_.take_recorded()) {
        recording_->take(*event, editor_.project());
    }
}

void RecordModel::poll()
{
    if (!recording_) {
        return;
    }
    // Before what is told: that comes after it, and has the clips as they are now.
    if (recording_->begun() && !ending_) {
        recording_->follow(editor_.project(), engine_.recorded_until());
    }
    const bool overran = engine_.recording_overran();
    drain();
    if (recording_->ended()) {
        write(engine_.recorded_until());
    } else if (overran) {
        recording_->end(engine_.recorded_until());
        write(engine_.recorded_until());
        result_ = Result{.message = "Recording ended: too much happened at once. "
                                    + (result_ ? result_->message : std::string()),
                         .written = result_ && result_->written};
    } else if (ending_ && ++*ending_ > most_polls) {
        finish();
    }
}

void RecordModel::finish()
{
    if (!recording_) {
        return;
    }
    engine_.set_recording(false);
    drain();
    if (recording_->begun()) {
        recording_->end(engine_.recorded_until());
        write(engine_.recorded_until());
    } else {
        recording_.reset(); // it only waited
        ending_.reset();
    }
}

void RecordModel::write(engine::Tick until)
{
    const engine::Recording recording = std::move(*recording_);
    recording_.reset();
    ending_.reset();
    engine::Recording::Written written;
    try {
        // What was played is not lost if Lock was switched on in the meantime.
        const std::string refused = editor_.edit(played("Record"), [&] {
            written = recording.write(editor_.project(), around(), until);
        });
        result_ = Result{
            .message = !refused.empty() ? refused
                       : !written.anything()
                           ? "Nothing was recorded: no track was with the Grid, and no control "
                             "was moved."
                           : "Recorded into the Timeline: " + names_of(editor_.project(), written) + ".",
            .written = refused.empty() && written.anything()};
    } catch (const std::exception& error) {
        result_ = Result{.message = std::string("What was recorded could not be written: ")
                                    + error.what()};
    }
}

std::optional<engine::Project> RecordModel::project_so_far() const
{
    if (!recording_ || !recording_->begun()) {
        return std::nullopt;
    }
    engine::Project copy = editor_.project();
    (void)recording_->write(copy, around(), engine_.recorded_until());
    return copy;
}

std::optional<RecordModel::Result> RecordModel::take_result()
{
    return std::exchange(result_, std::nullopt);
}

} // namespace evenflow::app
