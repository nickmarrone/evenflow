// SPDX-License-Identifier: AGPL-3.0-or-later

// Smoke program: JUCE's juce_core module builds and links through our CMake
// (ADR 0004). Not part of the engine; run by CTest as `third-party.juce`.

#include <juce_core/juce_core.h>

#include <cstdio>

int main()
{
    const juce::String text = juce::String("evenflow").toUpperCase();
    if (text != "EVENFLOW") {
        std::fprintf(stderr, "unexpected: %s\n", text.toRawUTF8());
        return 1;
    }
    std::printf("JUCE %s\n", juce::SystemStats::getJUCEVersion().toRawUTF8());
    return 0;
}
