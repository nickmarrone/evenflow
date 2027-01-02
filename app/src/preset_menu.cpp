// SPDX-License-Identifier: AGPL-3.0-or-later

#include "preset_menu.hpp"

#include "name_dialog.hpp"
#include "own_files_menu.hpp"
#include "track_text.hpp"

#include <memory>
#include <utility>

namespace evenflow::app {

namespace {

using Owner = juce::Component::SafePointer<juce::Component>;

void save_named(const Owner& owner, PresetsModel& model, const PresetsModel::Subject& subject,
                const PresetDone& done)
{
    ask_name(*owner,
             {.title = "Save Preset",
              .message = "The name of the preset:",
              .field = "Preset name",
              .button = "Save"},
             [owner, &model, subject, done](const std::string& name) {
                 if (!model.exists(subject, name)) {
                     done(model.save(subject, name));
                     return;
                 }
                 const auto options = juce::MessageBoxOptions()
                                          .withIconType(juce::MessageBoxIconType::QuestionIcon)
                                          .withTitle("Replace the preset?")
                                          .withMessage("There is a preset \"" + utf8(name)
                                                       + "\" already. Saving replaces it.")
                                          .withButton("Replace", 1)
                                          .withButton("Cancel", 0);
                 juce::AlertWindow::showAsync(
                     options, [owner, &model, subject, done, name](int reply) {
                         if (reply == 1 && owner != nullptr) {
                             done(model.save(subject, name));
                         }
                     });
             });
}

} // namespace

void show_presets(juce::Component& under, juce::Component& owner, PresetsModel& model,
                  const PresetsModel::Subject& subject, PresetDone done)
{
    const Owner safe(&owner);
    juce::PopupMenu menu;
    juce::PopupMenu built_in;
    for (const std::string& name : model.built_in_for(subject)) {
        built_in.addItem(utf8(name), [safe, &model, subject, done, name] {
            if (safe != nullptr) {
                done(model.load_built_in(subject, name));
            }
        });
    }
    if (built_in.getNumItems() > 0) {
        menu.addSubMenu("Evenflow", built_in);
    }
    for (const engine::PresetEntry& entry : model.presets_for(subject)) {
        const bool readable = entry.unreadable.empty();
        menu.addItem(utf8(readable ? entry.name : entry.name + ": " + entry.unreadable), readable,
                     false, [safe, &model, subject, done, name = entry.name] {
                         if (safe != nullptr) {
                             done(model.load(subject, name));
                         }
                     });
    }
    if (menu.getNumItems() == 0) {
        menu.addItem("No presets yet", false, false, [] {});
    }
    menu.addSeparator();
    menu.addItem("Save...", [safe, &model, subject, done] {
        if (safe != nullptr) {
            save_named(safe, model, subject, done);
        }
    });
    menu.addItem("Save as Default", [safe, &model, subject, done] {
        if (safe != nullptr) {
            done(model.save_as_default(subject));
        }
    });
    menu.addItem("Forget the Default", model.has_default(subject), false,
                 [safe, &model, subject, done] {
                     if (safe != nullptr) {
                         done(model.forget_default(subject));
                     }
                 });
    std::vector<std::string> names;
    for (const engine::PresetEntry& entry : model.presets_for(subject)) {
        names.push_back(entry.name);
    }
    add_own_files(menu, owner,
                  {.title = "Your Presets",
                   .one = "Preset",
                   .names = std::move(names),
                   .rename = [&model, subject](const std::string& from, const std::string& to) {
                       return model.rename(subject, from, to);
                   },
                   .remove = [&model, subject](const std::string& name) {
                       return model.remove(subject, name, move_to_trash);
                   }},
                  done);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void add_preset_menu(juce::PopupMenu& menu, juce::Component& owner, PresetsModel& model,
                     const ChainModel::Target& target, PresetsModel::Of which, PresetDone done)
{
    const Owner safe(&owner);
    juce::PopupMenu all;
    for (const PresetsModel::Group& group : model.groups(which)) {
        juce::PopupMenu names;
        juce::PopupMenu built_in;
        for (const std::string& name : group.built_in) {
            built_in.addItem(utf8(name), [safe, &model, target, done, kind = group.kind, name] {
                if (safe != nullptr) {
                    done(model.add_built_in(target, kind, name));
                }
            });
        }
        if (built_in.getNumItems() > 0) {
            names.addSubMenu("Evenflow", built_in);
        }
        for (const engine::PresetEntry& entry : group.presets) {
            names.addItem(utf8(entry.name),
                          [safe, &model, target, done, kind = group.kind, name = entry.name] {
                              if (safe != nullptr) {
                                  done(model.add(target, kind, name));
                              }
                          });
        }
        all.addSubMenu(utf8(group.name), names);
    }
    if (all.getNumItems() > 0) {
        menu.addSubMenu("From Preset", all);
    }
}

} // namespace evenflow::app
