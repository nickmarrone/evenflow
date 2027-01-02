// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The limits of the settings of what describes them (settings.hpp): whoever sets
// one and whoever reads one from a document refuse the same values in the same
// words. Internal.

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/settings.hpp>

#include "json.hpp"

#include <cstdint>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evenflow::engine::detail {

// Calls `refuse(key, message)`, which must throw, for a setting outside its
// limits.
template <typename Refuse>
class SettingLimits {
public:
    explicit SettingLimits(Refuse refuse) : refuse_(std::move(refuse)) {}

    void output(std::string_view key, const std::optional<std::string>& name) const
    {
        if (name && name->empty()) {
            refuse_(key, quoted(key) + " must name a CV output, or none");
        }
    }

    void table(std::string_view key, const std::optional<std::string>& name) const
    {
        if (name && name->empty()) {
            refuse_(key, quoted(key) + " must be a name, or none");
        }
    }

    void number(std::string_view key, double value) const
    {
        if (!std::isfinite(value)) {
            refuse_(key, quoted(key) + " must be a finite number");
        }
    }

    void number(std::string_view key, double value, double least, double most) const
    {
        if (!(value >= least && value <= most)) {
            refuse_(key, quoted(key) + " must be from " + shown(least) + " to " + shown(most));
        }
    }

    // From -infinity.
    void level(std::string_view key, double value, double most) const
    {
        if (!(value <= most)) {
            refuse_(key, quoted(key) + " must be at most " + shown(most) + " dB");
        }
    }

    void whole(std::string_view key, double value, int least, int most) const
    {
        number(key, value, least, most);
        if (value != std::floor(value)) {
            refuse_(key, quoted(key) + " must be a whole number");
        }
    }
    void whole_or_off(std::string_view key, double value, int /*least*/, int most) const
    {
        whole(key, value, 0, most);
    }

    template <typename Whole, std::size_t Count>
    void choice(std::string_view key, double value, const std::array<Whole, Count>& allowed) const
    {
        std::string list;
        for (const Whole one : allowed) {
            if (value == static_cast<double>(one)) {
                return;
            }
            list += (list.empty() ? "" : ", ") + shown(one);
        }
        refuse_(key, quoted(key) + " must be one of " + list);
    }

    template <typename Value, std::size_t Count>
    void word(std::string_view key, Value value,
              const std::array<SettingWord<Value>, Count>& words) const
    {
        for (const SettingWord<Value>& one : words) {
            if (value == one.value) {
                return;
            }
        }
        refuse_(key, quoted(key) + " must be " + choices(words));
    }

    void name(std::string_view key, const std::string& text) const
    {
        if (text.empty()) {
            refuse_(key, quoted(key) + " must not be empty");
        }
    }

    void text(std::string_view, const std::string&) const {}
    void own_name(std::string_view, const std::string&) const {}
    void parameters(std::string_view key, const std::vector<std::uint32_t>& ids,
                    std::size_t most) const
    {
        if (ids.empty()) {
            return;
        }
        count(key, ids.size(), most);
        std::vector<std::uint32_t> sorted = ids;
        std::ranges::sort(sorted);
        if (std::ranges::adjacent_find(sorted) != sorted.end()) {
            refuse_(key, quoted(key) + " lists a parameter twice");
        }
    }
    void flag(std::string_view, bool, bool) const {}
    // Whether there is such a track is the Project's to say.
    void track(std::string_view, const std::optional<TrackId>&) const {}

    void sidechain(std::string_view key, const Sidechain& sidechain) const
    {
        word("tap", sidechain.tap, tap_point_words);
        if (!(sidechain.gain_db <= Sidechain::max_gain_db)) {
            refuse_(key, "\"gain_db\" must be at most " + shown(Sidechain::max_gain_db) + " dB");
        }
    }

    template <std::size_t Size>
    void numbers(std::string_view key, const std::array<double, Size>& values, int count,
                 double least, double most) const
    {
        this->count(key, count < 0 ? 0 : static_cast<std::size_t>(count), Size);
        for (int n = 0; n < count; ++n) {
            if (!(values[static_cast<std::size_t>(n)] >= least
                  && values[static_cast<std::size_t>(n)] <= most)) {
                refuse_(key, quoted(key) + " lists numbers from " + shown(least) + " to "
                                 + shown(most));
            }
        }
    }

    template <typename Item>
    void each(std::string_view key, const std::vector<Item>& items, std::size_t most) const
    {
        count(key, items.size(), most);
        for (const Item& item : items) {
            Item::describe(item, *this);
        }
    }
    void id(std::string_view key, int number) const
    {
        whole(key, number, 0, std::numeric_limits<int>::max());
    }
    template <typename Item>
    void any(std::string_view key, const std::vector<Item>& items, std::size_t most) const
    {
        if (!items.empty()) {
            each(key, items, most);
        }
    }

    void effect(std::string_view key, EffectKind effect, const std::vector<double>& values) const
    {
        const EffectType& type = effect_type(effect);
        if (values.size() != type.settings.size()) {
            refuse_(key, quoted(key) + " must have a value for each of its settings");
        }
        for (std::size_t n = 0; n < values.size(); ++n) {
            value(type.settings[n], values[n]);
        }
    }

    // One value of an effect's setting.
    void value(const EffectSetting& setting, double value) const
    {
        if (const auto refused = setting.refusal(value)) {
            refuse_(setting.key, *refused);
        }
    }

    // That a list has 1 to `most` items.
    void count(std::string_view key, std::size_t items, std::size_t most) const
    {
        if (items < 1 || items > most) {
            refuse_(key, quoted(key) + " must list 1 to " + std::to_string(most));
        }
    }

    // The words, as a message lists them.
    template <typename Value, std::size_t Count>
    [[nodiscard]] static std::string choices(const std::array<SettingWord<Value>, Count>& words)
    {
        std::string list;
        for (const SettingWord<Value>& one : words) {
            list += (list.empty() ? "" : &one == &words.back() ? " or " : ", ");
            list += quoted(one.word);
        }
        return list;
    }

private:
    [[nodiscard]] static std::string quoted(std::string_view text)
    {
        return "\"" + std::string(text) + "\"";
    }

    [[nodiscard]] static std::string shown(double value)
    {
        return json::Value::number(value).text();
    }

    Refuse refuse_;
};

// For what is set in a Project: throws std::invalid_argument.
[[nodiscard]] inline auto project_limits()
{
    return SettingLimits([](std::string_view, const std::string& message) {
        throw std::invalid_argument("Project: " + message);
    });
}

template <class Described>
void check_for_project(const Described& described)
{
    const auto limits = project_limits();
    Described::describe(described, limits);
}

} // namespace evenflow::engine::detail
