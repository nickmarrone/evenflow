// SPDX-License-Identifier: AGPL-3.0-or-later

#include "audio_settings_page.hpp"

#include <evenflow/app/app_preferences.hpp>
#include "meter_bar.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "track_text.hpp"
#include <evenflow/app/look.hpp>
#include <evenflow/app/meter_model.hpp>

#include <evenflow/app/cv_calibration_flow.hpp>
#include <evenflow/app/cv_input_flows.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

namespace {

constexpr int row_height = 26;
constexpr int gap = 6;
constexpr int editor_width = 680;
constexpr int max_channel_count = 16;
// The item of the metronome's list for the cue output, past those of all channels.
constexpr int to_cue_id = 1000;

juce::String volts_text(double volts)
{
    return juce::String(volts, 2) + " V";
}

// The number typed into `editor`, or nothing if it is not one.
std::optional<double> number_in(const juce::TextEditor& editor)
{
    const auto text = editor.getText().trim().replaceCharacter(',', '.');
    if (!text.containsAnyOf("0123456789") || !text.containsOnly("0123456789+-.")
        || text.lastIndexOfAnyOf("+-") > 0) {
        return std::nullopt;
    }
    return text.getDoubleValue();
}

// What a click on `button` does, done after the field that the click took the keys from has
// taken what was typed: it hears by a message that they have left, which on a quick click comes
// after the click, when its row may be gone.
template <typename Act>
std::function<void()> after_the_fields(juce::Button& button, Act act)
{
    return [safe = juce::Component::SafePointer<juce::Button>(&button), act = std::move(act)] {
        juce::MessageManager::callAsync([safe, act]() mutable {
            if (safe != nullptr) {
                act();
            }
        });
    };
}

} // namespace

// The channel names and pairs of both directions, the CV outputs and the Hardware CV ins, edited in
// place in the page's draft settings.
class AudioSettingsPage::ChannelEditor final : public juce::Component, private juce::Timer {
public:
    using Say = std::function<void(const juce::String&)>;

    ChannelEditor(AudioSettingsPage& page, Say say)
        : page_(page), draft_(page.draft_), say_(std::move(say))
    {
        rebuild();
        startTimer(1000 / levels_per_second);
    }

    void stop_calibrating()
    {
        if (flow_ != nullptr || input_flow_ != nullptr || test_ != nullptr) {
            end_flows();
            rebuild_soon();
        }
    }

    void rebuild()
    {
        removeAllChildren();
        levels_.clear();
        owned_.clear();
        int y = 0;
        y = section("Inputs", draft_.inputs, "In", 0, y);
        if (!draft_.inputs.cv_marks().empty()) {
            y = clock_rows(y);
        }
        y += gap * 2;
        y = section("Outputs", draft_.outputs, "Out", 1, y);
        y = outboard_rows(y + gap * 2);
        setSize(editor_width, y + gap);
        page_.show_outputs();
        if (std::exchange(shows_end_, false)) {
            page_.channels_view_.setViewPosition(0, getHeight());
        }
    }

private:
    template <class T, class... Args>
    T& make(int x, int y, int w, Args&&... args)
    {
        auto* item = new T(std::forward<Args>(args)...);
        owned_.add(item);
        addAndMakeVisible(item);
        item->setBounds(x, y, w, row_height);
        return *item;
    }

