// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_modulation.hpp>
#include <evenflow/app/look.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the main window knows of the Sources, for the tags and the Map buttons in it and in
// the windows of plugins: they ask it, so that no view between has to pass it on.
class SourceGuide {
public:
    struct Waiting {
        look::Source kind = look::Source::note;
        std::string tag;
        bool controllers = false; // no Source, but controllers are being mapped (MAP-3)
    };

    SourceGuide() { current_ = this; }
    virtual ~SourceGuide()
    {
        if (current_ == this) {
            current_ = nullptr;
        }
    }
    // The one there is; null without a window.
    [[nodiscard]] static SourceGuide* current() noexcept { return current_; }
    SourceGuide(const SourceGuide&) = delete;
    SourceGuide& operator=(const SourceGuide&) = delete;
    SourceGuide(SourceGuide&&) = delete;
    SourceGuide& operator=(SourceGuide&&) = delete;

    // The Source that waits for what it is to move; none when no mapping is being made.
    [[nodiscard]] virtual std::optional<Waiting> waiting_source() const = 0;
    // What controllers move it, short, and where the one stands that waits to be picked up, as
    // the control counts (MAP-8); empty and none without any.
    [[nodiscard]] virtual std::string
    controllers_of(const engine::ModulationDestination& destination) const = 0;
    [[nodiscard]] virtual std::optional<double>
    waits_at(const engine::ModulationDestination& destination) const = 0;
    // Lists what moves a control, at its tag; each leads to its Source.
    virtual void list_sources(juce::Component& at, const ControlModulation& modulation) = 0;
    // Whether this part of the window shows a jack in Patch view (UI-94).
    [[nodiscard]] virtual bool shows_jacks(const juce::Component& part) const = 0;
    // Gives a control that a hand has taken over back to its Range (MOD-25).
    virtual void release(const engine::ModulationDestination& destination) = 0;
    // Opens the Lane of a control in the Timeline (AUT-11, UI-127).
    virtual void show_lane(const engine::ModulationDestination& destination) = 0;
    // Adds what the menu of every control has: *Show Automation* (AUT-11), and *Show in
    // Perform*, ticked while it is shown there (PRJ-43); nothing, for one that cannot be.
    virtual void add_control_items(juce::PopupMenu& menu,
                                   const engine::ModulationDestination& destination) = 0;

private:
    static inline SourceGuide* current_ = nullptr;
};

// The tag of a Source on a field of its colour, before its name.
class TagChip final : public juce::Component {
public:
    TagChip();
    void show(look::Source kind, const juce::String& tag);
    void paint(juce::Graphics& g) override;
    static void paint(juce::Graphics& g, juce::Rectangle<float> area, look::Source kind,
                      const juce::String& tag);

private:
    look::Source kind_ = look::Source::note;
    juce::String tag_;
};

// The tag of the first Source that moves a control, in its colour, and how many more there
// are (UI-92). A click lists them all. Before it a bent line says that the control has
// automation, faint while that does not set it; a click there opens the Lane (UI-127). While a hand holds the control it is the button that
// releases it instead (MOD-25), unless something else beside it is. In Patch view it keeps
// the room for the jack, which the PatchView paints over it, whether anything moves the
// control or not.
class SourceTag final : public juce::Button {
public:
    static constexpr int jack_width = 26;
    static constexpr int sign_width = 16; // of the bent line

    SourceTag();
    ~SourceTag() override;
    // Every one there is.
    [[nodiscard]] static const std::vector<SourceTag*>& all() noexcept { return all_; }

    [[nodiscard]] const ControlModulation& modulation() const noexcept { return modulation_; }
    [[nodiscard]] bool is_jack() const { return jack_ && !held(); }
    [[nodiscard]] bool held() const { return releases_ && modulation_.held; }

    // Where there is no room for the word, it keeps the tag, on a light field.
    void set_small(bool small) { small_ = small; }
    void set_releases(bool releases) { releases_ = releases; }

    // Hidden when nothing moves the control and it has no automation, but for a jack. True when the room it wants has changed.
    bool show(const ControlModulation& modulation);
    // Only a picture of one, for the sheet of parts.
    void show(look::Source kind, const juce::String& tag, int more);
    [[nodiscard]] int wanted_width() const;

    void paintButton(juce::Graphics& g, bool over, bool down) override;
    void clicked() override;

private:
    [[nodiscard]] juce::String more_text() const;
    [[nodiscard]] juce::String release_text() const { return small_ ? tag_ : "Release"; }

    ControlModulation modulation_;
    look::Source kind_ = look::Source::note;
    juce::String tag_;
    int more_ = 0;
    bool small_ = false;
    bool releases_ = true;
    bool jack_ = false;
    static inline std::vector<SourceTag*> all_;
};

// Lies over a control that the waiting Source can move: a frame in the Source's colour, with
// a plus and its tag at the right end (UI-93). A click maps it. While controllers are mapped
// it is a plain frame, thicker with what moves the control already (UI-158).
class MapButton final : public juce::Button {
public:
    static constexpr int sign_height = 18;

    explicit MapButton(const juce::String& title = "Map here");

    // Shows it for the Source that waits, if `can` be moved by it. `voices` is what it would
    // get of a Source with a value for each voice (VOX-5): "Per voice", "Mono", or nothing.
    void offer(bool can, const std::string& voices = {});
    void offer(const std::optional<SourceGuide::Waiting>& source, const std::string& voices = {});
    // Of what it is, before offer(): for what moves it.
    void set_destination(const std::optional<engine::ModulationDestination>& destination)
    {
        destination_ = destination;
    }
    // While controllers are mapped, with what moves this already.
    void offer_controllers(bool on, const std::string& moved_by);
    // Only the frame and the plus, where there is no room for the tag.
    void set_small(bool small) { small_ = small; }
    [[nodiscard]] int sign_width() const;

    void paintButton(juce::Graphics& g, bool over, bool down) override;

private:
    void show_sign(const juce::String& sign);

    std::optional<engine::ModulationDestination> destination_;
    look::Source kind_ = look::Source::note;
    bool controllers_ = false;
    bool small_ = false;
};

} // namespace evenflow::app
