// SPDX-License-Identifier: AGPL-3.0-or-later

#pragma once

// One of every kind of Modulator and CV module there is, taken from the variant itself, so
// that a new kind is in the tests that go through them from the day it is added.

#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/segments.hpp>

#include <cstddef>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::test {

template <class Kind>
engine::ModulatorKind usual_kind()
{
    if constexpr (std::is_same_v<Kind, engine::Segments>) {
        return engine::Segments::usual(); // without a segment it has no settings
    } else {
        return Kind{};
    }
}

inline std::vector<engine::ModulatorKind> every_kind_of_module()
{
    return []<std::size_t... Index>(std::index_sequence<Index...>) {
        return std::vector<engine::ModulatorKind>{
            usual_kind<std::variant_alternative_t<Index, engine::ModulatorKind>>()...};
    }(std::make_index_sequence<std::variant_size_v<engine::ModulatorKind>>{});
}

} // namespace evenflow::test
