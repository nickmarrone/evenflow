# C++20 and JUCE, with an engine that does not depend on JUCE

We write the application in C++20, not Go: Go's garbage collector and scheduler can delay the audio thread, and plugin hosting would need heavy cgo glue. JUCE provides audio device I/O, audio files and the GUI. (Plugin hosting was planned through JUCE too; superseded by [0005](0005-plugins-in-sandboxes-hosted-directly.md). JACK on Linux bypasses JUCE too, see [0011](0011-jack-through-libjack.md).)

The engine does not depend on JUCE, so it can be tested without a window and the GUI could be replaced.
