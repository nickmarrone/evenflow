// SPDX-License-Identifier: AGPL-3.0-or-later

// The app's own preferences, kept in the user's settings folder beside the
// audio settings and never in a Project (PRJ-5): the Stretch mode new clips
// start in (AUD-31). Folders are the tests' own.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/app_preferences.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace evenflow::app;
using evenflow::engine::StretchMode;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("New clips start in High quality unless the user chose otherwise", "[app][AUD-31]")
{
    const AppPreferences preferences;
    CHECK(preferences.default_stretch_mode == StretchMode::high_quality);
}

TEST_CASE("The default Stretch mode is saved and loaded", "[app][AUD-31]")
{
    TempFolder folder;
    const auto file = app_preferences_file(folder.path() / "settings");
    // Nothing saved yet: nothing, and not an error.
    std::string error = "not set";
    CHECK_FALSE(load_app_preferences(file, &error).has_value());
    CHECK(error.empty());

    AppPreferences preferences;
    preferences.default_stretch_mode = StretchMode::repitch;
    REQUIRE(save_app_preferences(file, preferences, &error));
    CHECK(error.empty());
    const auto loaded = load_app_preferences(file, &error);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == preferences);

    preferences.default_stretch_mode = StretchMode::high_quality;
    REQUIRE(save_app_preferences(file, preferences));
    CHECK(load_app_preferences(file)->default_stretch_mode == StretchMode::high_quality);
}

TEST_CASE("Preferences text with unknown lines still loads; broken text is refused",
          "[app][AUD-31]")
{
    std::string error;
    const auto newer = app_preferences_from_text(
        "evenflow-preferences\t1\nsomething_new\tx\ndefault_stretch_mode\trepitch\n", &error);
    REQUIRE(newer.has_value());
    CHECK(newer->default_stretch_mode == StretchMode::repitch);

    CHECK_FALSE(app_preferences_from_text("hello\n", &error).has_value());
    CHECK_FALSE(error.empty());
    CHECK_FALSE(app_preferences_from_text("evenflow-preferences\t9\n", &error).has_value());
    CHECK_THAT(error, ContainsSubstring("version 9"));
}

TEST_CASE("A preference this version does not know the word for keeps its default, and the "
          "others load",
          "[app][AUD-31][AUD-2]")
{
    std::string error = "left over";
    const auto tape = app_preferences_from_text("evenflow-preferences\t1\n"
                                                "default_stretch_mode\ttape\n"
                                                "reference_media_in_place\ttrue\n",
                                                &error);
    REQUIRE(tape.has_value());
    CHECK(tape->default_stretch_mode == StretchMode::high_quality);
    CHECK(tape->reference_media_in_place);

    const auto sometimes = app_preferences_from_text("evenflow-preferences\t1\n"
                                                     "reference_media_in_place\tsometimes\n"
                                                     "default_stretch_mode\trepitch\n");
    REQUIRE(sometimes.has_value());
    CHECK_FALSE(sometimes->reference_media_in_place);
    CHECK(sometimes->default_stretch_mode == StretchMode::repitch);
}

TEST_CASE("A preferences file that cannot be read is reported and the defaults stay",
          "[app][AUD-31]")
{
    TempFolder folder;
    const auto file = app_preferences_file(folder.path());
    {
        std::ofstream out(file);
        out << "garbage\n";
    }
    std::string error;
    CHECK_FALSE(load_app_preferences(file, &error).has_value());
    CHECK_FALSE(error.empty());
}

TEST_CASE("Imported files are copied into the Project unless the user chose to reference them",
          "[app][AUD-2]")
{
    TempFolder folder;
    const auto file = app_preferences_file(folder.path());
    CHECK_FALSE(AppPreferences{}.reference_media_in_place);

    AppPreferences preferences;
    preferences.reference_media_in_place = true;
    REQUIRE(save_app_preferences(file, preferences));
    const auto loaded = load_app_preferences(file);
    REQUIRE(loaded.has_value());
    CHECK(loaded->reference_media_in_place);
    // A file from before the setting existed means copying.
    const auto older = app_preferences_from_text("evenflow-preferences\t1\n");
    REQUIRE(older.has_value());
    CHECK_FALSE(older->reference_media_in_place);
}
