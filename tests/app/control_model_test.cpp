// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/control_model.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <tuple>
#include <vector>

using evenflow::app::ControlModel;
using evenflow::app::ControlSpec;

namespace {

ControlSpec frequency()
{
    return {.min = 20.0, .max = 20000.0, .default_value = 1000.0, .unit = "Hz", .decimals = 1};
}

ControlSpec gain()
{
    return {.min = -60.0, .max = 6.0, .default_value = 0.0, .unit = "dB", .decimals = 1};
}

} // namespace

TEST_CASE("A control starts at its default", "[app][UI-21]")
{
    const ControlModel model(frequency());
    CHECK(model.value() == Catch::Approx(1000.0));
}

TEST_CASE("A ratio is shown and typed with its :1 unit close", "[app][UI-21][CMP-1]")
{
    ControlModel ratio(ControlSpec{.min = 1.0,
                                   .max = 20.0,
                                   .default_value = 4.0,
                                   .unit = ":1",
                                   .decimals = 1,
                                   .curve = ControlSpec::Curve::logarithmic});
    CHECK(ratio.display() == "4.0:1");
    REQUIRE(ratio.set_text("8"));
    CHECK(ratio.display() == "8.0:1");
    REQUIRE(ratio.set_text("8:1"));
    CHECK(ratio.value() == Catch::Approx(8.0));
}

TEST_CASE("A time may be typed in samples", "[app][UI-21][HWD-8]")
{
    ControlSpec spec{.min = -20.0, .max = 100.0, .unit = "ms", .decimals = 1};
    CHECK_FALSE(ControlModel(spec).set_text("96 samples"));
    spec.per_sample = 1000.0 / 48'000.0;
    ControlModel time(spec);
    REQUIRE(time.set_text("96 samples"));
    CHECK(time.value() == Catch::Approx(2.0));
    REQUIRE(time.set_text("-48smp"));
    CHECK(time.value() == Catch::Approx(-1.0));
    REQUIRE(time.set_text("3"));
    CHECK(time.value() == Catch::Approx(3.0));
}

TEST_CASE("A control resets to its default", "[app][UI-21]")
{
    ControlModel model(frequency());
    model.set_value(440.0);
    REQUIRE(model.value() == Catch::Approx(440.0));
    model.reset();
    CHECK(model.value() == Catch::Approx(1000.0));
}

TEST_CASE("A value set outside the range is clamped into it", "[app][UI-21]")
{
    ControlModel model(frequency());
    model.set_value(1.0e9);
    CHECK(model.value() == Catch::Approx(20000.0));
    model.set_value(-5.0);
    CHECK(model.value() == Catch::Approx(20.0));
}

TEST_CASE("A control shows its value and unit", "[app][UI-21]")
{
    ControlModel model(frequency());
    CHECK(model.display() == "1.00 kHz");
    model.set_value(440.26);
    CHECK(model.display() == "440.3 Hz");
    model.set_value(250.0);
    CHECK(model.display() == "250.0 Hz");
    model.set_value(2500.0);
    CHECK(model.display() == "2.50 kHz");

    ControlModel percent({.min = 0.0, .max = 100.0, .default_value = 50.0, .unit = "%",
                          .decimals = 0});
    CHECK(percent.display() == "50%");

    ControlModel plain({.min = 0.0, .max = 1.0, .default_value = 0.5, .unit = "", .decimals = 2});
    CHECK(plain.display() == "0.50");

    ControlModel db(gain());
    db.set_value(-6.0);
    CHECK(db.display() == "-6.0 dB");
}

TEST_CASE("A frequency shows a k from 1000 Hz", "[app][UI-21]")
{
    ControlModel split({.min = 50.0, .max = 1000.0, .default_value = 250.0, .unit = "Hz",
                        .decimals = 0});
    CHECK(split.display() == "250 Hz");
    CHECK(split.set_text("400"));
    CHECK(split.display() == "400 Hz");
    CHECK(split.set_text("1k"));
    CHECK(split.display() == "1.00 kHz");

    ControlModel high({.min = 1000.0, .max = 12000.0, .default_value = 2500.0, .unit = "Hz",
                       .decimals = 2});
    CHECK(high.display() == "2.50 kHz");
    CHECK(high.set_text("5k"));
    CHECK(high.value() == Catch::Approx(5000.0));
    CHECK(high.display() == "5.00 kHz");
    CHECK(high.set_text("12000"));
    CHECK(high.display() == "12.00 kHz");
}