    // Rebuilds once the widget that asked for it is done with its callback.
    void rebuild_soon()
    {
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ChannelEditor>(this)] {
            if (safe != nullptr) {
                safe->rebuild();
            }
        });
    }

    int section(const juce::String& title, ChannelLayout& layout, const juce::String& prefix,
                int min_count, int y)
    {
        auto& header = make<juce::Label>(0, y, 120, juce::String(), title);
        header.setFont(parts::font(15.0F, parts::Weight::semi_bold));
        auto& count = make<juce::ComboBox>(130, y, 70);
        for (int n = min_count; n <= max_channel_count; ++n) {
            count.addItem(juce::String(n) + (n == 1 ? " channel" : " channels"), n + 1);
        }
        count.setTitle(title + " count");
        count.setSelectedId(static_cast<int>(layout.count()) + 1, juce::dontSendNotification);
        count.setBounds(130, y, 120, row_height);
        count.onChange = [this, &layout, &count, prefix] {
            layout.set_count(static_cast<std::size_t>(count.getSelectedId() - 1),
                             prefix.toStdString());
            say_({});
            end_flows();
            rebuild_soon();
        };
        y += row_height + gap;

        const bool inputs = &layout == &draft_.inputs;
        for (std::size_t i = 0; i < layout.count(); ++i) {
            auto& name = make<juce::TextEditor>(0, y, inputs ? 130 : 200);
            if (inputs) {
                add_level(i, y);
            }
            const auto channel = prefix + " " + juce::String(i + 1);
            name.setTitle(channel + " name");
            name.setText(layout.names()[i], false);
            name.setTooltip("The channel's name; tracks choose from names");
            const auto commit = [this, &layout, &name, i] {
                if (layout.names()[i] == name.getText().toStdString()) {
                    return;
                }
                if (layout.rename_channel(i, name.getText().toStdString())) {
                    say_({});
                    page_.show_outputs();
                    stop_calibrating(); // the output goes by its name
                } else {
                    say_("Channel names must not be empty and must differ from every other name");
                }
                name.setText(layout.names()[i], false);
            };
            name.onReturnKey = commit;
            name.onFocusLost = commit;

            if (i % 2 == 0 && i + 1 < layout.count() && !layout.is_cv(i) && !layout.is_cv(i + 1)) {
                pair_row(layout, prefix, i, y);
            }
            if (inputs && !layout.is_paired(i)) {
                y = cv_input_rows(layout, i, y);
            }
            // Main's outputs carry audio (TRK-13).
            if (&layout == &draft_.outputs && !layout.is_paired(i)
                && (layout.is_cv(i)
                    || !draft_.main_outputs().contains(static_cast<std::uint32_t>(i)))) {
                cv_row(layout, i, y);
                if (flow_ != nullptr && calibrating_ == layout.names()[i]) {
                    y += row_height + gap;
                    reading_row(y);
                }
            }
            y += row_height + gap;
        }
        return y;
    }

    void pair_row(ChannelLayout& layout, const juce::String& prefix, std::size_t left, int y)
    {
        const auto existing = std::ranges::find_if(layout.pairs(), [left](const StereoPair& pair) {
            return pair.left == left && pair.right == left + 1;
        });
        const bool paired = existing != layout.pairs().end();
        auto& toggle = make<juce::ToggleButton>(
            220, y, 190, "Stereo pair " + juce::String(left + 1) + "+" + juce::String(left + 2));
        toggle.setTitle(prefix + " " + juce::String(left + 1) + "+" + juce::String(left + 2)
                        + " stereo");
        toggle.setToggleState(paired, juce::dontSendNotification);
        toggle.onClick = after_the_fields(toggle, [this, &layout, &toggle, left] {
            if (toggle.getToggleState()) {
                std::string name;
                for (int n = 1; name.empty() || !layout.make_pair(left, left + 1, name); ++n) {
                    name = "Stereo " + std::to_string(n);
                }
            } else {
                const auto at = std::ranges::find_if(
                    layout.pairs(), [left](const StereoPair& pair) { return pair.left == left; });
                if (at != layout.pairs().end()) {
                    layout.remove_pair(static_cast<std::size_t>(at - layout.pairs().begin()));
                }
            }
            say_({});
            end_flows();
            rebuild();
        });
        if (!paired) {
            return;
        }
        const auto index = static_cast<std::size_t>(existing - layout.pairs().begin());
        auto& name = make<juce::TextEditor>(420, y, 180);
        name.setTitle(prefix + " " + juce::String(left + 1) + "+" + juce::String(left + 2)
                      + " name");
        name.setText(existing->name, false);
        name.setTooltip("The stereo channel's name");
        const auto commit = [this, &layout, &name, index] {
            if (index >= layout.pairs().size()
                || layout.pairs()[index].name == name.getText().toStdString()) {
                return;
            }
            if (layout.rename_pair(index, name.getText().toStdString())) {
                say_({});
                page_.show_outputs();
            } else {
                say_("Channel names must not be empty and must differ from every other name");
            }
            name.setText(layout.pairs()[index].name, false);
        };
        name.onReturnKey = commit;
        name.onFocusLost = commit;
    }

    // Whether the channel is one for CV (CV-1, CV-36).
    void cv_toggle(ChannelLayout& layout, std::size_t channel, const juce::String& title,
                   const juce::String& tooltip, int y)
    {
        auto& toggle = make<juce::ToggleButton>(620, y, 60, "CV");
        toggle.setTitle(title + " CV");
        toggle.setTooltip(tooltip);
        toggle.setToggleState(layout.is_cv(channel), juce::dontSendNotification);
        toggle.onClick = after_the_fields(toggle, [this, &layout, &toggle, channel] {
            if (toggle.getToggleState()) {
                layout.mark_cv(channel);
            } else {
                layout.clear_cv(channel);
            }
            say_({});
            end_flows();
            rebuild();
        });
    }

    // The voltage at its full scale (CV-2, CV-36).
    void span_field(ChannelLayout& layout, std::size_t channel, const juce::String& title,
                    const juce::String& tooltip, int y)
    {
        const auto span_of = [&layout, channel] {
            return layout.cv_span(channel).value_or(engine::default_cv_span_volts);
        };
        make<juce::Label>(220, y, 50, juce::String(), "Span");
        auto& span = make<juce::TextEditor>(270, y, 60);
        span.setTitle(title + " span");
        span.setText(juce::String(span_of()), false);
        span.setTooltip(tooltip);
        const auto commit = [this, &layout, &span, span_of, channel] {
            const double old = span_of();
            const auto typed = number_in(span);
            if (typed && layout.mark_cv(channel, *typed)) {
                say_({});
            } else {
                say_("A span is a number of volts above 0");
            }
            span.setText(juce::String(span_of()), false);
            if (span_of() != old) {
                end_flows(); // the test levels were for the old span
                rebuild_soon();
            }
        };
        span.onReturnKey = commit;
        span.onFocusLost = commit;
        make<juce::Label>(330, y, 25, juce::String(), "V");
    }

    void calibration_state(const juce::String& title, const engine::CvCalibration& calibration,
                           int y)
    {
        const bool calibrated = calibration != engine::CvCalibration{};
        auto& state = make<juce::Label>(475, y, 140, juce::String(),
                                        calibrated ? "Calibrated" : "Not calibrated");
        state.setTitle(title + " calibration");
        if (calibrated) {
            state.setTooltip("Offset " + juce::String(calibration.offset_volts, 4) + " V, gain "
                             + juce::String(calibration.gain, 4));
        }
    }

    // Whether the output is a CV output, and if so its span and the button
    // that calibrates it (CV-1 to CV-3).
    void cv_row(ChannelLayout& layout, std::size_t channel, int y)
    {
        const auto output_title = "Out " + juce::String(channel + 1);
        cv_toggle(layout, channel, output_title, "Sends control voltage instead of audio", y);
        if (!layout.is_cv(channel)) {
            return;
        }
        span_field(layout, channel, output_title,
                   "The voltage the output gives at digital full scale", y);

        const std::string output = layout.names()[channel];
        auto& calibrate = make<juce::TextButton>(360, y, 110, "Calibrate...");
        calibrate.setTitle("Calibrate " + output_title);
        calibrate.setTooltip("Measure the output with a voltmeter and correct it; apply first");
        calibrate.onClick = [this, &layout, channel, output] {
            if (!is_applied(output)) {
                say_("Apply the settings first, then calibrate");
                return;
            }
            say_(told_of_tables(output));
            end_flows(); // ends the other output's hold before this one's begins
            calibrating_ = output;
            flow_ = std::make_unique<CvCalibrationFlow>(
                layout.cv_span(channel).value_or(engine::default_cv_span_volts),
                [this, output](std::optional<double> volts) {
                    if (page_.on_hold_cv) {
                        page_.on_hold_cv(output, volts);
                    }
                });
            rebuild_soon();
        };
        calibration_state(output_title, draft_.cv_calibration(output), y);
    }

    // Whether the input is a Hardware CV in, and if so its span, its calibration, and under them
    // what it passes and the test of that (CV-36, CV-38). Where the last row of it is.
    int cv_input_rows(ChannelLayout& layout, std::size_t channel, int y)
    {
        const auto title = "In " + juce::String(channel + 1);
        cv_toggle(layout, channel, title, "Takes in control voltage instead of audio", y);
        if (!layout.is_cv(channel)) {
            return y;
        }
        span_field(layout, channel, title,
                   "The voltage the input reads as digital full scale", y);
        const std::string input = layout.names()[channel];
        auto& calibrate = make<juce::TextButton>(360, y, 110, "Calibrate...");
        calibrate.setTitle("Calibrate " + title);
        calibrate.setTooltip("Plug in two voltages that you have measured; apply first");
        calibrate.onClick = [this, input] {
            if (const auto read = reader_of(input)) {
                say_({});
                end_flows();
                calibrating_ = input;
                input_flow_ = std::make_unique<CvInputCalibrationFlow>(*read);
                rebuild_soon();
            }
        };
        calibration_state(title, draft_.cv_input_calibration(input), y);
        y += row_height + gap;

        make<juce::Label>(220, y, 60, juce::String(), "Passes");
        auto& passes = make<juce::ComboBox>(280, y, 150);
        passes.setTitle(title + " passes");
        passes.setTooltip("Many inputs are made for sound and lose a steady voltage in a moment: "
                          "gates and clocks work with them, slow curves do not");
        passes.addItem("Steady voltages", 1);
        passes.addItem("Changes only", 2);
        passes.setSelectedId(
            layout.cv_passes(channel) == engine::CvInputPasses::changes_only ? 2 : 1,
            juce::dontSendNotification);
        passes.onChange = [&layout, &passes, channel] {
            layout.set_cv_passes(channel, passes.getSelectedId() == 2
                                              ? engine::CvInputPasses::changes_only
                                              : engine::CvInputPasses::steady_voltages);
        };
        auto& test = make<juce::TextButton>(436, y, 80, "Test...");
        test.setTitle("Test " + title);
        test.setTooltip("Finds out which, with a steady voltage that you plug in; apply first");
        test.onClick = [this, input, channel] {
            if (const auto read = reader_of(input)) {
                end_flows();
                testing_ = channel;
                read_ = *read;
                test_ = std::make_unique<CvPassesTest>();
                say_test();
            }
        };
        if (input_flow_ != nullptr && calibrating_ == input) {
            y += row_height + gap;
            voltage_row(y);
        }
        return y;
    }

    // The clock of the modular that the transport follows (SYNC-17, SYNC-18). Where they end.
    int clock_rows(int y)
    {
        // An item's id is its channel plus two.
        const auto choice = [this](int x, int at, int width, const juce::String& title,
                                   const juce::String& tooltip, const char* none,
                                   const std::optional<std::size_t>& chosen) -> juce::ComboBox& {
            auto& box = make<juce::ComboBox>(x, at, width);
            box.setTitle(title);
            box.setTooltip(tooltip);
            box.addItem(none, 1);
            for (const CvMark& mark : draft_.inputs.cv_marks()) {
                box.addItem(utf8(draft_.inputs.names()[mark.channel]),
                            static_cast<int>(mark.channel) + 2);
            }
            const bool there = chosen && draft_.inputs.is_cv(*chosen);
            box.setSelectedId(there ? static_cast<int>(*chosen) + 2 : 1,
                              juce::dontSendNotification);
            return box;
        };
        const auto channel_of = [](const juce::ComboBox& box) {
            const int id = box.getSelectedId();
            return id >= 2 ? std::optional(static_cast<std::size_t>(id - 2)) : std::nullopt;
        };
        const auto& clock = draft_.cv_clock;
        const bool follows = draft_.clock_source().has_value();
        make<juce::Label>(0, y, 90, juce::String(), "CV clock");
        auto& source = choice(90, y, 120, "CV clock",
                              "A clock of the modular that the transport follows, whatever the MIDI "
                              "ports say",
                              "None", clock ? std::optional(clock->clock) : std::nullopt);
        source.onChange = [this, &source, channel_of] {
            if (const auto channel = channel_of(source)) {
                draft_.cv_clock = draft_.cv_clock.value_or(AudioSettings::CvClock{});
                draft_.cv_clock->clock = *channel;
            } else {
                draft_.cv_clock.reset();
            }
            rebuild_soon();
        };
        y += row_height + gap;
        if (!follows) {
            return y;
        }
        auto& pulses = make<juce::ComboBox>(220, y - row_height - gap, 130);
        pulses.setTitle("CV clock pulses");
        pulses.setTooltip("How many pulses the clock has to the quarter note");
        for (const int each : engine::CvClockSource::pulse_choices) {
            pulses.addItem(juce::String(each) + (each == 1 ? " pulse a beat" : " pulses a beat"),
                           each);
        }
        pulses.setSelectedId(clock->pulses, juce::dontSendNotification);
        pulses.onChange = [this, &pulses] { draft_.cv_clock->pulses = pulses.getSelectedId(); };
        make<juce::Label>(360, y - row_height - gap, 50, juce::String(), "Offset");
        auto& offset = make<juce::TextEditor>(410, y - row_height - gap, 60);
        offset.setTitle("CV clock offset");
        offset.setTooltip("The pulses count as this much later than they come, or with a minus "
                          "earlier");
        offset.setText(juce::String(clock->offset_ms), false);
        make<juce::Label>(470, y - row_height - gap, 40, juce::String(), "ms");
        const auto commit = [this, &offset] {
            const auto typed = number_in(offset);
            if (typed && std::abs(*typed) <= engine::max_midi_offset_ms) {
                draft_.cv_clock->offset_ms = *typed;
                say_({});
            } else {
                say_("The offset is from -"
                     + juce::String(engine::max_midi_offset_ms) + " to "
                     + juce::String(engine::max_midi_offset_ms) + " ms");
            }
            offset.setText(juce::String(draft_.cv_clock->offset_ms), false);
        };
        offset.onReturnKey = commit;
        offset.onFocusLost = commit;

        make<juce::Label>(20, y, 60, juce::String(), "Reset");
        auto& reset = choice(90, y, 120, "CV clock reset",
                             "The next pulse after it is the start of the song, or of the loop",
                             "None", clock->reset);
        reset.onChange = [this, &reset, channel_of] {
            draft_.cv_clock->reset = channel_of(reset);
        };
        make<juce::Label>(220, y, 40, juce::String(), "Run");
        auto& run = choice(260, y, 120, "CV clock run",
                           "Playing starts with the next pulse as it goes on, and stops as it goes "
                           "off",
                           "None", clock->run);
        run.onChange = [this, &run, channel_of] {
            draft_.cv_clock->run = channel_of(run);
            rebuild_soon();
        };
        if (!draft_.clock_source()->run.empty()) {
            return y + row_height + gap;
        }
        auto& starts = make<juce::ToggleButton>(390, y, 230, "Starts with the first pulse");
        starts.setTitle("CV clock starts");
        starts.setTooltip("The first pulse after a silence starts the transport");
        starts.setToggleState(clock->starts, juce::dontSendNotification);
        starts.onClick = [this, &starts] { draft_.cv_clock->starts = starts.getToggleState(); };
        return y + row_height + gap;
    }

    // Reads the input as the running audio has it, in volts of its span. Nothing, saying so,
    // unless it has it as the draft does.
    std::optional<std::function<double()>> reader_of(const std::string& input)
    {
        const auto find = [&input](const AudioSettings& settings) {
            const std::vector<engine::CvInput> all = settings.inputs.cv_inputs();
            const auto found = std::ranges::find(all, input, &engine::CvInput::name);
            return found != all.end() ? std::optional(*found) : std::nullopt;
        };
        const auto here = find(draft_);
        const auto there = find(page_.applied_);
        if (!page_.on_read_input || page_.applied_.device != draft_.device || !here || !there
            || here->channel != there->channel || here->span_volts != there->span_volts) {
            say_("Apply the settings first");
            return std::nullopt;
        }
        return [this, channel = here->channel, span = here->span_volts] {
            return page_.on_read_input(channel) * span;
        };
    }

    // Under the input being calibrated: the voltage that the user has plugged in.
    void voltage_row(int y)
    {
        const bool first = input_flow_->step() == CvInputCalibrationFlow::Step::first;
        make<juce::Label>(20, y, 290, juce::String(),
                          first ? "Plug in a low voltage, such as 0 V. It is"
                                : "Plug in a higher one, such as 5 V. It is");
        auto& volts = make<juce::TextEditor>(310, y, 70);
        volts.setTitle("Voltage plugged in");
        make<juce::Label>(380, y, 25, juce::String(), "V");
        auto& next = make<juce::TextButton>(410, y, 80, first ? "Next" : "Finish");
        auto& cancel = make<juce::TextButton>(496, y, 80, "Cancel");
        const auto enter = [this, &volts] {
            const auto typed = number_in(volts);
            if (input_flow_ == nullptr) {
                return;
            }
            if (!typed) {
                say_("Type the voltage that is plugged in");
            } else if (!input_flow_->enter_voltage(*typed)) {
                say_("The input must read more at the higher voltage than at the low one");
            } else {
                say_({});
                if (const auto& found = input_flow_->result()) {
                    draft_.set_cv_input_calibration(calibrating_, *found);
                    if (page_.on_input_calibrated) {
                        page_.on_input_calibrated(calibrating_, *found);
                    }
                    say_("\"" + juce::String(calibrating_) + "\" is calibrated");
                    end_flows();
                }
                rebuild_soon();
            }
        };
        volts.onReturnKey = enter;
        next.onClick = enter;
        cancel.onClick = [this] { stop_calibrating(); };
        focus_soon(volts);
    }

    void timerCallback() override
    {
        show_levels();
        if (test_ == nullptr) {
            return;
        }
        test_->hear(read_(), seconds_now());
        say_test();
        if (const auto passes = test_->result()) {
            draft_.inputs.set_cv_passes(testing_, *passes);
            end_flows();
            rebuild_soon();
        }
    }
    [[nodiscard]] static double seconds_now()
    {
        return juce::Time::getMillisecondCounterHiRes() / 1000.0;
    }
    void say_test()
    {
        const juce::String input = "\"" + juce::String(draft_.inputs.names()[testing_]) + "\"";
        if (const auto left = test_->left()) {
            const bool steady = test_->result() == engine::CvInputPasses::steady_voltages;
            say_(juce::String(std::lround(*left * 100.0)) + " % of the voltage is left at " + input
                 + ": it passes " + (steady ? "steady voltages" : "changes only")
                 + ". Apply to use that");
        } else if (test_->has_come()) {
            say_("It has come. What is left of it is seen in "
                 + juce::String(static_cast<int>(std::ceil(test_->seconds_left(seconds_now()))))
                 + " s");
        } else {
            say_("Plug a steady voltage into " + input + ", such as 5 V");
        }
    }

    // What comes in on the channel of the running audio (UI-152).
    struct Level {
        std::uint32_t channel = 0;
        MeterBar* bar = nullptr;
        MeterModel model{};
    };
    void add_level(std::size_t channel, int y)
    {
        auto& bar = make<MeterBar>(138, y, 72);
        bar.setBounds(138, y + 6, 72, row_height - 12);
        bar.setTitle("In " + juce::String(channel + 1) + " level");
        bar.setTooltip("What comes in now; a click clears the clip light");
        const auto of = static_cast<std::uint32_t>(channel);
        bar.on_clear_clip = [this, of] {
            if (page_.on_clear_clip) {
                page_.on_clear_clip(of);
            }
        };
        levels_.push_back({.channel = of, .bar = &bar});
    }
    void show_levels()
    {
        if (!page_.on_read_level || !isShowing()) {
            return;
        }
        for (Level& level : levels_) {
            const InputLevel now = page_.on_read_level(level.channel);
            level.model.update({.peak_left = now.peak, .peak_right = now.peak},
                               1.0 / levels_per_second);
            MeterModel::View view = level.model.view();
            view.clipped = now.clipped;
            level.bar->show(view);
        }
    }

    // The gear that is cabled to the device (LAT-9 to LAT-11): each with its outputs, its MIDI
    // ports and its inputs. Where they end.
    int outboard_rows(int y)
    {
        auto& header = make<juce::Label>(0, y, 120, juce::String(), "Outboards");
        header.setFont(parts::font(15.0F, parts::Weight::semi_bold));
        auto& add = make<juce::TextButton>(130, y, 120, "+ Outboard");
        add.setTooltip("Gear that Evenflow plays and hears: what it plays is then in time with "
                       "the mix");
        add.onClick = [this] {
            AudioSettings::Outboard made;
            const auto taken = [this](const std::string& name) {
                return std::ranges::count(draft_.outboards, name, &AudioSettings::Outboard::name)
                       > 0;
            };
            for (int n = 1; made.name.empty() || taken(made.name); ++n) {
                made.name = "Outboard " + std::to_string(n);
            }
            draft_.outboards.push_back(std::move(made));
            shows_end_ = true; // where it is
            rebuild_soon();
        };
        y += row_height + gap;
        for (std::size_t n = 0; n < draft_.outboards.size(); ++n) {
            y = outboard_row(n, y);
        }
        return y;
    }
    int outboard_row(std::size_t n, int y)
    {
        const juce::String title = "Outboard " + juce::String(n + 1);
        auto& name = make<juce::TextEditor>(0, y, 200);
        name.setTitle(title + " name");
        name.setText(utf8(draft_.outboards[n].name), false);
        const auto rename = [this, &name, n] {
            const std::string typed = name.getText().trim().toStdString();
            const bool other = std::ranges::any_of(
                draft_.outboards, [&](const AudioSettings::Outboard& each) {
                    return &each != &draft_.outboards[n] && each.name == typed;
                });
            if (typed.empty() || other) {
                say_("Each Outboard needs a name of its own");
            } else {
                draft_.outboards[n].name = typed;
            }
            name.setText(utf8(draft_.outboards[n].name), false);
        };
        name.onReturnKey = rename;
        name.onFocusLost = rename;
        auto& in_time = make<juce::ToggleButton>(220, y, 90, "In time");
        in_time.setTitle(title + " in time");
        in_time.setTooltip("What goes to it leaves earlier by the round trip, while a track takes "
                           "in what it plays. Off for gear that you hear through a mixer of its "
                           "own");
        in_time.setToggleState(draft_.outboards[n].in_time, juce::dontSendNotification);
        in_time.onClick = [this, &in_time, n] {
            draft_.outboards[n].in_time = in_time.getToggleState();
        };
        make<juce::Label>(320, y, 80, juce::String(), "Takes itself");
        auto& own = make<juce::TextEditor>(400, y, 60);
        own.setTitle(title + " time");
        own.setTooltip("What the gear takes beside the round trip, from -20 to 100 ms");
        own.setText(juce::String(draft_.outboards[n].own_ms), false);
        const auto commit = [this, &own, n] {
            const auto typed = number_in(own);
            if (typed && *typed >= AudioSettings::Outboard::min_own_ms
                && *typed <= AudioSettings::Outboard::max_own_ms) {
                draft_.outboards[n].own_ms = *typed;
                say_({});
            } else {
                say_("What an Outboard takes itself is from -20 to 100 ms");
            }
            own.setText(juce::String(draft_.outboards[n].own_ms), false);
        };
        own.onReturnKey = commit;
        own.onFocusLost = commit;
        make<juce::Label>(460, y, 30, juce::String(), "ms");
        auto& remove = make<juce::TextButton>(520, y, 80, "Remove");
        remove.setTitle("Remove " + title);
        remove.onClick = after_the_fields(remove, [this, n] {
            draft_.outboards.erase(draft_.outboards.begin() + static_cast<std::ptrdiff_t>(n));
            rebuild();
        });
        y += row_height + gap;

        using Outboard = AudioSettings::Outboard;
        choice_of(n, 20, y, title + " outputs", "Outputs", &Outboard::outputs,
                  numbered(draft_.outputs));
        std::vector<std::pair<std::string, std::string>> ports;
        for (const std::string& port : draft_.midi_outputs) {
            ports.emplace_back(port, port);
        }
        choice_of(n, 220, y, title + " MIDI", "MIDI", &Outboard::midi_outputs, std::move(ports));
        choice_of(n, 420, y, title + " inputs", "Inputs", &Outboard::inputs,
                  numbered(draft_.inputs));
        return y + row_height + gap * 2;
    }
    [[nodiscard]] static std::vector<std::pair<std::size_t, std::string>>
    numbered(const ChannelLayout& layout)
    {
        std::vector<std::pair<std::size_t, std::string>> all;
        for (std::size_t n = 0; n < layout.count(); ++n) {
            all.emplace_back(n, layout.names()[n]);
        }
        return all;
    }
    // A button that names what the Outboard has of these, with a menu to tick them in. What
    // another has cannot be ticked.
    template <typename Item>
    void choice_of(std::size_t n, int x, int y, const juce::String& title,
                   const juce::String& what, std::vector<Item> AudioSettings::Outboard::*of,
                   std::vector<std::pair<Item, std::string>> items)
    {
        juce::StringArray names;
        for (const auto& [item, name] : items) {
            if (std::ranges::count(draft_.outboards[n].*of, item) > 0) {
                names.add(utf8(name));
            }
        }
        auto& button = make<juce::TextButton>(
            x, y, 190, what + ": " + (names.isEmpty() ? "none" : names.joinIntoString(", ")));
        button.setTitle(title);
        button.setTooltip("Click to choose. One output or input belongs to one Outboard");
        button.onClick = [this, n, of, &button, items = std::move(items)] {
            juce::PopupMenu menu;
            for (const auto& [item, name] : items) {
                const bool here = std::ranges::count(draft_.outboards[n].*of, item) > 0;
                const bool elsewhere =
                    !here
                    && std::ranges::any_of(draft_.outboards,
                                           [&](const AudioSettings::Outboard& each) {
                                               return std::ranges::count(each.*of, item) > 0;
                                           });
                menu.addItem(utf8(name), !elsewhere, here, [this, n, of, picked = item] {
                    if (n < draft_.outboards.size()) {
                        std::vector<Item>& chosen = draft_.outboards[n].*of;
                        if (std::erase(chosen, picked) == 0) {
                            chosen.push_back(picked);
                            std::ranges::sort(chosen);
                        }
                        rebuild_soon();
                    }
                });
            }
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&button));
        };
    }

    void end_flows()
    {
        flow_.reset();
        input_flow_.reset();
        test_.reset();
    }

    // Under the output being calibrated: what it is held at, and where the
    // meter's reading goes.
    void reading_row(int y)
    {
        const bool low = flow_->step() == CvCalibrationFlow::Step::low;
        make<juce::Label>(20, y, 290, juce::String(),
                          "Output held at " + volts_text(flow_->held_volts())
                              + ". The meter reads");
        auto& reading = make<juce::TextEditor>(310, y, 70);
        reading.setTitle("Meter reading");
        make<juce::Label>(380, y, 25, juce::String(), "V");
        auto& next = make<juce::TextButton>(410, y, 80, low ? "Next" : "Finish");
        auto& cancel = make<juce::TextButton>(496, y, 80, "Cancel");
        const auto enter = [this, &reading] {
            const auto volts = number_in(reading);
            if (flow_ == nullptr) {
                return;
            }
            if (!volts) {
                say_("Type the voltage the meter reads");
            } else if (!flow_->enter_reading(*volts)) {
                say_("The meter must read more at the high level than at the low one");
            } else {
                say_(told_of_tables(calibrating_));
                finish_if_done();
                rebuild_soon();
            }
        };
        reading.onReturnKey = enter;
        next.onClick = enter;
        cancel.onClick = [this] { stop_calibrating(); };
        focus_soon(reading);
    }

    static void focus_soon(juce::Component& field)
    {
        juce::MessageManager::callAsync(
            [safe = juce::Component::SafePointer<juce::Component>(&field)] {
                if (safe != nullptr && safe->isShowing()) {
                    safe->grabKeyboardFocus();
                }
            });
    }

    // CV-35: a new calibration changes what the pitch tables were measured through, which is
    // said for as long as it can still be left as it was.
    [[nodiscard]] juce::String told_of_tables(const std::string& output) const
    {
        return draft_.pitch_tables_of(output).empty()
                   ? juce::String()
                   : juce::String("The pitch tables of this output will be wrong afterwards: "
                                  "tune its oscillators again");
    }

    void finish_if_done()
    {
        if (flow_->step() != CvCalibrationFlow::Step::done) {
            return;
        }
        const auto calibration = *flow_->result();
        flow_.reset();
        draft_.set_cv_calibration(calibrating_, calibration);
        if (page_.on_calibrated) {
            page_.on_calibrated(calibrating_, calibration);
        }
        say_("\"" + juce::String(calibrating_) + "\" is calibrated");
    }

    // Whether the running audio has this CV output just as the draft has it.
    [[nodiscard]] bool is_applied(const std::string& output) const
    {
        const auto& running = page_.applied_;
        if (running.device != draft_.device) {
            return false;
        }
        const auto find = [&output](const std::vector<engine::CvOutput>& outputs) {
            const auto found = std::ranges::find(outputs, output, &engine::CvOutput::name);
            return found != outputs.end() ? std::optional(*found) : std::nullopt;
        };
        const auto here = find(draft_.outputs.cv_outputs());
        const auto there = find(running.outputs.cv_outputs());
        return here && there && here->channel == there->channel
               && here->span_volts == there->span_volts;
    }

    static constexpr int levels_per_second = 20;

    AudioSettingsPage& page_;
    AudioSettings& draft_;
    Say say_;
    juce::OwnedArray<juce::Component> owned_;
    std::vector<Level> levels_;
    bool shows_end_ = false; // scrolls there, once it is built again
    std::string calibrating_; // the output of flow_, or the input of input_flow_
    std::unique_ptr<CvCalibrationFlow> flow_;
    std::unique_ptr<CvInputCalibrationFlow> input_flow_;
    std::unique_ptr<CvPassesTest> test_; // of the input channel testing_, which read_ reads
    std::size_t testing_ = 0;
    std::function<double()> read_;
};

