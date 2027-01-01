// SPDX-License-Identifier: AGPL-3.0-or-later

#include "export_window.hpp"

#include "juce_text.hpp"
#include "keyboard_focus.hpp"
#include "one_off.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace evenflow::app {
namespace {

using What = ExportChoices::What;
using Range = ExportChoices::Range;
using engine::AudioFileKind;
using State = engine::TimelineExport::State;

constexpr int margin = 14;
constexpr int gap = 8;
constexpr int row_height = 26;
constexpr int caption_width = 104;
constexpr int list_row_height = 26;
constexpr int note_height = 20;

constexpr std::array what_values{What::main, What::all_tracks, What::chosen_tracks};
constexpr std::array range_values{Range::whole, Range::loop, Range::selection};
constexpr std::array kind_values{AudioFileKind::wav, AudioFileKind::aiff, AudioFileKind::flac};
constexpr std::array<std::uint32_t, 6> rate_values{44'100, 48'000,  88'200,
                                                   96'000, 176'400, 192'000};

template <typename Values, typename Value>
int place_of(const Values& values, const Value& value)
{
    return static_cast<int>(std::ranges::find(values, value) - values.begin());
}

juce::String megabytes(std::uint64_t bytes)
{
    return juce::String(static_cast<double>(bytes) / 1e6, 1) + " MB";
}

juce::String kilohertz(std::uint32_t rate)
{
    return juce::String(static_cast<double>(rate) / 1000.0) + " kHz";
}

juce::String minutes(double seconds)
{
    const auto whole = static_cast<int>(std::ceil(seconds));
    return juce::String(whole / 60) + ":" + juce::String(whole % 60).paddedLeft('0', 2);
}

juce::String files_of(std::size_t count)
{
    return count == 1 ? juce::String("1 file") : juce::String(count) + " files";
}

} // namespace

ExportPage::Row::Row()
{
    for (juce::Component* const child :
         std::initializer_list<juce::Component*>{&chosen, &name, &size, &note}) {
        keep_focus_away(*child);
        addChildComponent(*child);
    }
    size.setJustificationType(juce::Justification::centredRight);
    note.setJustificationType(juce::Justification::centredRight);
    note.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    keep_focus_away(*this);
}

void ExportPage::Row::resized()
{
    auto area = getLocalBounds().reduced(6, 0);
    note.setBounds(area.removeFromRight(150));
    size.setBounds(area.removeFromRight(90));
    if (chosen.isVisible()) {
        chosen.setBounds(area);
    }
    name.setBounds(area);
}

ExportPage::ExportPage(ExportModel& model) : model_(model)
{
    const std::array names{"What", "Range", "Files", "Sound", "Tail", "Groups", "Folder", "Hardware"};
    for (std::size_t n = 0; n < captions_.size(); ++n) {
        captions_[n].setText(names[n], juce::dontSendNotification);
        captions_[n].setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    }
    const auto group = [this](std::array<juce::TextButton, 3>& buttons,
                              const std::array<const char*, 3>& texts, auto pick) {
        for (std::size_t n = 0; n < buttons.size(); ++n) {
            buttons[n].setButtonText(texts[n]);
            buttons[n].setConnectedEdges((n > 0 ? juce::Button::ConnectedOnLeft : 0)
                                         | (n + 1 < buttons.size() ? juce::Button::ConnectedOnRight
                                                                   : 0));
            buttons[n].onClick = [this, pick, n] {
                change([&](ExportChoices& choices) { pick(choices, n); });
            };
        }
    };
    group(what_, {"Main", "All tracks", "Chosen tracks"},
          [](ExportChoices& choices, std::size_t n) { choices.what = what_values[n]; });
    group(range_, {"Whole Timeline", "Loop range", "Selection"},
          [](ExportChoices& choices, std::size_t n) { choices.range = range_values[n]; });
    format_.setTitle("File format");
    format_.on_choice = [this] {
        change([this](ExportChoices& choices) {
            choices.kind = kind_values.at(static_cast<std::size_t>(format_.getSelectedId() - 1));
        });
    };
    bits_.setTitle("Bits");
    bits_.on_choice = [this] {
        change([this](ExportChoices& choices) {
            choices.bits = std::array{16, 24, 32}.at(
                static_cast<std::size_t>(bits_.getSelectedId() - 1));
        });
    };
    rate_.setTitle("Sample rate");
    rate_.on_choice = [this] {
        change([this](ExportChoices& choices) {
            const std::uint32_t rate =
                rate_values.at(static_cast<std::size_t>(rate_.getSelectedId() - 1));
            choices.sample_rate = rate == model_.device_rate() ? 0 : rate;
        });
    };
    dither_.setTooltip("Adds noise of one step, which hides how coarse the steps are");
    dither_.onClick = [this] {
        change([this](ExportChoices& choices) { choices.dither = dither_.getToggleState(); });
    };
    tail_.setTooltip("Goes on until what still sounds has died away");
    tail_.onClick = [this] {
        change([this](ExportChoices& choices) { choices.tail = tail_.getToggleState(); });
    };
    as_loop_.setTooltip("As long as the range, with what still sounds at its end in its beginning");
    as_loop_.onClick = [this] {
        change([this](ExportChoices& choices) { choices.as_loop = as_loop_.getToggleState(); });
    };
    at_places_.setTooltip("Files of their own for each stretch from one place to the next");
    at_places_.onClick = [this] {
        change([this](ExportChoices& choices) { choices.at_places = at_places_.getToggleState(); });
    };
    in_real_time_.setTooltip("Plays it once on the device, so that the sound of hardware is in it");
    in_real_time_.onClick = [this] {
        change([this](ExportChoices& choices) {
            choices.in_real_time = in_real_time_.getToggleState();
        });
    };
    tail_seconds_.setTitle("Seconds of tail at most");
    tail_seconds_.setInputRestrictions(3, "0123456789");
    tail_seconds_.setSelectAllWhenFocused(true);
    tail_seconds_.onReturnKey = [this] { giveAwayKeyboardFocus(); };
    tail_seconds_.onFocusLost = [this] {
        change([this](ExportChoices& choices) {
            if (const int seconds = tail_seconds_.getText().getIntValue(); seconds > 0) {
                (model_.in_real_time() ? choices.live_tail_seconds : choices.tail_seconds) =
                    seconds;
            }
        });
    };
    tail_note_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    inside_groups_.onClick = [this] {
        change([this](ExportChoices& choices) {
            choices.inside_groups = inside_groups_.getToggleState();
        });
    };
    folder_.setTitle("Folder chosen");
    folder_.setMinimumHorizontalScale(1.0F);
    folder_.setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
    choose_folder_.setTitle("Choose the folder");
    choose_folder_.onClick = [this] { choose_folder(); };

    summary_.setTitle("Files to come");
    summary_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    percent_.setTitle("Done");
    percent_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    percent_.setJustificationType(juce::Justification::centredRight);
    progress_note_.setTitle("Progress");
    progress_note_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    progress_note_.setJustificationType(juce::Justification::topLeft);
    list_.setViewedComponent(&rows_, false);
    list_.setScrollBarsShown(true, false);
    notes_.setTitle("Notes");
    notes_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    notes_.setJustificationType(juce::Justification::topLeft);
    notes_.setMinimumHorizontalScale(1.0F);

    cancel_.onClick = [this] {
        if (model_.running()) {
            model_.cancel();
        } else {
            close();
        }
    };
    export_.onClick = [this] { ask_and_start(); };
    open_folder_.onClick = [this] {
        if (const auto& result = model_.result()) {
            juce::File(utf8(engine::utf8(result->folder))).startAsProcess();
        }
    };
    again_.onClick = [this] { start(); };
    close_.onClick = [this] { close(); };

    const auto add = [this](juce::Component& child) {
        keep_focus_away(child);
        addChildComponent(child);
    };
    for (juce::Label& caption : captions_) {
        add(caption);
    }
    for (std::array<juce::TextButton, 3>* const buttons : {&what_, &range_}) {
        for (juce::TextButton& button : *buttons) {
            add(button);
        }
    }
    for (juce::Component* const child : std::initializer_list<juce::Component*>{
             &format_, &bits_, &rate_, &dither_, &tail_, &as_loop_, &tail_note_, &inside_groups_,
             &folder_, &choose_folder_, &summary_, &percent_, &progress_note_, &list_, &notes_,
             &at_places_, &in_real_time_, &cancel_, &export_, &open_folder_, &again_, &close_}) {
        add(*child);
    }
    addChildComponent(tail_seconds_);
    setSize(520, 620);
    refresh();
    startTimer(200);
    set_refresh_ms(*this, 200);
}

ExportPage::~ExportPage() = default;

ExportPage::Stage ExportPage::stage() const
{
    return model_.running() ? Stage::running
           : model_.result() ? Stage::ended
                             : Stage::choices;
}

void ExportPage::begin()
{
    refresh();
}

bool ExportPage::may_close()
{
    if (!model_.running()) {
        return true;
    }
    model_.cancel();
    return false;
}

template <typename Change> void ExportPage::change(Change&& make)
{
    ExportChoices choices = model_.choices();
    make(choices);
    model_.choose(std::move(choices));
    refresh();
}

void ExportPage::timerCallback()
{
    if (!isShowing() && !model_.running()) {
        return;
    }
    if (model_.poll()) {
        if (auto* const window = getTopLevelComponent(); window->isCurrentlyModal()) {
            window->exitModalState(0);
        }
        // Cancelled, the choices come back, to be changed.
        if (const auto& result = model_.result(); result && result->state == State::cancelled) {
            model_.forget_result();
        }
    }
    refresh();
}

void ExportPage::refresh()
{
    const Stage now = stage();
    const bool choosing = now == Stage::choices;
    const bool offers = choosing && model_.offers_real_time();
    for (juce::Label& caption : captions_) {
        caption.setVisible(choosing);
    }
    captions_.back().setVisible(offers);
    in_real_time_.setVisible(offers);
    at_places_.setVisible(choosing && model_.offers_places());
    for (std::array<juce::TextButton, 3>* const buttons : {&what_, &range_}) {
        for (juce::TextButton& button : *buttons) {
            button.setVisible(choosing);
        }
    }
    for (juce::Component* const child : std::initializer_list<juce::Component*>{
             &format_, &bits_, &rate_, &dither_, &tail_, &as_loop_, &tail_seconds_, &tail_note_,
             &inside_groups_, &folder_, &choose_folder_, &export_}) {
        child->setVisible(choosing);
    }
    percent_.setVisible(now == Stage::running);
    progress_note_.setVisible(now == Stage::running);
    cancel_.setVisible(now != Stage::ended);
    open_folder_.setVisible(now == Stage::ended && model_.result()->state == State::done);
    again_.setVisible(now == Stage::ended && !model_.result()->spoilt.empty());
    close_.setVisible(now == Stage::ended);
    summary_.setVisible(true);
    list_.setVisible(true);
    bar_.reset();
    switch (now) {
    case Stage::choices:
        refresh_choices();
        break;
    case Stage::running:
        refresh_progress();
        break;
    case Stage::ended:
        refresh_result();
        break;
    }
    resized();
    repaint();
}

void ExportPage::refresh_choices()
{
    const ExportChoices& choices = model_.choices();
    for (std::size_t n = 0; n < what_.size(); ++n) {
        what_[n].setToggleState(choices.what == what_values[n], juce::dontSendNotification);
        range_[n].setToggleState(choices.range == range_values[n], juce::dontSendNotification);
    }
    (void)format_.offer({"WAV", "AIFF", "FLAC"}, place_of(kind_values, choices.kind) + 1);
    (void)bits_.offer({"16 bits", "24 bits", "32-bit float"},
                      choices.bits == 16 ? 1 : choices.bits == 24 ? 2 : 3,
                      choices.kind == AudioFileKind::flac ? std::vector{3} : std::vector<int>{});
    juce::StringArray rates;
    for (const std::uint32_t rate : rate_values) {
        rates.add(kilohertz(rate) + (rate == model_.device_rate() ? " (device)" : ""));
    }
    const bool live = model_.in_real_time();
    (void)rate_.offer(rates, place_of(rate_values, model_.sample_rate()) + 1);
    rate_.setEnabled(!live); // it is the device's
    at_places_.setToggleState(choices.at_places, juce::dontSendNotification);
    in_real_time_.setToggleState(live, juce::dontSendNotification);
    tail_note_.setText(live ? "s, all of it, since gear is never quite silent"
                            : "s at most, until it is below -90 dBFS",
                       juce::dontSendNotification);
    dither_.setToggleState(choices.dither && choices.bits != 32, juce::dontSendNotification);
    dither_.setEnabled(choices.bits != 32);
    tail_.setToggleState(choices.tail && !choices.as_loop, juce::dontSendNotification);
    tail_.setEnabled(!choices.as_loop);
    as_loop_.setToggleState(choices.as_loop, juce::dontSendNotification);
    tail_seconds_.setEnabled(choices.tail && !choices.as_loop);
    if (!tail_seconds_.hasKeyboardFocus(true)) {
        tail_seconds_.setText(juce::String(live ? choices.live_tail_seconds : choices.tail_seconds),
                              false);
    }
    inside_groups_.setToggleState(choices.inside_groups, juce::dontSendNotification);
    inside_groups_.setEnabled(choices.what == What::all_tracks);
    folder_.setText(utf8(engine::utf8(choices.folder)), juce::dontSendNotification);

    const auto files = model_.files();
    std::uint64_t bytes = 0;
    for (const auto& file : files) {
        bytes += file.bytes;
    }
    const juce::String most = choices.kind == AudioFileKind::flac ? " at most" : "";
    const juce::String refusal = utf8(model_.refusal());
    summary_.setText(model_.range() ? files_of(files.size()) + ", " + minutes(model_.seconds())
                                          + (files.size() == 1     ? ", "
                                             : choices.at_places && model_.offers_places() ? " in all, "
                                                                 : " each, ")
                                          + megabytes(bytes) + most
                                    : refusal,
                     juce::dontSendNotification);
    const auto fill = [](Row& row, const ExportModel::File& file) {
        row.size.setText(megabytes(file.bytes), juce::dontSendNotification);
        row.note.setText(file.replaces ? "is replaced" : "", juce::dontSendNotification);
    };
    if (choices.what == What::chosen_tracks) {
        const auto tracks = model_.tracks();
        show_rows(tracks.size());
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            Row& row = *row_[n];
            row.chosen.setVisible(true);
            row.name.setVisible(false);
            row.chosen.setButtonText(utf8(tracks[n].name));
            row.chosen.setToggleState(tracks[n].chosen, juce::dontSendNotification);
            row.chosen.onClick = [this, &row, id = tracks[n].id] {
                model_.choose(id, row.chosen.getToggleState());
                refresh();
            };
            row.size.setText("", juce::dontSendNotification);
            row.note.setText("", juce::dontSendNotification);
            const auto file = std::ranges::find(files, std::optional(tracks[n].id),
                                                &ExportModel::File::track);
            if (file != files.end()) {
                fill(row, *file);
            }
        }
    } else {
        show_rows(files.size());
        for (std::size_t n = 0; n < files.size(); ++n) {
            row_[n]->chosen.setVisible(false);
            row_[n]->name.setVisible(true);
            row_[n]->name.setText(utf8(files[n].name), juce::dontSendNotification);
            fill(*row_[n], files[n]);
        }
    }
    juce::StringArray notes;
    if (model_.range() && refusal.isNotEmpty()) {
        notes.add(refusal);
    }
    for (const std::string& warning : model_.warnings()) {
        notes.add(utf8(warning));
    }
    show_notes(notes);
    export_.setEnabled(refusal.isEmpty());
}