TEST_CASE("A typed value is accepted with or without its unit", "[app][UI-21]")
{
    ControlModel model(frequency());

    CHECK(model.set_text("440"));
    CHECK(model.value() == Catch::Approx(440.0));
    CHECK(model.set_text("  523.25 Hz "));
    CHECK(model.value() == Catch::Approx(523.25));
    CHECK(model.set_text("880hz"));
    CHECK(model.value() == Catch::Approx(880.0));
}

TEST_CASE("A typed value may carry an SI prefix", "[app][UI-21]")
{
    ControlModel model(frequency());
    CHECK(model.set_text("1.5k"));
    CHECK(model.value() == Catch::Approx(1500.0));
    CHECK(model.set_text("2 kHz"));
    CHECK(model.value() == Catch::Approx(2000.0));
    CHECK(model.set_text("50000m"));
    CHECK(model.value() == Catch::Approx(50.0));

    ControlModel seconds({.min = 0.0, .max = 10.0, .default_value = 1.0, .unit = "s",
                          .decimals = 3});
    CHECK(seconds.set_text("250ms"));
    CHECK(seconds.value() == Catch::Approx(0.25));
}

TEST_CASE("A control whose unit starts with a prefix letter reads it as the unit", "[app][UI-21]")
{
    ControlModel milliseconds({.min = 0.0, .max = 1000.0, .default_value = 10.0, .unit = "ms",
                               .decimals = 1});
    CHECK(milliseconds.set_text("250ms"));
    CHECK(milliseconds.value() == Catch::Approx(250.0));
    CHECK(milliseconds.set_text("0.5"));
    CHECK(milliseconds.value() == Catch::Approx(0.5));
}

TEST_CASE("A typed negative or decimal value parses", "[app][UI-21]")
{
    ControlModel model(gain());
    CHECK(model.set_text("-12.5 dB"));
    CHECK(model.value() == Catch::Approx(-12.5));
    CHECK(model.set_text("+3"));
    CHECK(model.value() == Catch::Approx(3.0));
    CHECK(model.set_text("-6dB"));
    CHECK(model.value() == Catch::Approx(-6.0));
}

TEST_CASE("A typed value outside the range is clamped into it", "[app][UI-21]")
{
    ControlModel model(gain());
    CHECK(model.set_text("20"));
    CHECK(model.value() == Catch::Approx(6.0));
    CHECK(model.set_text("-100"));
    CHECK(model.value() == Catch::Approx(-60.0));
}

TEST_CASE("Text that is not a value is refused and leaves the value alone", "[app][UI-21]")
{
    ControlModel model(frequency());
    model.set_value(440.0);

    CHECK_FALSE(model.set_text(""));
    CHECK_FALSE(model.set_text("   "));
    CHECK_FALSE(model.set_text("abc"));
    CHECK_FALSE(model.set_text("12 volts"));
    CHECK_FALSE(model.set_text("1.2.3"));
    CHECK_FALSE(model.set_text("nan"));
    CHECK_FALSE(model.set_text("inf"));
    CHECK_FALSE(model.set_text("1e999"));
    CHECK(model.value() == Catch::Approx(440.0));
}

TEST_CASE("A control reports whether it is at its default", "[app][UI-21]")
{
    ControlModel model(frequency());
    CHECK(model.is_default());
    model.set_value(441.0);
    CHECK_FALSE(model.is_default());
    model.reset();
    CHECK(model.is_default());
}

TEST_CASE("A value with many digits is shown in full", "[app][UI-21]")
{
    const ControlModel wide({.min = 0.0, .max = 1.0e100, .default_value = 1.0e100, .unit = "", .decimals = 2});
    const std::string text = wide.display();
    CHECK(text.size() == 104); // 101 digits, the point and two decimals
    CHECK(text.starts_with("1000000000"));
    CHECK(text.ends_with(".00"));
}