AudioSettingsPage::AudioSettingsPage(std::vector<DeviceInfo> devices, const AudioSettings& current,
                                     ApplyHandler on_apply)
    : devices_(std::move(devices)), draft_(current), applied_(current),
      on_apply_(std::move(on_apply))
{
    for (auto* caption : {&device_caption_, &rate_caption_, &buffer_caption_, &latency_caption_}) {
        addAndMakeVisible(*caption);
    }
    addAndMakeVisible(device_);
    addAndMakeVisible(rate_);
    addAndMakeVisible(buffer_);
    jack_note_.setText("Under JACK the server sets the sample rate and buffer size; "
                       "they apply to the ALSA fallback.",
                       juce::dontSendNotification);
    jack_note_.setFont(parts::font(look::smallest_text));
    addAndMakeVisible(jack_note_);
    latency_.setTooltip("How long after its time a sound is heard: the device's latency, and that "
                        "of the plugins, which every track and output waits for");
    addAndMakeVisible(latency_);
    round_trip_.setTooltip("From an output, through a cable, to an input: what is recorded is put "
                           "earlier by the input's part of it");
    round_trip_.setTitle("Round trip time");
    correction_.setTooltip("How much later a sound comes back than the device says, for this rate "
                           "and buffer size: from -100 to 100 ms");
    correction_.setTitle(correction_caption_.getText());
    correction_.onReturnKey = [this] { take_correction(); };
    correction_.onFocusLost = [this] { take_correction(); };
    measure_.setTooltip("Sends a short sound from an output to an input that you join with a cable");
    measure_.onClick = [this] { measure_round_trip(); };
    for (juce::Component* const each : std::initializer_list<juce::Component*>{
             &round_trip_caption_, &round_trip_, &correction_caption_, &correction_,
             &correction_unit_, &measure_}) {
        addAndMakeVisible(*each);
    }
    add_port_names(midi_outputs_caption_, midi_outputs_, &AudioSettings::midi_outputs,
                   "The MIDI output ports, separated by commas; a MIDI Track sends to one by name "
                   "(under JACK only)");
    add_port_names(midi_inputs_caption_, midi_inputs_, &AudioSettings::midi_inputs,
                   "The MIDI input ports, separated by commas; a MIDI Track plays what comes in on "
                   "one of them or all (under JACK only)");
    show_midi_ports();
    addAndMakeVisible(threads_caption_);
    threads_.setTooltip("How many processor cores render the tracks; fewer leave more for other "
                        "programs");
    addAndMakeVisible(threads_);
    show_render_threads();
    addAndMakeVisible(kept_caption_);
    kept_.setTitle("Memory for Keep what was played");
    kept_.setTooltip("What comes in on the armed tracks is remembered for this long, so that Keep "
                     "what was played can make clips of it");
    for (const int minutes : kept_minutes_choices) {
        kept_.addItem(minutes == 0   ? juce::String("Off")
                      : minutes == 1 ? juce::String("1 minute")
                                     : juce::String(minutes) + " minutes",
                      minutes + 1);
    }
    kept_.onChange = [this] {
        show_kept_bytes();
        if (on_kept_minutes) {
            on_kept_minutes(kept_.getSelectedId() - 1);
        }
    };
    addAndMakeVisible(kept_);
    kept_bytes_.setTitle("Memory taken");
    addAndMakeVisible(kept_bytes_);
    addAndMakeVisible(main_output_caption_);
    main_output_.setTooltip("The two outputs Main goes to: the first two, or a stereo pair");
    addAndMakeVisible(main_output_);
    addAndMakeVisible(metronome_output_caption_);
    metronome_output_.setTooltip("Where the metronome's click goes: into Main, or to an output of "
                                 "its own");
    addAndMakeVisible(metronome_output_);
    addAndMakeVisible(cue_output_caption_);
    cue_output_.setTooltip("The two outputs your headphones are on, to hear tracks there before "
                           "the others do: a stereo pair that Main does not go to");
    addAndMakeVisible(cue_output_);

    editor_ = std::make_unique<ChannelEditor>(
        *this, [this](const juce::String& text) { set_note(text); });
    channels_view_.setViewedComponent(editor_.get(), false);
    channels_view_.setScrollBarsShown(true, false);
    addAndMakeVisible(channels_view_);

    apply_.setTooltip("Stops playback, then reopens the audio with these settings");
    apply_.onClick = after_the_fields(apply_, [this] {
        if (const auto problem = draft_.problem()) {
            set_note(juce::String("Cannot apply: ") + *problem);
            return;
        }
        set_note({});
        stop_calibrating();
        on_apply_(draft_);
    });
    reset_.onClick = [this] { reset_to_defaults(); };
    addAndMakeVisible(apply_);
    addAndMakeVisible(reset_);
    note_.setFont(parts::font(look::usual_text));
    note_.setTitle("Note");
    addAndMakeVisible(note_);
    device_.setTitle(device_caption_.getText());
    rate_.setTitle(rate_caption_.getText());
    buffer_.setTitle(buffer_caption_.getText());
    latency_.setTitle(latency_caption_.getText());
    midi_outputs_.setTitle(midi_outputs_caption_.getText());
    midi_inputs_.setTitle(midi_inputs_caption_.getText());
    threads_.setTitle(threads_caption_.getText());
    main_output_.setTitle(main_output_caption_.getText());
    metronome_output_.setTitle(metronome_output_caption_.getText());
    cue_output_.setTitle(cue_output_caption_.getText());

    device_.onChange = [this] {
        const int id = device_.getSelectedId();
        draft_.device = id <= 1 ? std::string() : devices_[static_cast<std::size_t>(id - 2)].name;
        fill_rates_and_buffers();
        // Calibrations are the device's (CV-3).
        stop_calibrating();
        editor_->rebuild();
    };
    rate_.onChange = [this] {
        draft_.sample_rate = std::round(rate_.getText().getDoubleValue() * 1000.0);
    };
    buffer_.onChange = [this] {
        draft_.buffer_frames = static_cast<std::uint32_t>(buffer_.getText().getIntValue());
    };
    threads_.onChange = [this] {
        draft_.render_threads = static_cast<std::size_t>(threads_.getSelectedId() - 1);
    };
    main_output_.onChange = [this] {
        const auto choices = draft_.main_output_choices();
        const int id = main_output_.getSelectedId();
        if (id >= 1 && static_cast<std::size_t>(id) <= choices.size()) {
            const StereoPair& pair = choices[static_cast<std::size_t>(id) - 1];
            draft_.main_output = {static_cast<std::uint32_t>(pair.left),
                                  static_cast<std::uint32_t>(pair.right)};
            // Which outputs can be CV depends on it.
            stop_calibrating();
            editor_->rebuild();
        }
    };
    metronome_output_.onChange = [this] {
        const int id = metronome_output_.getSelectedId();
        draft_.metronome_to_cue = id == to_cue_id;
        draft_.metronome_output = id <= 1 || id == to_cue_id
                                      ? std::nullopt
                                      : std::optional(static_cast<std::size_t>(id - 2));
    };
    cue_output_.onChange = [this] {
        const auto choices = draft_.cue_output_choices();
        const auto chosen = static_cast<std::size_t>(std::max(cue_output_.getSelectedId() - 2, 0));
        draft_.cue_output.reset();
        if (cue_output_.getSelectedId() >= 2 && chosen < choices.size()) {
            draft_.cue_output = {static_cast<std::uint32_t>(choices[chosen].left),
                                 static_cast<std::uint32_t>(choices[chosen].right)};
        }
        show_outputs(); // the metronome may go there
    };
    show_devices();
    setSize(720, 658 + 3 * (row_height + gap));
    startTimerHz(4);
    set_refresh_ms(*this, 250);
}

