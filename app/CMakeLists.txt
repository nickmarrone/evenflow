# The application: the window and the audio device around the engine
# (ADR 0004). The app is the only place JUCE may be used, never the engine.

# ---- JACK client (Linux) --------------------------------------------------
# Talks to libjack directly, not through JUCE (ADR 0011). It is JUCE-free, so
# the test runner links it too.
if(EVENFLOW_WITH_JACK)
    find_package(PkgConfig REQUIRED)
    # GLOBAL: the tests use the JACK API too, to look at the client from outside.
    pkg_check_modules(JACK REQUIRED IMPORTED_TARGET GLOBAL jack)

    add_library(evenflow_app_jack
        jack/src/jack_client.cpp
    )
    add_library(evenflow::app_jack ALIAS evenflow_app_jack)
    target_include_directories(evenflow_app_jack PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/jack/include"
    )
    target_link_libraries(evenflow_app_jack
        PUBLIC evenflow::engine
        PRIVATE PkgConfig::JACK
    )
    evenflow_target_defaults(evenflow_app_jack)
endif()
