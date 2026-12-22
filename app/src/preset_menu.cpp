// SPDX-License-Identifier: AGPL-3.0-or-later

#include "preset_menu.hpp"

#include <memory>
#include <utility>

namespace evenflow::app {

namespace {

using Owner = juce::Component::SafePointer<juce::Component>;

juce::String text(const std::string& utf8)
{
    return juce::String::fromUTF8(utf8.c_str());
}

void ask_name(const Owner& owner, PresetsModel& model, const PresetsModel::Subject& subject,
              const PresetDone& done)
{
    // Deletes itself when it is answered.
    auto* const window = new juce::AlertWindow("Save Preset", "The name of the preset:",
                                               juce::MessageBoxIconType::NoIcon);
    window->addTextEditor("Preset name", {});
    window->getTextEditor("Preset name")->setTitle("Preset name");
    window->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    window->enterModalState(
        true,
        juce::ModalCallbackFunction::create([owner, window, &model, subject, done](int choice) {
            if (choice != 1 || owner == nullptr) {
                return;
            }
            const std::string name =
                window->getTextEditorContents("Preset name").trim().toStdString();
            if (!model.exists(subject, name)) {
                done(model.save(subject, name));
                return;
            }
            const auto options = juce::MessageBoxOptions()
                                     .withIconType(juce::MessageBoxIconType::QuestionIcon)
                                     .withTitle("Replace the preset?")
                                     .withMessage("There is a preset \"" + text(name)
                                                  + "\" already. Saving replaces it.")
                                     .withButton("Replace", 1)
                                     .withButton("Cancel", 0);
            juce::AlertWindow::showAsync(options, [owner, &model, subject, done, name](int reply) {
                if (reply == 1 && owner != nullptr) {
                    done(model.save(subject, name));
                }
            });
        }),
        true);
}

} // namespace

void show_presets(juce::Component& under, juce::Component& owner, PresetsModel& model,
                  const PresetsModel::Subject& subject, PresetDone done)
{
    const Owner safe(&owner);
    juce::PopupMenu menu;
    juce::PopupMenu built_in;
    for (const std::string& name : model.built_in_for(subject)) {
        built_in.addItem(text(name), [safe, &model, subject, done, name] {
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
        menu.addItem(text(readable ? entry.name : entry.name + ": " + entry.unreadable), readable,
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
            ask_name(safe, model, subject, done);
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
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void add_preset_menu(juce::PopupMenu& menu, juce::Component& owner, PresetsModel& model,
                     const ChainModel::Target& target, bool instruments, PresetDone done)
{
    const Owner safe(&owner);
    juce::PopupMenu all;
    for (const PresetsModel::Group& group : model.groups(instruments)) {
        juce::PopupMenu names;
        juce::PopupMenu built_in;
        for (const std::string& name : group.built_in) {
            built_in.addItem(text(name), [safe, &model, target, done, kind = group.kind, name] {
                if (safe != nullptr) {
                    done(model.add_built_in(target, kind, name));
                }
            });
        }
        if (built_in.getNumItems() > 0) {
            names.addSubMenu("Evenflow", built_in);
        }
        for (const engine::PresetEntry& entry : group.presets) {
            names.addItem(text(entry.name),
                          [safe, &model, target, done, kind = group.kind, name = entry.name] {
                              if (safe != nullptr) {
                                  done(model.add(target, kind, name));
                              }
                          });
        }
        all.addSubMenu(text(group.name), names);
    }
    if (all.getNumItems() > 0) {
        menu.addSubMenu("From Preset", all);
    }
}

} // namespace evenflow::app
