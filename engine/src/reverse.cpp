// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/reverse.hpp>

#include <evenflow/engine/sound_source.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>
#include <vector>

namespace evenflow::engine {

namespace {

ClipPositions positions_of(const AudioClip& clip)
{
    return {.start = clip.start,
            .end = clip.end,
            .anchors = clip.anchors,
            .start_tick = clip.start_tick,
            .end_tick = clip.end_tick,
            .loop_start = clip.loop_start,
            .loop_length = clip.loop_length};
}

void put(AudioClip& clip, ClipPositions positions)
{
    clip.start = positions.start;
    clip.end = positions.end;
    clip.anchors = std::move(positions.anchors);
    clip.start_tick = positions.start_tick;
    clip.end_tick = positions.end_tick;
    clip.loop_start = positions.loop_start;
    clip.loop_length = positions.loop_length;
}

ClipPositions mirrored(const AudioClip& clip, std::optional<Tick> plays_for)
{
    const std::size_t frames = clip.audio->frames();
    ClipPositions turned{.start = frames - clip.region_end(), .end = frames - clip.start};
    if (clip.anchors.empty()) {
        return turned; // it was never stretched: it has no ticks
    }
    const Tick start = clip.start_tick;
    const Tick end = clip.region_end_tick();
    Tick loop_begin = clip.loop_start.value_or(start);
    const Tick loop_end = loop_begin + clip.loop_length.value_or(end - loop_begin);
    const Tick pass = loop_end - loop_begin;
    const bool loops = clip.loop && pass > 0;
    // What is played last comes first.
    Tick last = loops ? loop_end : end;
    if (loops && plays_for) {
        if (const Tick to = start + *plays_for; to <= loop_end) {
            last = to;
            loop_begin = std::min(loop_begin, start); // it never comes round
        } else if (const Tick over = (to - loop_begin) % pass; over != 0) {
            last = loop_begin + over;
        }
    }
    const Tick first = loops ? std::min(start, loop_begin) : start;
    // Nothing comes before tick 0.
    const Tick about = std::max({end, loop_end, last, clip.anchors.back().tick});
    turned.start_tick = about - last;
    turned.end_tick = about - first;
    if (loops || ((clip.loop_start || clip.loop_length) && pass > 0)) {
        turned.loop_start = about - loop_end;
        turned.loop_length = loop_end - loop_begin;
    }
    turned.anchors.reserve(clip.anchors.size());
    for (auto anchor = clip.anchors.rbegin(); anchor != clip.anchors.rend(); ++anchor) {
        turned.anchors.push_back(
            {.sample = frames - anchor->sample, .tick = about - anchor->tick});
    }
    return turned;
}

} // namespace

void reverse(AudioClip& clip, std::optional<Tick> plays_for)
{
    if (clip.offline()) {
        throw std::invalid_argument("Reverse: an offline clip has no file to play backwards");
    }
    ClipPositions now = positions_of(clip);
    ClipPositions turned = mirrored(clip, plays_for);
    if (!clip.reversed) {
        put(clip, std::move(turned));
        clip.reversed = std::move(now);
        return;
    }
    // As it was, to the letter, unless it was edited since.
    ClipPositions before = std::move(*clip.reversed);
    clip.reversed.reset();
    put(clip, before);
    if (clip.start >= clip.region_end() || clip.region_end() > clip.audio->frames()
        || mirrored(clip, plays_for) != now) {
        put(clip, std::move(turned));
    }
}

void reverse(TimelineClip& clip)
{
    if (!clip.clip.audio()) {
        throw std::invalid_argument("Reverse: this is for audio clips");
    }
    reverse(*clip.clip.audio(), clip.clip->loop ? std::optional(clip.length) : std::nullopt);
    std::swap(clip.fade_in, clip.fade_out);
}

AudioData reversed(const AudioData& audio)
{
    if (audio.disk() != nullptr) {
        return {backwards(audio.disk()->source()), audio.reader()};
    }
    std::vector<std::vector<float>> channels;
    channels.reserve(audio.channel_count());
    for (std::size_t n = 0; n < audio.channel_count(); ++n) {
        const auto channel = audio.channel(n);
        channels.emplace_back(channel.rbegin(), channel.rend());
    }
    return {audio.sample_rate(), std::move(channels)};
}

} // namespace evenflow::engine
