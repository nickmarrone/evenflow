// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Project whose Audio Tracks each play one clip, the same on all, and an engine for it: what
// the tests of plugins on tracks, Groups and Main begin with.

#include "../engine/wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::test {

struct ClipSession {
    TempFolder sources;
    TempFolder folder;
    engine::Project project{folder.path(), 1};
    engine::Engine engine;
    std::vector<engine::TrackId> tracks;
    std::vector<engine::ClipId> clips;
    std::filesystem::path file;

    explicit ClipSession(const std::vector<std::vector<float>>& clip)
    {
        project.set_launch_quantization(engine::LaunchQuantization::none());
        file = sources.write("clip.wav", float_wav_file(48000, clip));
    }

    engine::TrackId add_track(double pan = 0.0)
    {
        tracks.push_back(project.add_audio_track("track " + std::to_string(tracks.size())));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        project.set_track_pan(tracks.back(), pan);
        return tracks.back();
    }

    void launch_all()
    {
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            REQUIRE(engine.launch_clip(tracks[n], clips[n]));
        }
    }

    // All from the start.
    engine::RenderedChannels play(std::size_t frames, const engine::AudioFormat& format)
    {
        engine::OfflineRenderer renderer(engine, format);
        engine.update(project);
        launch_all();
        return renderer.render(frames);
    }
};

} // namespace evenflow::test
