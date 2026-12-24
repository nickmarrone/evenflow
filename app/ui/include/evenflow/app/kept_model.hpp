// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/record_model.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/sound_memory.hpp>

#include <cstdint>
#include <deque>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// Keep what was played (REC-38, REC-39, UI-145): what comes in on the armed tracks is always
// remembered, and clips are made of it afterwards. What was played along with the transport
// goes where it was played, the rest into the next empty Slots.
//
// UI thread only. The editor, the engine and the model of Record must outlive it.
class KeptModel {
public:
    static constexpr int default_minutes = 5;
    static constexpr int most_minutes = 30;
    // What is not louder counts as silence: -60 dBFS.
    static constexpr float silence = 0.001F;

    KeptModel(ProjectEditor& editor, engine::Engine& engine, RecordModel& record);
    ~KeptModel();
    KeptModel(const KeptModel&) = delete;
    KeptModel& operator=(const KeptModel&) = delete;
    KeptModel(KeptModel&&) = delete;
    KeptModel& operator=(KeptModel&&) = delete;

    // How far back it reaches; 0 remembers nothing. Another number begins anew.
    void set_minutes(int minutes);
    [[nodiscard]] int minutes() const noexcept { return minutes_; }
    // Whether there is a memory to keep something of: a track is armed.
    [[nodiscard]] bool remembers() const;
    // What it takes once it is full, in bytes: of the sounds that are armed, or of a stereo
    // input where none is.
    [[nodiscard]] std::size_t bytes(int minutes) const;

    // Makes clips of what came in since the last use, or since the transport last started or
    // was moved. They are in the Project once their sounds are written, as one undo step.
    // Under Lock nothing goes onto the Timeline.
    void keep();

    // Call regularly, after RecordModel::poll().
    void poll();
    // Waits for what is being written, for when the Project is about to go.
    void finish();
    [[nodiscard]] bool busy() const noexcept { return !jobs_.empty(); }
    [[nodiscard]] std::uint64_t written() const noexcept { return written_; }
    // What there is to say about the last use, once.
    [[nodiscard]] std::optional<std::string> take_message();

private:
    struct Remembered {
        engine::TrackId track{};
        std::uint32_t take = 0;
        std::uint64_t late = 0;
        std::vector<std::uint32_t> hardware{};
        std::shared_ptr<engine::SoundMemory> memory{};
    };
    // What a sound turned out to be; no audio if it was silent.
    struct Found {
        std::shared_ptr<const engine::AudioData> audio{};
        std::string trouble{};
    };
    struct Sound {
        engine::TrackId track{};
        std::uint32_t take = 0; // of the recording it is in
        std::uint64_t late = 0;
        std::filesystem::path stored{};
        std::future<Found> reading{};
        Found found{};
    };
    struct Notes {
        engine::TrackId track{};
        engine::MidiClip clip{};
    };
    struct Job {
        // Along with the transport.
        std::optional<engine::Recording> song{};
        engine::Tick until = 0;
        std::vector<Sound> sounds{};
        // While it stood.
        std::vector<Sound> stood{};
        std::vector<Notes> notes{};
    };
    // In frames of the device, on which what was played to it was heard.
    struct Span {
        std::uint64_t from = 0;
        std::uint64_t until = 0;
        [[nodiscard]] bool empty() const noexcept { return until <= from; }
    };

    void hear(const engine::RecordedEvent& event);
    void follow_armed();
    void forget(engine::TrackId track);
    void trim();
    [[nodiscard]] std::uint32_t rate() const { return engine_.device_rate(); }
    // The latest go of the transport, from its start on, and what stood before or after it.
    struct Lately {
        std::vector<engine::RecordedEvent> song{};
        Span ran{};
        bool runs = false; // still
        Span stood{};
        engine::Tick at = 0; // where it stood
    };
    [[nodiscard]] Lately lately(std::uint64_t now) const;
    void keep_song(Job& job, Lately lately);
    void keep_stood(Job& job, const Lately& lately);
    [[nodiscard]] std::optional<engine::MidiClip> notes_of(engine::TrackId track, const Span& span,
                                                           engine::Tempo tempo) const;
    [[nodiscard]] Sound read(const Remembered& from, const Span& span, bool trims) const;
    // What of the span is still there of the track.
    [[nodiscard]] Span there_of(const Remembered& from, const Span& span) const;
    void write(Job& job);

    ProjectEditor& editor_;
    engine::Engine& engine_;
    RecordModel& record_;
    int minutes_ = default_minutes;
    std::vector<Remembered> sounds_;
    std::map<engine::TrackId, std::uint64_t> since_; // the armed tracks
    std::deque<engine::RecordedEvent> notes_;
    std::deque<engine::RecordedEvent> song_; // the first tells how it was before the rest
    std::uint64_t kept_to_ = 0;
    std::deque<Job> jobs_;
    std::uint64_t written_ = 0;
    std::optional<std::string> message_;
};

} // namespace evenflow::app
