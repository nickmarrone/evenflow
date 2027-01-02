// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_editors_model.hpp>
#include <evenflow/app/find.hpp>

#include <algorithm>
#include <exception>
#include <utility>

namespace evenflow::app {

PluginEditorsModel::PluginEditorsModel(ProjectSession& session, engine::PluginHost& host)
    : session_(session), host_(host)
{
}

std::string PluginEditorsModel::title_of(engine::DeviceId device) const
{
    const engine::Track* const track = session_.project().track_with(device);
    const auto* const plugin =
        track != nullptr ? track->device<engine::PluginDevice>(device) : nullptr;
    return plugin != nullptr ? track->name + " – " + device_name(*track->device(device)) : std::string();
}

std::string PluginEditorsModel::open(engine::DeviceId device)
{
    try {
        std::string title = title_of(device);
        if (title.empty()) {
            return "That device is no longer in the chain.";
        }
        host_.open_editor(device, title, owner ? owner() : 0);
        titles_.insert_or_assign(device, std::move(title));
        return {};
    } catch (const std::exception& error) {
        return std::string("Could not open the plugin's window: ") + error.what();
    }
}

bool PluginEditorsModel::any_open() const
{
    return !host_.editors().empty();
}

bool PluginEditorsModel::any_shown() const
{
    return std::ranges::any_of(host_.editors(), [this](engine::DeviceId device) {
        return host_.editor_state(device) == engine::PluginEditorState::shown;
    });
}

std::string PluginEditorsModel::hide_or_show()
{
    const bool show = !any_shown();
    try {
        host_.show_editors(show);
        return {};
    } catch (const std::exception& error) {
        return std::string(show ? "Could not show the plugin windows: "
                                : "Could not hide the plugin windows: ")
               + error.what();
    }
}

void PluginEditorsModel::follow() noexcept
{
    try {
        for (const engine::DeviceId device : host_.editors_to_reopen()) {
            (void)open(device);
        }
        for (const engine::DeviceId device : host_.editors()) {
            std::string title = title_of(device);
            std::string& last = titles_[device];
            if (title.empty() || title == last) {
                continue;
            }
            // Remembered first: a plugin that does not answer is not asked again.
            last = std::move(title);
            host_.title_editor(device, last);
        }
    } catch (...) {
        // The window keeps its old title.
    }
}

} // namespace evenflow::app
