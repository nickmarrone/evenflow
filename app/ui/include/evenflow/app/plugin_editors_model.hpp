// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/project.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace evenflow::app {

// The plugins' own editors, each in a floating window of its own titled with the
// names of its track and its plugin, and the command that hides or shows them all
// (PLG-30). Which are open is the engine's to say: the user closes one in its own
// window, and it goes with its plugin.
//
// Nothing here throws. Opening an editor waits for the plugin to make it. UI thread
// only. The session and the engine must outlive it.
class PluginEditorsModel {
public:
    PluginEditorsModel(ProjectSession& session, engine::PluginHost& host);

    // The app's window, which the editors stay above, as the desktop knows it; 0 or
    // nothing for none. Asked whenever an editor is opened.
    std::function<std::uint64_t()> owner = {};

    // Opens the editor of the plugin of `device`, or brings it to the front if it is
    // open. Returns a message for the user, or an empty string: it says why there is
    // none to see, such as a plugin without an editor.
    std::string open(engine::DeviceId device);

    [[nodiscard]] bool any_open() const;
    // One at least is shown, so hide_or_show() hides them.
    [[nodiscard]] bool any_shown() const;
    // Hides all the editors if one is shown; otherwise shows those that are open.
    // Returns a message for the user, or an empty string.
    std::string hide_or_show();

    // Gives the windows of a renamed track their new titles, and opens those again whose
    // plugin has gone to its other state (DEV-1). Call it now and then.
    void follow() noexcept;

private:
    [[nodiscard]] std::string title_of(engine::DeviceId device) const;

    ProjectSession& session_;
    engine::PluginHost& host_;
    // What the window of each device was last titled.
    std::map<engine::DeviceId, std::string> titles_;
};

} // namespace evenflow::app
