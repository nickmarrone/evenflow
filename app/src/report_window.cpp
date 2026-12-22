// SPDX-License-Identifier: AGPL-3.0-or-later

#include "report_window.hpp"

#include "keyboard_focus.hpp"

#include <evenflow/app/crash_report.hpp>

#include <utility>

namespace evenflow::app {

namespace {

constexpr int margin = 12;
constexpr int gap = 8;
constexpr int row_height = 28;
constexpr int heading_height = 48;
constexpr int caption_height = 22;
constexpr int answer_height = 84;

} // namespace

ReportPage::ReportPage(const juce::String& heading, std::string report)
    : report_(std::move(report))
{
    heading_.setText(heading, juce::dontSendNotification);
    heading_.setTitle("About the report");
    heading_.setMinimumHorizontalScale(1.0f);
    text_.setMultiLine(true, false);
    text_.setReadOnly(true);
    text_.setTitle("Report");
    text_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 13.0f,
                                    juce::Font::plain));
    doing_.setTitle("What were you doing?");
    broken_.setTitle("What is broken?");
    for (juce::TextEditor* const answer : {&doing_, &broken_}) {
        answer->setMultiLine(true, true);
        answer->setReturnKeyStartsNewLine(true);
        addAndMakeVisible(*answer);
    }
    problem_.setTitle("Note");
    problem_.setColour(juce::Label::textColourId, juce::Colours::orange);
    names_.onClick = [this] { show_report(); };
    save_.onClick = [this] { choose_file(); };
    close_.onClick = [this] { close(); };
    for (juce::Component* const child :
         std::initializer_list<juce::Component*>{&heading_, &doing_caption_, &broken_caption_,
                                                 &text_, &names_, &problem_, &save_, &close_}) {
        keep_focus_away(*child);
        addAndMakeVisible(*child);
    }
    show_report();
    setSize(720, 660);
}

void ReportPage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    heading_.setBounds(area.removeFromTop(heading_height));
    auto answers = area.removeFromTop(caption_height + answer_height);
    area.removeFromTop(gap);
    auto left = answers.removeFromLeft((answers.getWidth() - gap) / 2);
    answers.removeFromLeft(gap);
    doing_caption_.setBounds(left.removeFromTop(caption_height));
    doing_.setBounds(left);
    broken_caption_.setBounds(answers.removeFromTop(caption_height));
    broken_.setBounds(answers);
    auto buttons = area.removeFromBottom(row_height);
    close_.setBounds(buttons.removeFromRight(100));
    buttons.removeFromRight(gap);
    save_.setBounds(buttons.removeFromRight(140));
    problem_.setBounds(buttons);
    area.removeFromBottom(gap);
    names_.setBounds(area.removeFromBottom(row_height));
    area.removeFromBottom(gap);
    text_.setBounds(area);
}

void ReportPage::show_report()
{
    shown_ = report_text(report_, names_.getToggleState());
    text_.setText(juce::String::fromUTF8(shown_.c_str()), false);
}

void ReportPage::choose_file()
{
    chooser_ = std::make_unique<juce::FileChooser>(
        "Save the report",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory)
            .getChildFile("Evenflow report.txt"),
        "*.txt");
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this](const juce::FileChooser& chooser) {
                              if (const juce::File file = chooser.getResult();
                                  file != juce::File{}) {
                                  save(file);
                              }
                          });
}

// What the window shows, and nothing else.
void ReportPage::save(const juce::File& file)
{
    const std::string whole = with_answers(doing_.getText().toStdString(),
                                           broken_.getText().toStdString(), shown_);
    if (!file.replaceWithData(whole.data(), whole.size())) {
        problem_.setText("The report could not be saved there.", juce::dontSendNotification);
        return;
    }
    close();
}

void ReportPage::close()
{
    if (auto* const window = findParentComponentOfClass<juce::DocumentWindow>()) {
        window->closeButtonPressed();
    }
}

} // namespace evenflow::app
