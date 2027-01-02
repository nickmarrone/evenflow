// SPDX-License-Identifier: AGPL-3.0-or-later

// What the browser lists, and where it goes (BRW-1, BRW-6, BRW-7, BRW-10).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/browser_model.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/groove_file.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::TempFolder;
using Section = BrowserModel::Section;
using Place = BrowserModel::Place;
using At = Place::Kind;
using namespace std::chrono_literals;

namespace {

struct Rig {
    TempFolder files;
    std::filesystem::path sounds = files.path() / "Sounds";
    engine::Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    PluginCatalog catalog;
    ProjectModels models{session, engine, catalog, files.path() / "Settings"};
    OpenProjectModels& open = models.open();
    BrowserLibrary library{files.path() / "Settings"};
    BrowserModel browser{library, models};

    Rig()
    {
        write("Kick.wav", 24'000);
        write("Loops/Break one.wav", 96'000);
        write("Loops/Break two.wav", 48'000);
        REQUIRE(library.add_folder(sounds) == "");
        wait_ready();
        open.grid.add_midi_track();
    }
    void write(const std::string& name, std::size_t frames) const
    {
        const auto file = sounds / name;
        std::filesystem::create_directories(file.parent_path());
        engine::write_audio_file(
            file, engine::AudioData(48'000, {std::vector<float>(frames, 0.1F)}));
    }
    void wait_ready()
    {
        const auto end = std::chrono::steady_clock::now() + 30s;
        while (library.sounds().folders().front().state != SoundIndex::State::ready) {
            REQUIRE(std::chrono::steady_clock::now() < end);
            std::this_thread::sleep_for(2ms);
            (void)library.poll();
        }
        (void)browser.refresh();
    }
    engine::Project& project() { return session.project(); }
    [[nodiscard]] std::vector<std::string> names() const
    {
        std::vector<std::string> all;
        for (std::size_t n = 0; n < browser.size(); ++n) {
            all.push_back(browser.item(n).name);
        }
        return all;
    }
    // The one of that name in the section.
    BrowserModel::Item find(Section section, const std::string& name)
    {
        browser.show(section);
        for (std::size_t n = 0; n < browser.size(); ++n) {
            if (browser.item(n).name == name) {
                return browser.item(n);
            }
        }
        throw std::runtime_error("the browser has no " + name);
    }
    [[nodiscard]] std::string media(std::size_t track, std::size_t scene)
    {
        const auto* const audio = project().tracks().at(track).slots.at(scene).clip.audio();
        return audio == nullptr ? std::string() : audio->file.stem().string();
    }
};

constexpr std::size_t audio_track = 0;
constexpr std::size_t midi_track = 1;

} // namespace

TEST_CASE("The browser lists what there is, and its field searches all of it",
          "[app][BRW-1][BRW-3][BRW-5]")
{
    Rig rig;
    rig.browser.show(Section::sounds);
    CHECK(rig.names() == std::vector<std::string>{"Break one", "Break two", "Kick"});
    CHECK(rig.browser.item(2).right == "0:01");
    CHECK(rig.browser.summary() == "3 things");
    CHECK(rig.browser.remark() == "in 1 folder");
    CHECK_FALSE(rig.browser.count(Section::devices));
    CHECK(rig.find(Section::devices, "Arpeggiator").right == "MIDI effect");
    CHECK(rig.find(Section::devices, "Utility").right == "Effect");
    CHECK(rig.find(Section::devices, "Hardware Instrument").right == "Instrument");
    (void)rig.find(Section::devices, "Clock");
    CHECK(rig.find(Section::presets, "Mono").right == "Utility");
    rig.browser.show(Section::grooves);
    CHECK(rig.browser.size() > 0);

    // All sections are counted while something is typed, and its words can be the folder's.
    rig.browser.show(Section::sounds);
    rig.browser.search("loops one");
    CHECK(rig.names() == std::vector<std::string>{"Break one"});
    CHECK(rig.browser.count(Section::sounds) == 1);
    CHECK(rig.browser.count(Section::devices) == 0);
    CHECK(rig.browser.summary() == "1 found");
    rig.browser.search("utility");
    CHECK(rig.browser.size() == 0);
    CHECK(rig.browser.count(Section::devices) == 1);
    CHECK(rig.browser.count(Section::presets).value_or(0) > 0);

    // And the tags, and what is a favourite.
    rig.browser.search("");
    const auto kick = rig.find(Section::sounds, "Kick");
    CHECK(rig.browser.set_tags(kick, "deep, for the end") == "");
    CHECK(rig.browser.set_favourite(rig.find(Section::devices, "Utility"), true) == "");
    rig.browser.search("the end");
    rig.browser.show(Section::sounds);
    CHECK(rig.names() == std::vector<std::string>{"Kick"});
    rig.browser.search("favourite");
    rig.browser.show(Section::devices);
    CHECK(rig.names() == std::vector<std::string>{"Utility"});
}

TEST_CASE("The browser says whose a groove is, and notices when one comes or goes",
          "[app][BRW-1][GRV-2][GRV-8]")
{
    Rig rig;
    rig.browser.show(Section::grooves);
    const std::size_t evenflows = rig.browser.size();
    CHECK(rig.browser.item(0).right == "Evenflow's");
    const auto with = [](engine::Tick move) {
        return engine::Groove{.name = "Lazy", .steps = {{}, {.move = move}}};
    };

    GroovesModel& grooves = rig.models.grooves;
    engine::write_groove_file(grooves.folder(), with(2'000));
    grooves.folder_changed();
    CHECK(rig.browser.refresh());
    const auto yours = rig.find(Section::grooves, "Lazy");
    CHECK(yours.right == "Yours");

    // Another of that name came with the Project.
    (void)rig.project().add_groove(with(-2'000));
    CHECK(rig.browser.refresh());
    REQUIRE(rig.browser.size() == evenflows + 2);
    const auto its = rig.browser.item(evenflows + 1);
    CHECK(its.right == "This Project's");
    CHECK(its.key != yours.key);

    CHECK(grooves.remove(std::get<GroovesModel::Choice>(yours.what)) == "");
    CHECK(rig.browser.refresh());
    CHECK(rig.find(Section::grooves, "Lazy").right == "This Project's");
    CHECK(rig.browser.size() == evenflows + 1);
}

TEST_CASE("Find finds what is in the browser by its name, whatever is shown there", "[app][UI-169]")
{
    Rig rig;
    rig.browser.show(Section::devices);
    rig.browser.search("no such thing");
    const auto found = rig.browser.named(" BREAK ", 100);
    REQUIRE(found.size() == 2);
    CHECK(found[0].kind == evenflow::app::Found::Kind::browser);
    CHECK(found[0].name == "Break one");
    CHECK(found[0].what == "Sound");
    CHECK(found[0].where == "Browser: Sounds / Loops");
    CHECK(found[0].section == static_cast<std::size_t>(Section::sounds));
    CHECK_FALSE(found[0].key.empty());
    CHECK(found[0].key != found[1].key);
    CHECK(rig.browser.named("break", 1).size() == 1);
    CHECK(rig.browser.named("  ", 100).empty());
    // By the name alone: a folder's finds nothing.
    CHECK(rig.browser.named("loops", 100).empty());

    const auto devices = rig.browser.named("arpegg", 100);
    REQUIRE_FALSE(devices.empty());
    CHECK(devices[0].what == "Device");
    CHECK(devices[0].where == "Browser: MIDI effect");
    CHECK(rig.browser.searched() == "no such thing"); // the browser stays as it was
    CHECK(rig.browser.section() == Section::devices);
    CHECK(rig.browser.size() == 0);
    rig.browser.search("");
    CHECK(rig.find(Section::sounds, "Break one").key == found[0].key);
}

TEST_CASE("What is in the browser goes where it belongs, and says where it cannot",
          "[app][BRW-6][GRV-6]")
{
    Rig rig;
    const auto kick = rig.find(Section::sounds, "Kick");
    const auto utility = rig.find(Section::devices, "Utility");
    const auto mono = rig.find(Section::presets, "Mono");
    rig.browser.show(Section::grooves);
    const auto groove = rig.browser.item(0);

    SECTION("a sound into a Slot, on the Timeline or on a track of its own")
    {
        const Place midi_slot{.kind = At::slot, .track = midi_track, .scene = 0};
        CHECK(rig.browser.refused(kick, midi_slot) == "A MIDI Track takes MIDI files only.");
        CHECK(rig.browser.put(kick, midi_slot) == "A MIDI Track takes MIDI files only.");
        CHECK(rig.browser.refused(kick, {.kind = At::chain}) != "");

        rig.open.grid.select_slot(audio_track, 1);
        CHECK(rig.browser.place_for(kick, false)
              == Place{.kind = At::slot, .track = audio_track, .scene = 1});
        CHECK(rig.browser.put(kick, rig.browser.place_for(kick, false)) == "");
        CHECK(rig.media(audio_track, 1) == "Kick");

        // From a Slot of another kind it makes a track, as one undo step.
        rig.open.grid.select_slot(midi_track, 2);
        const std::size_t tracks = rig.project().tracks().size();
        CHECK(rig.browser.put(kick, rig.browser.place_for(kick, false)) == "");
        REQUIRE(rig.project().tracks().size() == tracks + 1);
        CHECK(rig.media(tracks, 2) == "Kick");
        rig.session.undo();
        CHECK(rig.project().tracks().size() == tracks);

        CHECK(rig.browser.put(kick, {.kind = At::timeline, .track = audio_track,
                                     .at = 4 * engine::ticks_per_quarter_note})
              == "");
        REQUIRE(rig.project().tracks()[audio_track].timeline.size() == 1);
        CHECK(rig.project().tracks()[audio_track].timeline.front().position
              == 4 * engine::ticks_per_quarter_note);
    }
    SECTION("a Device and a preset into the Chain")
    {
        rig.open.grid.select_track(audio_track);
        CHECK(rig.browser.place_for(utility, true).kind == At::chain);
        CHECK(rig.browser.put(utility, {.kind = At::chain}) == "");
        CHECK(rig.project().tracks()[audio_track].devices.size() == 1);
        CHECK(rig.browser.put(mono, {.kind = At::track, .track = audio_track}) == "");
        CHECK(rig.project().tracks()[audio_track].devices.size() == 2);
        // A MIDI Track takes one before its Instrument, and says what comes first for others.
        CHECK(rig.browser.put(mono, {.kind = At::track, .track = midi_track}) != "");
        CHECK(rig.browser.put(rig.find(Section::devices, "Arpeggiator"),
                              {.kind = At::track, .track = midi_track})
              == "");
        CHECK(rig.project().tracks()[midi_track].devices.size() == 1);
        CHECK(rig.browser.refused(utility, {}) == "A Device goes on a track or into its Chain.");
    }
    SECTION("a groove on a clip, or on all of a track's")
    {
        CHECK(rig.browser.refused(groove, {.kind = At::slot, .track = audio_track})
              == "There is no clip in this Slot.");
        const Place slot{.kind = At::slot, .track = midi_track, .scene = 0};
        CHECK(rig.browser.refused(groove, slot) == "There is no clip in this Slot.");
        const engine::TrackId track = rig.project().tracks()[midi_track].id;
        const engine::ClipId clip = rig.project().create_midi_clip(track, 0).id;
        const engine::ClipId other = rig.project().create_midi_clip(track, 1).id;
        CHECK(rig.browser.put(groove, slot) == "");
        CHECK(rig.project().find_clip(clip)->midi->groove.has_value());
        CHECK_FALSE(rig.project().find_clip(other)->midi->groove.has_value());
        CHECK(rig.browser.put(groove, {.kind = At::track, .track = midi_track}) == "");
        CHECK(rig.project().find_clip(other)->midi->groove.has_value());
        CHECK(rig.project().grooves().size() == 1);
    }
    SECTION("a groove on an audio clip only in Slices")
    {
        const Place slot{.kind = At::slot, .track = audio_track, .scene = 0};
        REQUIRE(rig.browser.put(kick, slot) == "");
        const engine::ClipId clip = rig.project().tracks()[audio_track].slots[0].clip->id;
        rig.project().set_clip_stretch_mode(clip, engine::StretchMode::high_quality);
        for (const Place& place : {slot, Place{.kind = At::track, .track = audio_track}}) {
            CHECK(rig.browser.refused(groove, place)
                  == "A groove moves notes, or the slices of an audio clip in Slices.");
            CHECK_FALSE(rig.browser.put(groove, place).empty());
        }
        CHECK(rig.project().grooves().empty());
        rig.project().set_clip_stretch_mode(clip, engine::StretchMode::slices);
        CHECK(rig.browser.put(groove, slot) == "");
        CHECK(rig.project().find_clip(clip)->audio->groove.has_value());
    }
}

TEST_CASE("Swap tries sounds and presets in place, as one undo step", "[app][BRW-7]")
{
    Rig rig;
    const auto one = rig.find(Section::sounds, "Break one");
    const auto two = rig.find(Section::sounds, "Break two");
    const auto kick = rig.find(Section::sounds, "Kick");
    rig.open.grid.select_track(audio_track);
    CHECK(rig.browser.swap_refused() == "Select a clip first, to swap its sound.");
    rig.browser.start_swap();
    CHECK_FALSE(rig.browser.swapping());

    SECTION("in a Slot")
    {
        REQUIRE(rig.browser.put(one, {.kind = At::slot, .track = audio_track, .scene = 0}) == "");
        CHECK(rig.browser.swap_refused() == "");
        rig.browser.start_swap();
        REQUIRE(rig.browser.swapping());
        CHECK(rig.browser.try_item(two) == "");
        CHECK(rig.media(audio_track, 0) == "Break two");
        CHECK(rig.browser.try_item(kick) == "");
        CHECK(rig.media(audio_track, 0) == "Kick");
        rig.browser.end_swap();
        rig.session.undo();
        CHECK(rig.media(audio_track, 0) == "Break one");
    }
    SECTION("on the Timeline, where the place and the length stay")
    {
        REQUIRE(rig.browser.put(one, {.kind = At::timeline, .track = audio_track, .at = 0}) == "");
        const auto& timeline = rig.project().tracks()[audio_track].timeline;
        const engine::Tick end = timeline.front().end(rig.project().tempo_map());
        rig.browser.start_swap();
        REQUIRE(rig.browser.swapping());
        CHECK(rig.browser.try_item(two) == "");
        CHECK(rig.browser.try_item(kick) == "");
        REQUIRE(timeline.size() == 1);
        CHECK(timeline.front().clip.audio()->file.stem() == "Kick");
        CHECK(timeline.front().position == 0);
        CHECK(timeline.front().end(rig.project().tempo_map()) <= end);
        rig.browser.end_swap();
        rig.session.undo();
        REQUIRE(rig.project().tracks()[audio_track].timeline.size() == 1);
        CHECK(rig.project().tracks()[audio_track].timeline.front().clip.audio()->file.stem()
              == "Break one");
    }
    SECTION("of a Device, which has only its own presets listed")
    {
        REQUIRE(rig.browser.put(rig.find(Section::devices, "Utility"), {.kind = At::chain}) == "");
        const engine::DeviceId device =
            engine::id_of(rig.project().tracks()[audio_track].devices.front());
        rig.models.chain.select_device(device, false);
        rig.browser.show(Section::presets);
        const std::size_t all = rig.browser.size();
        REQUIRE(rig.browser.swap_refused() == "");
        rig.browser.start_swap();
        REQUIRE(rig.browser.swapping());
        CHECK(rig.browser.size() < all);
        const auto sides = [&] {
            return rig.project().tracks()[audio_track].device<engine::EffectDevice>(device)
                ->values[engine::UtilitySetting::sides];
        };
        const double before = sides();
        for (std::size_t n = 0; n < rig.browser.size(); ++n) {
            CHECK(rig.browser.item(n).right == "Utility");
            const auto item = rig.browser.item(n);
            CHECK(rig.browser.try_item(item) == "");
        }
        CHECK(rig.browser.try_item(rig.find(Section::presets, "Mono")) == "");
        CHECK(sides() != before);
        rig.browser.end_swap();
        CHECK(rig.browser.size() == all);
        rig.session.undo();
        CHECK(sides() == before);
    }
}

TEST_CASE("This Project lists its sounds with where each is used", "[app][BRW-10]")
{
    Rig rig;
    const auto kick = rig.find(Section::sounds, "Kick");
    REQUIRE(rig.browser.put(kick, {.kind = At::slot, .track = audio_track, .scene = 0}) == "");
    REQUIRE(rig.browser.put(kick, {.kind = At::slot, .track = audio_track, .scene = 2}) == "");
    rig.browser.show(Section::project);
    std::size_t uses = 0;
    for (std::size_t n = 0; n < rig.browser.size(); ++n) {
        const auto item = rig.browser.item(n);
        CHECK(item.name.starts_with("Kick"));
        CHECK(rig.browser.refused(item, {.kind = At::slot}) != "");
        const auto first = rig.browser.next_use(item);
        REQUIRE(first);
        CHECK(first->kind == Found::Kind::clip);
        uses += std::get<BrowserModel::Media>(item.what).uses.size();
        if (std::get<BrowserModel::Media>(item.what).uses.size() == 2) {
            CHECK(rig.browser.next_use(item)->clip != first->clip);
            CHECK(rig.browser.next_use(item)->clip == first->clip);
        }
    }
    CHECK(uses == 2);
    CHECK_FALSE(rig.browser.next_use(kick));
}
