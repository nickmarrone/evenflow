// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/meter_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/app/slot_recorder.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace evenflow::app {

// What comes in on the tracks, and which of them are armed (UI-140, UI-141).
//
// UI thread only. What it is made with must outlive it.
class InputModel {
public:
    enum class Arm : std::uint8_t {
        none, // a Group, a Return: it cannot be armed
        no_input,
        missing, // the device has no such input
        off,
        armed,
        records,
    };
    struct View {
        Arm arm = Arm::none;
        // Whether the level stands beside the track's: it is armed, or its input is monitored.
        bool shown = false;
        bool notes = false;  // comes in on a MIDI Track, whose level is that of the notes
        bool stereo = false;
        MeterModel::View level{};
        double note_level = 0.0; // 0 to 1: how hard the last was pressed, falling once all are let go
    };

    InputModel(ProjectEditor& editor, engine::Engine& engine, MixerModel& mixer,
               RecordModel& recorder, const SlotRecorder& slots)
        : editor_(editor), engine_(engine), mixer_(mixer), recorder_(recorder), slots_(slots)
    {
    }

    // Reads the levels, `seconds` after it did so before; once for all who show them, and after
    // MixerModel::update_meters().
    void update(double seconds);
    [[nodiscard]] View view(engine::TrackId track) const;

    // Arms the track, or disarms it; with `only` it arms this one and disarms all others
    // (TRK-37). Why not, or nothing.
    std::string click(engine::TrackId track, bool only);
    // Arms all of these that can be, or disarms them if they are armed already (UI-156). Why
    // none could be, or nothing.
    std::string switch_armed(const std::vector<engine::TrackId>& tracks);
    void disarm_all();
    [[nodiscard]] std::size_t armed_count() const { return engine_.recorder().armed_tracks().size(); }
    // Of the hardware input it takes, wherever else that is shown.
    void clear_clip(engine::TrackId track);

private:
    struct Shown {
        MeterModel level;
        bool clipped = false;
        double notes = 0.0;
    };
    [[nodiscard]] const engine::Track* find(engine::TrackId track) const;
    [[nodiscard]] bool shows(const engine::Track& track) const;

    ProjectEditor& editor_;
    engine::Engine& engine_;
    MixerModel& mixer_;
    RecordModel& recorder_;
    const SlotRecorder& slots_;
    std::map<engine::TrackId, Shown> shown_;
};

} // namespace evenflow::app
