// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_voices.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr std::array<CvRange, CvVoiceNote::outputs> note_ranges{cv_unipolar, cv_bipolar,
                                                                cv_unipolar, cv_bipolar};
// Of the voltage kind all.
constexpr std::array<CvInputPort, NoteVoices::count> lanes_in{};

constexpr double zero_volt_note = 60.0;
constexpr double notes_in_volt = 12.0;
constexpr double softest = 1.0;
constexpr double hardest = 127.0;

} // namespace

// CvVoiceNote

CvPorts CvVoiceNote::ports() const noexcept
{
    return {.outputs = note_ranges};
}

void CvVoiceNote::set(double pitch_at, std::uint8_t velocity_at, double random_at) noexcept
    EVENFLOW_REALTIME
{
    pitch_ = (pitch_at - zero_volt_note) / notes_in_volt;
    velocity_ = cv_unipolar.high
                * std::max(0.0, (static_cast<double>(velocity_at) - softest) / (hardest - softest));
    random_ = cv_bipolar.high * random_at;
}

void CvVoiceNote::has(const NoteVoices::Voice& voice) noexcept EVENFLOW_REALTIME
{
    set(voice.pitch + voice.tune, voice.velocity, voice.random);
    on_ = voice.held;
}

void CvVoiceNote::hear(std::span<const NoteVoices::Event> events, std::int64_t now) noexcept
    EVENFLOW_REALTIME
{
    events_ = events;
    block_ = now;
    next_ = 0;
    find_next();
}

void CvVoiceNote::find_next() noexcept EVENFLOW_REALTIME
{
    while (next_ < events_.size() && events_[next_].voice != voice_) {
        ++next_;
    }
}

std::int64_t CvVoiceNote::wakes_at() const noexcept EVENFLOW_REALTIME
{
    return next_ < events_.size() ? block_ + static_cast<std::int64_t>(events_[next_].frame)
                                  : never;
}

void CvVoiceNote::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    if (wakes_at() <= stretch.frame()) {
        const NoteVoices::Event& event = events_[next_];
        if (event.starts && on_) {
            // Another note takes the voice: the one before ends first, on the same frame.
            on_ = false;
        } else {
            on_ = event.starts;
            if (event.starts) {
                set(event.pitch + event.tune, event.velocity, event.random);
            }
            ++next_;
            find_next();
        }
        if (wakes_at() <= stretch.frame()) {
            stretch.cut(0);
        }
    }
    stretch.out(gate, on_ ? cv_gate_volts : 0.0);
    stretch.out(pitch, pitch_);
    stretch.out(velocity, velocity_);
    stretch.out(random, random_);
    stretch.rest();
}

void CvVoiceNote::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvVoiceNote&>(previous);
    on_ = was.on_;
    pitch_ = was.pitch_;
    velocity_ = was.velocity_;
    random_ = was.random_;
}

// CvFollowedVoice

CvPorts CvFollowedVoice::ports() const noexcept
{
    return {.inputs = lanes_in, .outputs = ranges_};
}

void CvFollowedVoice::hear(std::span<const NoteVoices::Event> events,
                           std::optional<std::size_t> before, std::int64_t now) noexcept
    EVENFLOW_REALTIME
{
    events_ = events;
    block_ = now;
    before_ = before;
    moved_ = before_ != followed_;
    next_ = 0;
    find_next();
}

void CvFollowedVoice::find_next() noexcept EVENFLOW_REALTIME
{
    while (next_ < events_.size() && !events_[next_].starts) {
        ++next_;
    }
}

std::int64_t CvFollowedVoice::wakes_at() const noexcept EVENFLOW_REALTIME
{
    if (moved_) {
        return block_;
    }
    return next_ < events_.size() ? block_ + static_cast<std::int64_t>(events_[next_].frame)
                                  : never;
}

void CvFollowedVoice::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    trail_.move(stretch.elapsed());
    const std::optional<std::size_t> was = followed_;
    bool another = moved_;
    if (moved_) {
        followed_ = before_;
        moved_ = false;
    }
    // Of several notes on one frame the last is heard.
    while (wakes_at() <= stretch.frame()) {
        followed_ = events_[next_].voice;
        another = true;
        ++next_;
        find_next();
    }

    double from = trail_.now();
    double to = from; // with no note it stays there
    if (followed_) {
        const CvReading in = stretch.in(*followed_);
        from = in.from;
        if (another) {
            // From nothing it starts at once, with the note.
            if (was) {
                trail_.leave(from);
            } else {
                trail_.forget();
            }
        }
        trail_.cut(stretch);
        to = stretch.in(*followed_).to;
        stretch.out(at_once, from, to);
    } else {
        trail_.forget();
    }
    const CvTrail::Ends ends = trail_.plan(stretch.length(), from, to);
    stretch.out(smooth, ends.from, ends.to);
    if (trail_.settled()) {
        stretch.rest();
    }
}

void CvFollowedVoice::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvFollowedVoice&>(previous);
    followed_ = was.followed_;
    trail_ = was.trail_;
}

} // namespace evenflow::engine