TEST_CASE("A control's lowest value can be shown and typed as a word", "[app][UI-21][MIX-1]")
{
    // A fader whose bottom is silence: "-inf dB".
    ControlSpec spec = gain();
    spec.min = -80.0;
    spec.min_text = "-inf";
    ControlModel model(spec);

    CHECK(model.display(-80.0) == "-inf dB");
    CHECK(model.display(-79.9) == "-79.9 dB");
    CHECK(model.display(0.0) == "0.0 dB");

    model.set_value(-3.0);
    REQUIRE(model.set_text("-inf"));
    CHECK(model.value() == -80.0);
    model.set_value(-3.0);
    REQUIRE(model.set_text("  -INF dB "));
    CHECK(model.value() == -80.0);
    // Typed numbers still work, and still clamp.
    REQUIRE(model.set_text("-100"));
    CHECK(model.value() == -80.0);
    REQUIRE(model.set_text("-12 dB"));
    CHECK(model.value() == Catch::Approx(-12.0));
    // Other words are not values.
    CHECK_FALSE(model.set_text("-infinity"));
    CHECK_FALSE(model.set_text("inf"));
    CHECK_FALSE(model.set_text("-inf Hz"));
    CHECK(model.value() == Catch::Approx(-12.0));

    // Without it, "-inf" is not a value, as before.
    ControlModel plain(gain());
    CHECK_FALSE(plain.set_text("-inf"));
}

TEST_CASE("A logarithmic control keeps its skew when the spec changes", "[app][UI-21][FX-2]")
{
    ControlModel model(frequency());
    ControlSpec spec = frequency();
    spec.min = 20.0;
    spec.max = 20000.0;
    spec.curve = ControlSpec::Curve::logarithmic;
    const ControlModel skewed(spec);
    CHECK(skewed.spec().curve == ControlSpec::Curve::logarithmic);
    // The travel at the middle is the geometric mean, not the arithmetic one.
    CHECK(skewed.display(2000.0) == "2.00 kHz");
    // Typing still parses with a prefix, as before.
    CHECK(model.set_text("2.5k"));
    CHECK(model.value() == Catch::Approx(2500.0));
}

TEST_CASE("A control of a note shows its name, and takes a name or a number", "[app][UI-21]")
{
    ControlModel note({.min = 0.0, .max = 127.0, .default_value = 60.0, .unit = {}, .decimals = 0,
                       .min_text = {}, .notes = true});
    CHECK(note.display() == "C4");
    for (const auto& [typed, value, shown] :
         std::vector<std::tuple<const char*, double, const char*>>{{"C3", 48, "C3"},
                                                                   {" f#2 ", 42, "F#2"},
                                                                   {"Bb4", 70, "A#4"},
                                                                   {"b3", 59, "B3"},
                                                                   {"C-1", 0, "C-1"},
                                                                   {"G9", 127, "G9"},
                                                                   {"61", 61, "C#4"}}) {
        INFO(typed);
        CHECK(note.set_text(typed));
        CHECK(note.value() == value);
        CHECK(note.display() == shown);
    }
    for (const char* typed : {"H3", "G#9", "Cb-1", "C", "C#", "C4x", "C44"}) {
        INFO(typed);
        CHECK_FALSE(note.set_text(typed));
    }
}

TEST_CASE("A frequency of a thousand hertz and up is shown in kHz", "[app][UI-21]")
{
    ControlModel model(frequency());
    CHECK(model.set_text("5k"));
    CHECK(model.value() == Catch::Approx(5000.0));
    CHECK(model.display() == "5.00 kHz");
    CHECK(model.display(8000.0) == "8.00 kHz");
    CHECK(model.display(999.0) == "999.0 Hz");

    ControlModel whole({.min = 20.0, .max = 20000.0, .default_value = 8000.0, .unit = "Hz",
                        .decimals = 0});
    CHECK(whole.display() == "8.00 kHz");
    CHECK(whole.set_text("5k"));
    CHECK(whole.display() == "5.00 kHz");

    // A logarithmic control keeps the same words and range.
    ControlSpec log = frequency();
    log.curve = ControlSpec::Curve::logarithmic;
    ControlModel curved(log);
    CHECK(curved.spec().curve == ControlSpec::Curve::logarithmic);
    CHECK(curved.set_text("250"));
    CHECK(curved.display() == "250.0 Hz");
}

TEST_CASE("A share is shown and typed in percent", "[app][UI-21]")
{
    ControlModel share(ControlSpec{.max = 1.0, .unit = "%", .decimals = 0, .share = true});
    share.set_value(0.25);
    CHECK(share.display() == "25%");
    CHECK(share.set_text("80"));
    CHECK(share.value() == 0.8);
    CHECK(share.set_text("40 %"));
    CHECK(share.value() == 0.4);
}
