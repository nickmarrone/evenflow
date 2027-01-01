// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/browser_preview.hpp>

#include "settings_text.hpp"

#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace evenflow::app {
namespace {

constexpr SettingsFormat format{
    .header = "evenflow-preview", .version = 1, .name = "browser's preview"};

} // namespace

BrowserPreview::BrowserPreview(engine::Engine& engine, const std::filesystem::path& settings_folder)
    : engine_(engine), file_(settings_folder / "Browser" / "preview.conf")
{
    const auto text = load_settings_text(file_, nullptr);
    const auto lines = text ? read_settings_lines(*text, format, nullptr) : std::nullopt;
    if (lines) {
        for (const SettingsLine& line : *lines) {
            if (line.size() != 2) {
                continue;
            }
            if (line[0] == "on") {
                settings_.on = line[1] == "true";
            } else if (line[0] == "in_time") {
                settings_.in_time = line[1] == "true";
            } else if (int percent = 0; line[0] == "volume" && whole_int(line[1], percent)) {
                settings_.volume = std::clamp(percent, 0, 100) / 100.0;
            }
        }
    }
    engine_.sound_preview().set_volume(settings_.volume);
}

BrowserPreview::~BrowserPreview()
{
    ++shared_->wanted; // what is not begun is left out
    engine_.sound_preview().stop();
}

std::string BrowserPreview::set(const Settings& settings)
{
    settings_ = settings;
    engine_.sound_preview().set_volume(settings_.volume);
    if (!settings_.on) {
        stop();
    }
    const auto word = [](bool on) { return on ? "true\n" : "false\n"; };
    std::string text = settings_header(format);
    text += std::string("on\t") + word(settings_.on);
    text += std::string("in_time\t") + word(settings_.in_time);
    text += "volume\t" + std::to_string(std::lround(settings_.volume * 100.0)) + '\n';
    std::string error;
    (void)save_settings_text(file_, text, &error);
    return error;
}

void BrowserPreview::play(const std::filesystem::path& file, const engine::PreviewTime& time)
{
    const std::uint32_t rate = engine_.device_rate();
    if (!settings_.on || rate == 0) {
        return;
    }
    const std::uint64_t number = ++shared_->wanted;
    worker_.post([shared = shared_, file, number, in_time = settings_.in_time, time,
                  rate] {
        if (shared->wanted != number) {
            return; // another has been chosen since
        }
        std::shared_ptr<const engine::AudioData> sound;
        std::string problem;
        try {
            sound = engine::sound_for_preview(
                file, rate, longest_seconds,
                in_time ? std::optional(time) : std::nullopt);
        } catch (const std::exception& error) {
            problem = "\"" + engine::utf8(file.filename())
                      + "\" cannot be heard: " + error.what();
        }
        const std::scoped_lock lock(shared->mutex);
        if (shared->wanted != number) {
            return;
        }
        shared->ready = std::move(sound);
        shared->problem = std::move(problem);
        shared->on_beat = in_time;
        shared->done = number;
    });
}

void BrowserPreview::stop()
{
    {
        const std::scoped_lock lock(shared_->mutex);
        shared_->ready = nullptr;
        shared_->problem.clear();
        shared_->done = ++shared_->wanted;
    }
    engine_.sound_preview().stop();
}

std::string BrowserPreview::poll()
{
    std::shared_ptr<const engine::AudioData> sound;
    std::string problem;
    bool on_beat = false;
    {
        const std::scoped_lock lock(shared_->mutex);
        if (shared_->done != shared_->wanted) {
            return {};
        }
        sound = std::exchange(shared_->ready, nullptr);
        problem = std::exchange(shared_->problem, {});
        on_beat = shared_->on_beat;
    }
    if (sound != nullptr) {
        engine_.sound_preview().play(std::move(sound), on_beat);
    } else if (!problem.empty()) {
        engine_.sound_preview().stop();
    }
    return problem;
}

bool BrowserPreview::busy() const
{
    const std::scoped_lock lock(shared_->mutex);
    return shared_->done < shared_->wanted || shared_->ready != nullptr
           || engine_.sound_preview().busy();
}

} // namespace evenflow::app