void ExportPage::refresh_progress()
{
    const ExportModel::Progress progress = model_.progress();
    summary_.setText(progress.loading ? juce::String("The plugins load")
                     : progress.in_real_time
                         ? files_of(row_.size()) + (row_.size() == 1 ? " is" : " are") + " recorded"
                         : files_of(row_.size()) + " are rendered",
                     juce::dontSendNotification);
    percent_.setText(juce::String(static_cast<int>(progress.done * 100.0)) + " %",
                     juce::dontSendNotification);
    bar_ = progress.done;
    juce::String note;
    if (progress.in_real_time) {
        if (progress.seconds_left > 0.0) {
            note = "About " + minutes(progress.seconds_left) + " is left.\n";
        }
        note += "It is played once and can be heard. ";
    } else if (progress.speed > 0.0) {
        note = juce::String(progress.speed, progress.speed < 10.0 ? 1 : 0)
               + " times as fast as it plays. About "
               + juce::String(static_cast<int>(std::ceil(progress.seconds_left)))
               + " s are left.\n";
    }
    progress_note_.setText(note
                               + (progress.in_real_time
                                      ? "The Project cannot be edited until it ends."
                                      : "Nothing is heard, and the Project cannot be edited, "
                                        "until it ends.")
                               + "\nCancelling leaves no files behind.",
                           juce::dontSendNotification);
    show_notes({});
}