AudioSettingsPage::~AudioSettingsPage()
{
    channels_view_.setViewedComponent(nullptr, false);
}

void AudioSettingsPage::set_note(const juce::String& note)
{
    note_.setText(note, juce::dontSendNotification);
}

void AudioSettingsPage::timerCallback()
{
    if (isShowing()) {
        show_latency();
    }
}

void AudioSettingsPage::show_latency()
{
    if (!on_ask_latency || !on_ask_round_trip) {
        return;
    }
    const auto trip = on_ask_round_trip();
    round_trip_.setText(trip ? juce::String(round_trip_text(*trip)) : juce::String("No audio"),
                        juce::dontSendNotification);
    correction_.setEnabled(trip.has_value());
    measure_.setEnabled(trip.has_value());
    if (!correction_.hasKeyboardFocus(true)) {
        const double ms = trip && trip->correction ? trip->correction->ms : 0.0;
        correction_.setText(juce::String(ms, 2), juce::dontSendNotification);
    }
    const auto latency = on_ask_latency();
    latency_.setText(latency ? juce::String(latency_text(*latency)) : juce::String("No audio"),
                     juce::dontSendNotification);
}

void AudioSettingsPage::take_correction()
{
    const auto trip = on_ask_round_trip ? on_ask_round_trip() : std::nullopt;
    const juce::String typed = correction_.getText().trim();
    if (!trip || !on_corrected || typed.isEmpty()) {
        return;
    }
    // Only what was changed: the box shows two places of what was measured.
    const double before = trip->correction ? trip->correction->ms : 0.0;
    if (typed != juce::String(before, 2)) {
        const double ms = typed.getDoubleValue();
        const double most = LatencyCorrection::max_ms;
        on_corrected(juce::jlimit(-most, most, ms));
    }
}

