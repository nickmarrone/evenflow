// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/sound_preview.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/resample.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace evenflow::engine {

// ---- UI thread ----------------------------------------------------------------------------

SoundPreview::~SoundPreview()
{
    collect();
    delete next_.load(std::memory_order_acquire);
    delete now_.job;
    delete before_.job;
}

void SoundPreview::collect()
{
    while (const auto job = done_.try_pop()) {
        delete *job;
    }
}

void SoundPreview::hand_over(std::unique_ptr<Job> job)
{
    collect();
    busy_.store(job->sound != nullptr, std::memory_order_relaxed);
    // One that was not taken yet comes back.
    delete next_.exchange(job.release(), std::memory_order_acq_rel);
}

void SoundPreview::play(std::shared_ptr<const AudioData> sound, bool on_beat)
{
    hand_over(std::make_unique<Job>(Job{.sound = std::move(sound), .on_beat = on_beat}));
}

void SoundPreview::stop()
{
    hand_over(std::make_unique<Job>());
}

void SoundPreview::set_volume(double volume) noexcept
{
    if (!std::isnan(volume)) {
        volume_.store(std::clamp(volume, 0.0, 1.0), std::memory_order_relaxed);
    }
}

// ---- Audio thread -------------------------------------------------------------------------

void SoundPreview::end(Voice& voice) noexcept EVENFLOW_REALTIME
{
    if (voice.job != nullptr) {
        (void)done_.try_push(voice.job); // there is room
    }
    voice = Voice{};
}

void SoundPreview::silence() noexcept EVENFLOW_REALTIME
{
    end(before_);
    end(now_);
    if (Job* const waiting = next_.exchange(nullptr, std::memory_order_acq_rel)) {
        (void)done_.try_push(waiting);
    }
    busy_.store(false, std::memory_order_relaxed);
}

void SoundPreview::add(Voice& voice, std::size_t count, double* left, double* right) noexcept
    EVENFLOW_REALTIME
{
    const std::size_t skipped = std::min(voice.wait, count);
    voice.wait -= skipped;
    const AudioData& sound = *voice.job->sound;
    const std::span<const float> first = sound.channel(0);
    const std::span<const float> second = sound.channel(sound.channel_count() - 1);
    const double volume = volume_.load(std::memory_order_relaxed);
    std::size_t n = skipped;
    for (; n < count && voice.at < first.size(); ++n, ++voice.at) {
        double gain = volume;
        if (voice.fade != 0) {
            if (voice.fading == 0) {
                break;
            }
            gain *= static_cast<double>(voice.fading--) / static_cast<double>(voice.fade);
        }
        left[n] += gain * static_cast<double>(first[voice.at]);
        right[n] += gain * static_cast<double>(second[voice.at]);
    }
    if (n < count) {
        end(voice);
    }
}

void SoundPreview::render(const TransportBlock& block, std::size_t begin, std::size_t count,
                          std::size_t late, std::size_t fade_frames, double* left,
                          double* right) noexcept EVENFLOW_REALTIME
{
    std::fill_n(left, count, 0.0);
    std::fill_n(right, count, 0.0);
    if (Job* const job = next_.exchange(nullptr, std::memory_order_acq_rel)) {
        end(before_);
        if (now_.job != nullptr && (now_.waits || now_.wait != 0)) {
            end(now_); // nothing of it was heard
        } else if (now_.job != nullptr) {
            before_ = now_;
            before_.fade = std::max<std::size_t>(fade_frames, 1);
            before_.fading = before_.fade;
            now_ = Voice{};
        }
        now_.job = job;
        now_.waits = job->on_beat;
        if (job->sound == nullptr) {
            end(now_);
        }
    }
    if (now_.job != nullptr && now_.waits) {
        if (!block.playing()) {
            now_.waits = false; // there are no beats to wait for
        } else {
            const Meter& meter = block.meter();
            const Tick beat = meter.signature.ticks_per_beat();
            Tick next = meter.origin
                        + (block.first_tick() - meter.origin + beat - 1) / beat * beat;
            for (; next < block.end_tick(); next += beat) {
                const std::size_t at = block.sample_offset(next);
                if (at >= begin + count) {
                    break;
                }
                if (at >= begin) {
                    now_.waits = false;
                    now_.wait = at - begin + late;
                    break;
                }
            }
        }
    }
    if (before_.job != nullptr) {
        add(before_, count, left, right);
    }
    if (now_.job != nullptr && !now_.waits) {
        add(now_, count, left, right);
    }
    if (next_.load(std::memory_order_relaxed) == nullptr) {
        busy_.store(now_.job != nullptr, std::memory_order_relaxed);
    }
}

// ---- What is previewed --------------------------------------------------------------------

namespace {

bool tells_tempo(const AudioClip& clip)
{
    return clip.tempo_sure
           && (clip.tempo_from == TempoFrom::file || clip.tempo_from == TempoFrom::loop
               || clip.tempo_from == TempoFrom::transients);
}

AudioData first_of(const AudioData& sound, double longest)
{
    const auto most = static_cast<std::size_t>(longest * sound.sample_rate());
    const std::size_t frames = std::min(sound.frames(), most);
    std::vector<std::vector<float>> channels(sound.channel_count(), std::vector<float>(frames));
    std::vector<float*> into;
    for (std::vector<float>& channel : channels) {
        into.push_back(channel.data());
    }
    sound.read(0, frames, into);
    return {sound.sample_rate(), std::move(channels)};
}

} // namespace

std::shared_ptr<const AudioData> sound_for_preview(const std::filesystem::path& file,
                                                   std::uint32_t sample_rate, double longest,
                                                   const std::optional<PreviewTime>& in_time)
{
    if (in_time) {
        // It is played as a clip, in a Project and an engine of its own.
        Project project({}, 1);
        project.set_tempo(in_time->tempo);
        project.set_time_signature(in_time->signature);
        const TrackId track = project.add_audio_track("Preview");
        const TimelineClip clip = project.read_audio_clip(file, true, MediaStorage::reference);
        if (tells_tempo(*clip.clip.audio())) {
            project.place_clip(track, clip, 0);
            const TempoMap& tempo = project.tempo_map();
            const double seconds = std::min(
                longest, tempo.seconds_at(static_cast<double>(
                             project.track(track).timeline.front().end(tempo))));
            Engine engine;
            engine.transport().play();
            OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(sample_rate),
                                              .max_block_frames = 512,
                                              .output_channels = 2});
            engine.update(project);
            return std::make_shared<const AudioData>(
                sample_rate,
                renderer.render(static_cast<std::size_t>(std::lround(seconds * sample_rate))));
        }
    }
    return std::make_shared<const AudioData>(
        resample(first_of(read_audio_file(file), longest), sample_rate));
}

} // namespace evenflow::engine