void ExportPage::refresh_result()
{
    const ExportModel::Result& result = *model_.result();
    juce::StringArray notes;
    if (result.state == State::done) {
        summary_.setText(files_of(result.files.size())
                             + (result.files.size() == 1 ? " is written" : " are written"),
                         juce::dontSendNotification);
        show_rows(result.files.size());
        for (std::size_t n = 0; n < result.files.size(); ++n) {
            const auto& file = result.files[n];
            Row& row = *row_[n];
            row.chosen.setVisible(false);
            row.name.setVisible(true);
            row.name.setText(utf8(file.name), juce::dontSendNotification);
            row.size.setText(megabytes(file.bytes), juce::dontSendNotification);
            row.note.setText(file.clipped > 0
                                 ? juce::String(file.clipped) + " samples clipped"
                                 : juce::String(),
                             juce::dontSendNotification);
            if (file.clipped > 0) {
                notes.add(utf8(file.name) + " clips, by up to "
                          + juce::String(std::max(0.1, file.over_db), 1) + " dB.");
            }
        }
        if (!notes.isEmpty()) {
            notes.add("32-bit float keeps what is over 0 dBFS.");
        }
        for (const std::string& spoilt : result.spoilt) {
            notes.add(utf8(spoilt));
        }
    } else {
        summary_.setText("The export failed. No files are written.", juce::dontSendNotification);
        show_rows(0);
        notes.add(utf8(result.failure));
    }
    show_notes(notes);
}