void AudioSettingsPage::measure_round_trip()
{
    if (!on_measure_round_trip || !on_corrected) {
        return;
    }
    measuring_ = std::make_unique<RoundTripWindow>(
        "Measure round trip", *getTopLevelComponent(), no_keys_, applied_, on_measure_round_trip(),
        [this](double ms) {
            on_corrected(ms);
            show_latency();
        });
    measuring_->on_closed = [this] { measuring_->page().stop(); };
    measuring_->bring_forward();
}

void AudioSettingsPage::set_applied(const AudioSettings& applied)
{
    applied_ = applied;
}

void AudioSettingsPage::stop_calibrating()
{
    editor_->stop_calibrating();
}

void AudioSettingsPage::show_devices()
{
    device_.clear(juce::dontSendNotification);
    device_.addItem("System default", 1);
    int selected = 1;
    for (std::size_t i = 0; i < devices_.size(); ++i) {
        device_.addItem(devices_[i].name, static_cast<int>(i) + 2);
        if (devices_[i].name == draft_.device) {
            selected = static_cast<int>(i) + 2;
        }
    }
    device_.setSelectedId(selected, juce::dontSendNotification);
    fill_rates_and_buffers();
}

// The lists come from the chosen device; without one (the system default, or
// no device found) they are everything IO-3 allows.
void AudioSettingsPage::fill_rates_and_buffers()
{
    std::vector<double> rates;
    std::vector<std::uint32_t> sizes;
    const auto chosen = std::ranges::find(devices_, draft_.device, &DeviceInfo::name);
    if (chosen != devices_.end() && !chosen->sample_rates.empty()) {
        rates = chosen->sample_rates;
        sizes = chosen->buffer_sizes;
    }
    if (rates.empty()) {
        rates.assign(supported_sample_rates.begin(), supported_sample_rates.end());
    }
    if (sizes.empty()) {
        for (std::uint32_t size = 16; size <= max_buffer_frames; size *= 2) {
            sizes.push_back(size);
        }
    }
    // A saved choice the device no longer offers stays listed, so the page
    // shows what is in use, and Apply reports if it cannot be opened.
    if (std::ranges::find(rates, draft_.sample_rate) == rates.end()
        && is_supported_sample_rate(draft_.sample_rate)) {
        rates.push_back(draft_.sample_rate);
        std::ranges::sort(rates);
    }
    if (std::ranges::find(sizes, draft_.buffer_frames) == sizes.end()
        && is_supported_buffer_size(draft_.buffer_frames)) {
        sizes.push_back(draft_.buffer_frames);
        std::ranges::sort(sizes);
    }

    rate_.clear(juce::dontSendNotification);
    int id = 1;
    for (const double rate : rates) {
        rate_.addItem(juce::String(rate / 1000.0, 1) + " kHz", id);
        if (rate == draft_.sample_rate) {
            rate_.setSelectedId(id, juce::dontSendNotification);
        }
        ++id;
    }
    buffer_.clear(juce::dontSendNotification);
    id = 1;
    for (const auto size : sizes) {
        buffer_.addItem(juce::String(size) + " frames", id);
        if (size == draft_.buffer_frames) {
            buffer_.setSelectedId(id, juce::dontSendNotification);
        }
        ++id;
    }
}

