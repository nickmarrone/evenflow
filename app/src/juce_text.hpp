// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Between JUCE's files and text and the standard paths the models take. A
// std::string needs no help: juce::String reads one as UTF-8.

#include <evenflow/engine/path_text.hpp>

#include <juce_core/juce_core.h>

#include <filesystem>

namespace evenflow::app {

[[nodiscard]] inline std::filesystem::path path_of(const juce::File& file)
{
    return engine::path_from_utf8(file.getFullPathName().toStdString());
}

[[nodiscard]] inline juce::File file_of(const std::filesystem::path& path)
{
    return juce::File(juce::String(engine::utf8(path)));
}

[[nodiscard]] inline juce::String text_of(const std::filesystem::path& path)
{
    return juce::String(engine::utf8(path));
}

} // namespace evenflow::app
