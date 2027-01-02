// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/browser_library.hpp>
#include <evenflow/app/browser_search.hpp>
#include <evenflow/app/find.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/presets_model.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/app/grooves_model.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/engine/groove.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace evenflow::app {

class GridModel;
class NoteEditorModel;
class ProjectModels;
class ProjectSession;
class TimelineEditor;

// What the browser lists (BRW-1), finds as it is typed (BRW-3), and does with it (BRW-6,
// BRW-7), without the window. For one open Project. UI thread only.
class BrowserModel {
public:
    // `models` has a Project open, which this must not outlive.
    BrowserModel(BrowserLibrary& library, ProjectModels& models);

    enum class Section { sounds, devices, plugins, presets, grooves, tunings, project };
    static constexpr std::size_t sections = 7;

    struct Sound {
        std::filesystem::path file;
        bool midi = false;
    };
    // A Device that comes with Evenflow.
    struct OwnDevice {
        enum class Kind { effect, effect_stack, instrument_stack, hardware_instrument, cv_level, clock };
        Kind kind = Kind::effect;
        engine::EffectKind effect{};
    };
    struct Plugin {
        engine::PluginInfo info;
    };
    struct Preset {
        std::string kind; // PresetsModel::Group::kind
        std::string name;
        enum class From { evenflow, user, plugin };
        From from = From::user;
        std::optional<engine::PluginPreset> own{}; // of a plugin's own
    };
    // A scale of the user's, by the item's name.
    struct Scale {};
    struct Media {
        std::vector<Found> uses; // in the order of the tracks
    };
    struct Item {
        std::string name;
        std::string right;              // how long, whose, or what for
        std::vector<std::string> about; // up to two lines
        std::string key;                // for its tags; empty if it can have none
        std::variant<Sound, OwnDevice, Plugin, Preset, GroovesModel::Choice, Scale, Media> what;
    };

    void show(Section section);
    [[nodiscard]] Section section() const noexcept { return section_; }
    void search(const std::string& text);
    [[nodiscard]] const std::string& searched() const noexcept { return text_; }

    // What is found in the section shown, the best first.
    [[nodiscard]] std::size_t size() const noexcept { return found_.size(); }
    [[nodiscard]] const Item& item(std::size_t row) const { return items().at(found_.at(row)); }
    // How many are found in another, for its button; nothing while nothing is typed.
    [[nodiscard]] std::optional<std::size_t> count(Section section) const;
    // What to say of all of it: "7 found", and that a folder is missing or being read.
    [[nodiscard]] std::string summary() const;
    [[nodiscard]] std::string remark() const;

    // For Find (UI-169): what has it in its name, whatever is shown or searched here, without
    // the files of this Project, whose clips Find has. The best first, and at most so many.
    [[nodiscard]] std::vector<Found> named(const std::string& text, std::size_t most);

    // Brings the lists up to date. True if what is found may be other than before.
    bool refresh(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    // The presets, grooves and folders on disk may have changed.
    void look_again();

    // Of which the user can remove some.
    [[nodiscard]] GroovesModel& grooves() const noexcept { return models_.grooves; }

    [[nodiscard]] const BrowserMarks::Marks& marks(const Item& item) const;
    std::string set_favourite(const Item& item, bool on);
    std::string set_tags(const Item& item, const std::string& separated_by_commas);

    // ---- Putting it somewhere (BRW-6) -----------------------------------------------------

    struct Place {
        enum class Kind {
            nowhere,
            slot,     // of the track and Scene
            track,    // its head or its row
            timeline, // the row of the track, at the tick
            chain,    // of the selected track
            free,     // of the Grid, right of the tracks: a new one
        };
        Kind kind = Kind::nowhere;
        std::size_t track = 0;
        std::size_t scene = 0;
        engine::Tick at = 0;
        friend bool operator==(const Place&, const Place&) = default;
    };
    // Why it cannot go there; empty if it can.
    [[nodiscard]] std::string refused(const Item& item, const Place& place) const;
    // Each returns why it did not work, or nothing.
    std::string put(const Item& item, const Place& place);
    // Where it belongs by what is selected, for Return.
    [[nodiscard]] Place place_for(const Item& item, bool on_timeline) const;
    // The next of the places that a file of the Project is used at.
    [[nodiscard]] std::optional<Found> next_use(const Item& item);

    // ---- Swap (BRW-7) ---------------------------------------------------------------------

    // Why there is nothing to swap; empty if there is.
    [[nodiscard]] std::string swap_refused() const;
    // From here on try_item() puts presets onto the selected Device, or sounds in place of the
    // selected clip, all of it one undo step. Of presets only those for the Device are listed.
    void start_swap();
    void end_swap();
    [[nodiscard]] bool swapping() const noexcept { return swap_.has_value(); }
    std::string try_item(const Item& item);

private:
    struct Listed {
        std::vector<Item> items;
        BrowserSearch search;
        std::string made_from; // what it was listed from, to tell whether it has changed
        std::chrono::steady_clock::time_point at;
    };
    struct Swap {
        Gesture gesture;
        std::optional<PresetsModel::Subject> device{};
        std::string kind{};
        // Or a clip, in a Slot or on the Timeline:
        std::optional<Place> slot{};
        engine::ClipId clip{};
    };

    [[nodiscard]] const std::vector<Item>& items() const
    {
        return lists_[static_cast<std::size_t>(section_)].items;
    }
    // What the section would be listed from now.
    [[nodiscard]] std::string source_of(Section section) const;
    [[nodiscard]] std::vector<Item> list(Section section) const;
    [[nodiscard]] std::vector<Item> list_sounds() const;
    [[nodiscard]] std::vector<Item> list_devices() const;
    [[nodiscard]] std::vector<Item> list_plugins() const;
    [[nodiscard]] std::vector<Item> list_presets() const;
    [[nodiscard]] std::vector<Item> list_grooves() const;
    [[nodiscard]] std::vector<Item> list_tunings() const;
    [[nodiscard]] std::vector<Item> list_media() const;
    bool bring_up_to_date(Section section, std::chrono::steady_clock::time_point now);
    void find();
    [[nodiscard]] std::optional<Swap> what_to_swap() const;
    [[nodiscard]] static bool goes_in_chain(const Item& item);
    [[nodiscard]] const engine::PluginInfo* plugin_for(const Preset& preset) const;
    std::string add_to_chain(const Item& item);
    [[nodiscard]] std::vector<engine::ClipId> clips_at(const Place& place) const;
    [[nodiscard]] bool has_grooves(engine::ClipId id) const;
    std::string put_groove(const engine::Groove& groove, const Place& place);

    BrowserLibrary& library_;
    ProjectModels& models_;
    ProjectSession& session_;
    GridModel& grid_;
    TimelineEditor& timeline_;
    Section section_ = Section::sounds;
    std::string text_;
    std::array<Listed, sections> lists_;
    std::vector<std::size_t> found_;
    std::array<std::size_t, sections> counts_{};
    std::uint64_t looked_ = 0; // goes up with look_again()
    bool listed_for_find_ = false; // which refresh() has to tell yet
    std::optional<Swap> swap_;
    std::string gone_to_; // the file of next_use(), and which use is next
    std::size_t next_ = 0;
};

} // namespace evenflow::app