void AudioSettingsPage::add_port_names(juce::Label& caption, juce::TextEditor& field,
                                       std::vector<std::string> AudioSettings::*names,
                                       const juce::String& tooltip)
{
    addAndMakeVisible(caption);
    field.setTooltip(tooltip);
    field.onTextChange = [this, &field, names] {
        auto& ports = draft_.*names;
        ports.clear();
        for (const auto& name : juce::StringArray::fromTokens(field.getText(), ",", "")) {
            if (name.trim().isNotEmpty()) {
                ports.push_back(name.trim().toStdString());
            }
        }
    };
    addAndMakeVisible(field);
}

void AudioSettingsPage::show_midi_ports()
{
    const auto show = [](juce::TextEditor& field, const std::vector<std::string>& ports) {
        juce::StringArray names;
        for (const auto& name : ports) {
            names.add(name);
        }
        field.setText(names.joinIntoString(", "), juce::dontSendNotification);
    };
    show(midi_outputs_, draft_.midi_outputs);
    show(midi_inputs_, draft_.midi_inputs);
}

void AudioSettingsPage::show_outputs()
{
    main_output_.clear(juce::dontSendNotification);
    const auto main = draft_.main_outputs();
    int id = 1;
    for (const StereoPair& pair : draft_.main_output_choices()) {
        main_output_.addItem(utf8(pair.name), id);
        if (pair.left == main.left && pair.right == main.right) {
            main_output_.setSelectedId(id, juce::dontSendNotification);
        }
        ++id;
    }
    // An item's id is its place plus two.
    cue_output_.clear(juce::dontSendNotification);
    cue_output_.addItem("None", 1);
    cue_output_.setSelectedId(1, juce::dontSendNotification);
    const auto cue = draft_.cue_outputs();
    id = 2;
    for (const StereoPair& pair : draft_.cue_output_choices()) {
        cue_output_.addItem(utf8(pair.name), id);
        if (cue && pair.left == cue->left && pair.right == cue->right) {
            cue_output_.setSelectedId(id, juce::dontSendNotification);
        }
        ++id;
    }
    // An item's id is its channel plus two.
    metronome_output_.clear(juce::dontSendNotification);
    metronome_output_.addItem("Into Main", 1);
    if (cue) {
        metronome_output_.addItem("To the cue output", to_cue_id);
    }
    for (std::size_t i = 0; i < draft_.outputs.count(); ++i) {
        if (!draft_.outputs.is_cv(i)) {
            metronome_output_.addItem(utf8(draft_.outputs.names()[i]),
                                      static_cast<int>(i) + 2);
        }
    }
    const std::int32_t click = draft_.metronome_channel();
    metronome_output_.setSelectedId(click == engine::Metronome::cue_output ? to_cue_id
                                    : click < 0                            ? 1
                                                                           : click + 2,
                                    juce::dontSendNotification);
}

