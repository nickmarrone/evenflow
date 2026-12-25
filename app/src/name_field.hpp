// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "parts.hpp"
#include "track_text.hpp"
#include "typing.hpp"

#include <evenflow/app/look.hpp>

#include <functional>
#include <string>
#include <utility>

namespace evenflow::app {

// The name of a row or a channel of a CV module, or its number while it has none. A double-click
// names it.
class NameField final : public TypingLabel {
public:
    NameField(const juce::String& title, std::function<void(const std::string&)> named)
    {
        setTitle(title);
        setTooltip("Double-click to name it");
        setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        setMinimumHorizontalScale(0.8F);
        setBorderSize({});
        setEditable(false, true, false);
        onTextChange = [this, named = std::move(named)] {
            const std::string text = getText().trim().toStdString();
            named(text == number_.toStdString() ? std::string() : text);
        };
    }
    void show(const std::string& name, const juce::String& number)
    {
        number_ = number;
        if (!isBeingEdited()) {
            setText(name.empty() ? number : utf8(name), juce::dontSendNotification);
        }
    }

private:
    juce::String number_;
};

} // namespace evenflow::app