void ExportPage::show_rows(std::size_t count)
{
    while (row_.size() > count) {
        row_.pop_back();
    }
    while (row_.size() < count) {
        row_.push_back(std::make_unique<Row>());
        row_.back()->size.setVisible(true);
        row_.back()->note.setVisible(true);
        rows_.addAndMakeVisible(*row_.back());
    }
}

void ExportPage::show_notes(const juce::StringArray& notes)
{
    notes_.setVisible(!notes.isEmpty());
    notes_.setText(notes.joinIntoString("\n"), juce::dontSendNotification);
}

void ExportPage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    auto buttons = area.removeFromBottom(30);
    const auto from_right = [&buttons](juce::Component& button) {
        if (button.isVisible()) {
            button.setBounds(buttons.removeFromRight(100));
            buttons.removeFromRight(gap);
        }
    };
    from_right(export_);
    from_right(close_);
    from_right(again_);
    from_right(cancel_);
    from_right(open_folder_);
    area.removeFromBottom(gap);

    if (stage() == Stage::choices) {
        std::size_t next = 0;
        const auto row = [&] {
            auto line = area.removeFromTop(row_height);
            area.removeFromTop(gap);
            captions_[next++].setBounds(line.removeFromLeft(caption_width));
            return line;
        };
        const auto place = [](juce::Rectangle<int>& line, juce::Component& part, int width,
                              int space = gap) {
            part.setBounds(line.removeFromLeft(width));
            line.removeFromLeft(space);
        };
        for (std::array<juce::TextButton, 3>* const three : {&what_, &range_}) {
            auto line = row();
            for (juce::TextButton& button : *three) {
                place(line, button, 118, 0);
            }
        }
        auto files = row();
        place(files, format_, 90);
        place(files, bits_, 118);
        place(files, rate_, 150);
        auto sound = row();
        place(sound, dither_, 110);
        place(sound, tail_, 100);
        place(sound, as_loop_, 130);
        auto tail = row();
        place(tail, tail_seconds_, 48);
        tail_note_.setBounds(tail);
        auto apart = row();
        place(apart, inside_groups_, 190);
        at_places_.setBounds(apart.removeFromLeft(200));
        auto folder = row();
        choose_folder_.setBounds(folder.removeFromRight(90));
        folder.removeFromRight(gap);
        folder_.setBounds(folder);
        if (in_real_time_.isVisible()) {
            in_real_time_.setBounds(row());
        }
    }
    auto head = area.removeFromTop(row_height);
    percent_.setBounds(head.removeFromRight(70));
    summary_.setBounds(head);
    if (stage() == Stage::running) {
        area.removeFromTop(4);
        bar_area_ = area.removeFromTop(14);
        area.removeFromTop(gap);
        progress_note_.setBounds(area.removeFromTop(64));
    }
    if (notes_.isVisible()) {
        const int lines = juce::StringArray::fromLines(notes_.getText()).size();
        notes_.setBounds(area.removeFromBottom(
            std::min(area.getHeight() / 2, lines * note_height + gap)));
        area.removeFromBottom(gap);
    }
    list_.setBounds(area);
    rows_.setSize(list_.getMaximumVisibleWidth(),
                  static_cast<int>(row_.size()) * list_row_height);
    for (std::size_t n = 0; n < row_.size(); ++n) {
        row_[n]->setBounds(0, static_cast<int>(n) * list_row_height, rows_.getWidth(),
                           list_row_height);
        row_[n]->resized(); // what is visible in it may have changed
    }
}