// The default, then every lower number (RT-3), and the one in use if a settings
// file asks for more. An item's id is its number of threads plus one.
void AudioSettingsPage::show_render_threads()
{
    const std::size_t standard = engine::default_render_threads();
    threads_.clear(juce::dontSendNotification);
    threads_.addItem("Default (" + juce::String(standard) + ")", 1);
    const auto add = [this](std::size_t threads) {
        threads_.addItem(juce::String(threads), static_cast<int>(threads) + 1);
    };
    for (std::size_t threads = 1; threads < standard; ++threads) {
        add(threads);
    }
    if (draft_.render_threads >= standard) {
        add(draft_.render_threads);
    }
    threads_.setSelectedId(static_cast<int>(draft_.render_threads) + 1,
                           juce::dontSendNotification);
}

void AudioSettingsPage::reset_to_defaults()
{
    // Calibrations are measurements, not choices: they stay (CV-3).
    stop_calibrating();
    AudioSettings defaults;
    defaults.cv_calibrations = draft_.cv_calibrations;
    draft_ = std::move(defaults);
    editor_->rebuild();
    show_devices();
    show_midi_ports();
    show_render_threads();
    set_note({});
}

void AudioSettingsPage::show_kept(int minutes, std::function<std::size_t(int minutes)> bytes)
{
    bytes_kept_ = std::move(bytes);
    kept_.setSelectedId(minutes + 1, juce::dontSendNotification);
    show_kept_bytes();
}

