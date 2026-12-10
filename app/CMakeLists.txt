# The application: JUCE audio device I/O and GUI around the engine (ADR 0004).
# JUCE is a submodule (third_party/JUCE, wired in cmake/ThirdParty.cmake); the
# app itself arrives in a later ticket, so there is nothing to build here yet.
# Only the app may depend on JUCE, never the engine.
