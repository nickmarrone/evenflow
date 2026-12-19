// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// How something with settings, such as a kind of Device (devices.hpp) or an LFO
// (lfo.hpp), says what they are, in one place.
//
// It lists them once, in `describe(self, settings)`. Checking it, saving it,
// reading it back and counting its memory all go by that list, so a setting added
// there has all four. `settings` is what is done with each, and has these calls,
// each taking the setting's key in the document and the setting itself:
//
//   output(key, name)              the CV output it sends to, or none (CV-3)
//   number(key, value)             any finite number
//   number(key, value, min, max)   a number from min to max
//   whole(key, value, min, max)    a whole number from min to max
//   choice(key, value, allowed)    one of these whole numbers
//   word(key, value, words)        one of these values, each written as a word
//   name(key, text)                text that is not empty
//   text(key, text)                any text
//   flag(key, value, fallback)     written only when it is not `fallback`
//   track(key, track)              a track, or none; written only when there is one
//   each(key, items, max)          1 to max items that describe themselves
//   numbers(key, values, count, min, max)
//                                  the first `count` of an array, 1 to its size,
//                                  each from min to max; written as a list
//   effect(key, effect, values)    which effect it is, and a value for each setting
//                                  in that effect's table (effects.hpp)
//   sidechain(key, sidechain)      what it listens to (devices.hpp), written only when
//                                  it is not the default
//
// A document may leave any setting out, which gives it its default: so adding
// one does not change the schema.

#include <string_view>

namespace evenflow::engine {

// How one value of a setting is written in the document.
template <typename Value>
struct SettingWord {
    Value value;
    std::string_view word;
};

} // namespace evenflow::engine