void AudioSettingsPage::show_kept_bytes()
{
    const int minutes = kept_.getSelectedId() - 1;
    const auto megabytes = [this](int many) {
        return juce::String(juce::roundToInt(static_cast<double>(bytes_kept_(many)) / 1e6)) + " MB";
    };
    kept_bytes_.setText(!bytes_kept_ || minutes < 0 ? juce::String()
                        : minutes == 0 ? juce::String("Nothing is remembered")
                                       : megabytes(1) + " a minute, " + megabytes(minutes)
                                             + " in all, for what is armed or one stereo input",
                        juce::dontSendNotification);
}

void AudioSettingsPage::resized()
{
    auto area = getLocalBounds().reduced(12);
    const auto row = [&area](juce::Label& caption, juce::Component& box) {
        auto line = area.removeFromTop(row_height);
        caption.setBounds(line.removeFromLeft(110));
        box.setBounds(line.removeFromLeft(320));
        area.removeFromTop(gap);
    };
    row(device_caption_, device_);
    row(rate_caption_, rate_);
    row(buffer_caption_, buffer_);
    row(latency_caption_, latency_);
    auto trip = area.removeFromTop(row_height);
    round_trip_caption_.setBounds(trip.removeFromLeft(110));
    round_trip_.setBounds(trip);
    area.removeFromTop(gap);
    auto correction = area.removeFromTop(row_height);
    correction_caption_.setBounds(correction.removeFromLeft(110));
    correction_.setBounds(correction.removeFromLeft(70));
    correction_unit_.setBounds(correction.removeFromLeft(40));
    measure_.setBounds(correction.removeFromLeft(210));
    area.removeFromTop(gap);
    row(midi_outputs_caption_, midi_outputs_);
    row(midi_inputs_caption_, midi_inputs_);
    row(threads_caption_, threads_);
    auto kept = area.removeFromTop(row_height);
    kept_caption_.setBounds(kept.removeFromLeft(110));
    kept_.setBounds(kept.removeFromLeft(120));
    kept.removeFromLeft(gap);
    kept_bytes_.setBounds(kept);
    area.removeFromTop(gap);
    auto outputs = area.removeFromTop(row_height);
    main_output_caption_.setBounds(outputs.removeFromLeft(110));
    main_output_.setBounds(outputs.removeFromLeft(220));
    outputs.removeFromLeft(gap * 2);
    metronome_output_caption_.setBounds(outputs.removeFromLeft(90));
    metronome_output_.setBounds(outputs.removeFromLeft(220));
    area.removeFromTop(gap);
    auto cue = area.removeFromTop(row_height);
    cue_output_caption_.setBounds(cue.removeFromLeft(110));
    cue_output_.setBounds(cue.removeFromLeft(220));
    area.removeFromTop(gap);
    jack_note_.setBounds(area.removeFromTop(row_height));
    area.removeFromTop(gap);

    auto bottom = area.removeFromBottom(row_height);
    apply_.setBounds(bottom.removeFromLeft(100));
    bottom.removeFromLeft(gap);
    reset_.setBounds(bottom.removeFromLeft(150));
    bottom.removeFromLeft(gap);
    note_.setBounds(bottom);
    area.removeFromBottom(gap);

    channels_view_.setBounds(area);
}

} // namespace evenflow::app
