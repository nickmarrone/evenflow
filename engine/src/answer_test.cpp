// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/answer_test.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

std::optional<std::uint32_t> find_answer(std::span<const float> heard, std::size_t before)
{
    constexpr float faintest = 0.001f;    // -60 dBFS
    constexpr float over_the_noise = 4.0f; // 12 dB
    // Of its loudest: what comes before is the gear's own noise as it opens.
    constexpr float of_its_level = 0.05f;

    before = std::min(before, heard.size());
    const auto loudest = [](std::span<const float> part) {
        float most = 0.0f;
        for (const float each : part) {
            most = std::max(most, std::fabs(each));
        }
        return most;
    };
    const float floor = std::max(faintest, over_the_noise * loudest(heard.first(before)));
    const auto answer = heard.subspan(before);
    const float level = loudest(answer);
    if (level < floor) {
        return std::nullopt;
    }
    const float from = std::max(floor, of_its_level * level);
    const auto first =
        std::ranges::find_if(answer, [from](float each) { return std::fabs(each) >= from; });
    return static_cast<std::uint32_t>(first - answer.begin());
}

bool AnswerTest::begin(std::uint32_t left, std::optional<std::uint32_t> right, double sample_rate)
{
    if (state() == State::running) {
        return false;
    }
    left_ = left;
    right_ = right;
    quiet_ = static_cast<std::size_t>(std::lround(quiet_seconds * sample_rate));
    // The blocks' length is not known: what is sent waits for the start of one.
    heard_.assign(quiet_ + static_cast<std::size_t>(std::lround(2.0 * wait_seconds * sample_rate)),
                  0.0f);
    at_ = 0;
    sent_ = 0;
    cancelled_.store(false, std::memory_order_relaxed);
    state_.store(State::running, std::memory_order_release);
    return true;
}

std::optional<std::uint32_t> AnswerTest::frames() const
{
    return state() == State::done ? find_answer(heard_, sent_) : std::nullopt;
}

bool AnswerTest::hear(const AudioBlock& block, bool stops) noexcept EVENFLOW_REALTIME
{
    if (state() != State::running) {
        return false;
    }
    if (stops || cancelled_.load(std::memory_order_relaxed)) {
        state_.store(State::stopped, std::memory_order_release);
        return false;
    }
    const bool sends = sent_ == 0 && at_ >= quiet_;
    if (sends) {
        sent_ = at_;
    }
    // A second from when it is sent: as much is listened to as there is noise and that.
    const std::size_t end =
        sent_ != 0 ? std::min(heard_.size(), sent_ + (heard_.size() - quiet_) / 2) : heard_.size();
    const std::size_t count = std::min<std::size_t>(block.frames, end - at_);
    const auto add = [&](std::uint32_t channel) noexcept EVENFLOW_REALTIME {
        if (channel >= block.inputs.size() || block.inputs[channel] == nullptr) {
            return;
        }
        for (std::size_t n = 0; n < count; ++n) {
            const float sample = block.inputs[channel][n];
            if (std::isfinite(sample) && std::fabs(sample) > std::fabs(heard_[at_ + n])) {
                heard_[at_ + n] = sample;
            }
        }
    };
    add(left_);
    if (right_) {
        add(*right_);
    }
    at_ += count;
    if (sent_ != 0 && at_ >= end) {
        state_.store(State::done, std::memory_order_release);
    }
    return sends;
}

} // namespace evenflow::engine