void ExportPage::paint(juce::Graphics& g)
{
    g.fillAll(findColour(juce::ResizableWindow::backgroundColourId));
    g.setColour(parts::to_juce(look::well));
    g.fillRect(list_.getBounds());
    if (bar_) {
        const auto area = bar_area_.toFloat();
        g.fillRect(area);
        g.setColour(parts::to_juce(look::ink));
        g.fillRect(area.withWidth(area.getWidth() * static_cast<float>(*bar_)));
        g.setColour(parts::to_juce(look::edge));
        g.drawRect(area, 1.0F);
    }
}

void ExportPage::choose_folder()
{
    const auto& now = model_.choices().folder;
    chooser_ = std::make_unique<juce::FileChooser>(
        "Choose the folder for the files",
        now.empty() ? juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                    : juce::File(utf8(engine::utf8(now))));
    chooser_->launchAsync(juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [this](const juce::FileChooser& chooser) {
                              if (const juce::File file = chooser.getResult();
                                  file != juce::File{}) {
                                  change([&file](ExportChoices& choices) {
                                      choices.folder = path_of(file);
                                  });
                              }
                          });
}

void ExportPage::ask_and_start()
{
    const auto files = model_.files();
    const auto replaced = std::ranges::count(files, true, &ExportModel::File::replaces);
    if (replaced == 0) {
        start();
        return;
    }
    const auto options =
        juce::MessageBoxOptions()
            .withIconType(juce::MessageBoxIconType::QuestionIcon)
            .withTitle("Replace files?")
            .withMessage(replaced == 1 ? juce::String("One file is there already.")
                                       : juce::String(replaced) + " files are there already.")
            .withButton("Replace", 1)
            .withButton("Cancel", 0)
            .withAssociatedComponent(this);
    juce::AlertWindow::showAsync(options, [page = juce::Component::SafePointer(this)](int choice) {
        if (choice == 1 && page != nullptr) {
            page->start();
        }
    });
}

void ExportPage::start()
{
    if (const std::string why = model_.start(); !why.empty()) {
        show_notes({utf8(why)});
        resized();
        return;
    }
    // The other windows take nothing until it has ended.
    getTopLevelComponent()->enterModalState(true);
    refresh();
}

void ExportPage::close()
{
    if (auto* const window = findParentComponentOfClass<juce::DocumentWindow>()) {
        window->closeButtonPressed();
    }
}

} // namespace evenflow::app
