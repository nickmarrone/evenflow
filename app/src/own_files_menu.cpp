// SPDX-License-Identifier: AGPL-3.0-or-later

#include "own_files_menu.hpp"

#include "juce_text.hpp"
#include "name_dialog.hpp"
#include "track_text.hpp"

namespace evenflow::app {

void add_own_files(juce::PopupMenu& menu, juce::Component& owner, const OwnFiles& files,
                   const std::function<void(const std::string&)>& done)
{
    const juce::Component::SafePointer<juce::Component> safe(&owner);
    juce::PopupMenu all;
    for (const std::string& name : files.names) {
        juce::PopupMenu of;
        of.addItem("Rename...", [safe, name, done, one = files.one, rename = files.rename] {
            if (safe == nullptr) {
                return;
            }
            ask_name(*safe,
                     {.title = "Rename " + one,
                      .message = "The new name:",
                      .field = one + " name",
                      .button = "Rename",
                      .now = utf8(name)},
                     [name, done, rename](const std::string& to) { done(rename(name, to)); });
        });
        of.addItem(files.remove_text, [safe, name, done, remove = files.remove] {
            if (safe != nullptr) {
                done(remove(name));
            }
        });
        (files.title.isEmpty() ? menu : all).addSubMenu(utf8(name), of);
    }
    if (all.getNumItems() > 0) {
        menu.addSubMenu(files.title, all);
    }
}

bool move_to_trash(const std::filesystem::path& file)
{
    return file_of(file).moveToTrash();
}

} // namespace evenflow::app
