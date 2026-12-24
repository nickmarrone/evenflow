// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/voice_tuner.hpp>

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/pitch_table.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// What the tuner's window shows and does (TUN-1, TUN-2, TUN-7, TUN-11, UI-151), without
// widgets: what to tune, and one bright button that always goes on. UI thread.
class TunerModel {
public:
    // A table to be kept for a voice, by the name it is given.
    struct Kept {
        std::size_t voice = 0; // of the device
        engine::PitchTable table;
    };
    struct Links {
        // The device as it is now, or nothing once it is gone.
        std::function<std::optional<engine::PitchGateDevice>()> device;
        // How late a sound is back on an input channel.
        std::function<std::uint32_t(std::uint32_t input)> round_trip;
        // Stores the tables and has the voices use them. What went wrong, or nothing.
        std::function<std::string(const std::vector<Kept>&)> keep;
    };
    enum class Press {
        go_on,
        stop,
        try_again,
        skip,
        check,
        keep,
        tune_again,
        close, // for the window to do
    };
    struct Button {
        Press press = Press::go_on;
        std::string text;
        bool enabled = true;
    };
    // Where it is, as the window tells it.
    enum class Stage { by_hand, measures, done };

    TunerModel(engine::Engine& engine, Links links);

    // Listens. True if there is something new to show.
    bool poll();
    // Lets go of the outputs, as the window closes.
    void close();

    // ---- What to tune, while by hand
    [[nodiscard]] std::size_t voice_count() const noexcept { return device_.voices.size(); }
    [[nodiscard]] bool can_tune(std::size_t voice) const;
    [[nodiscard]] bool is_chosen(std::size_t voice) const;
    void choose(std::size_t voice, bool chosen);
    [[nodiscard]] std::uint32_t input() const noexcept { return settings_.input; }
    void set_input(std::uint32_t input);
    [[nodiscard]] int lowest() const noexcept { return settings_.lowest; }
    [[nodiscard]] int highest() const noexcept { return settings_.highest; }
    // Notes by their names; false, changing nothing, for what is none.
    bool set_lowest(const std::string& name);
    bool set_highest(const std::string& name);
    [[nodiscard]] int semitones() const noexcept { return settings_.step; }
    void set_semitones(int step);

    // ---- What it shows
    [[nodiscard]] const VoiceTuner* tuner() const noexcept { return tuner_.get(); }
    [[nodiscard]] Stage stage() const noexcept;
    // In the largest letters: how many cents off, the note that is played, or the error left.
    [[nodiscard]] std::string large() const;
    [[nodiscard]] std::string below() const; // what that is
    // How far off the oscillator is by hand, in cents, for the needle.
    [[nodiscard]] std::optional<double> cents() const;
    // "C2, 66.6 Hz": what is heard by hand.
    [[nodiscard]] std::string heard_text() const;
    // What there is to know or to do now: the one thing, what to do about it if it is trouble,
    // and the rest, a line or a few.
    [[nodiscard]] std::string headline() const;
    [[nodiscard]] std::string advice() const;
    [[nodiscard]] std::string text() const;
    [[nodiscard]] bool has_trouble() const noexcept;
    [[nodiscard]] std::string progress_text() const; // "Voice 1 of 2"
    [[nodiscard]] std::string note_text() const;     // "Note 10 of 13"
    [[nodiscard]] double progress() const;           // 0 to 1, of the voice
    // Of the voice that is measured, or was last: the table as far as it is.
    [[nodiscard]] const VoiceTuner::Voice* shown_voice() const noexcept;

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    void set_name(const std::string& name);
    [[nodiscard]] bool asks_for_name() const noexcept;

    // The bright one, which Space and Return press, and the others.
    [[nodiscard]] Button bright() const;
    [[nodiscard]] std::vector<Button> others() const;
    void press(Press press);

private:
    void begin(); // by hand
    [[nodiscard]] std::size_t voice_now() const noexcept; // of the device
    // The tables the chosen voices use now; empty unless each has one that is there.
    [[nodiscard]] std::vector<engine::PitchTable> tables_in_use() const;
    [[nodiscard]] std::vector<engine::PitchTable> tables_to_keep() const;
    [[nodiscard]] bool was_compared() const noexcept;

    engine::Engine& engine_;
    Links links_;
    engine::PitchGateDevice device_;
    VoiceTuner::Settings settings_;
    std::string name_;
    std::string problem_; // why it cannot begin
    std::string failed_;  // why the tables could not be kept
    std::unique_ptr<VoiceTuner> tuner_;
    // What was measured and is not kept yet, and what it is compared with meanwhile.
    std::vector<VoiceTuner::Voice> measured_;
    std::vector<engine::PitchTable> compared_;
};

} // namespace evenflow::app
