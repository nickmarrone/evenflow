# The application: the window and the audio device around the engine
# (ADR 0004). The app is the only place JUCE may be used, never the engine.

# ---- UI models ------------------------------------------------------------
# What the widgets present: control conventions and the status bar's state.
# JUCE-free and GUI-free, so it builds and is tested on every platform.
add_library(evenflow_app_ui
    ui/src/audio_session.cpp
    ui/src/app_commands.cpp
    ui/src/app_preferences.cpp
    ui/src/audio_settings.cpp
    ui/src/chain_model.cpp
    ui/src/clipboard.cpp
    ui/src/edit_commands.cpp
    ui/src/plugin_state_copies.cpp
    ui/src/preset_use.cpp
    ui/src/presets_model.cpp
    ui/src/project_models.cpp
    ui/src/clip_model.cpp
    ui/src/clip_region.cpp
    ui/src/control_model.cpp
    ui/src/crash_report.cpp
    ui/src/control_modulation.cpp
    ui/src/cv_calibration_flow.cpp
    ui/src/cv_input_flows.cpp
    ui/src/engine_hand_over.cpp
    ui/src/grid_columns.cpp
    ui/src/grid_model.cpp
    ui/src/history_model.cpp
    ui/src/export_model.cpp
    ui/src/consolidator.cpp
    ui/src/browser_library.cpp
    ui/src/browser_marks.cpp
    ui/src/browser_model.cpp
    ui/src/browser_preview.cpp
    ui/src/browser_search.cpp
    ui/src/sound_index.cpp
    ui/src/bouncer.cpp
    ui/src/freeze_model.cpp
    ui/src/background_render.cpp
    ui/src/freezer.cpp
    ui/src/render_queue.cpp
    ui/src/look.cpp
    ui/src/window_frame.cpp
    ui/src/media_relink_model.cpp
    ui/src/media_search_service.cpp
    ui/src/meter_model.cpp
    ui/src/midi_port_settings.cpp
    ui/src/midi_port_settings_model.cpp
    ui/src/mixer_model.cpp
    ui/src/modulation_model.cpp
    ui/src/grooves_model.cpp
    ui/src/note_editor_model.cpp
    ui/src/pitch_names.cpp
    ui/src/output_latency.cpp
    ui/src/round_trip.cpp
    ui/src/round_trip_flow.cpp
    ui/src/voice_tuner.cpp
    ui/src/tuner_model.cpp
    ui/src/expression_notice.cpp
    ui/src/tuning_model.cpp
    ui/src/tempo_sync_model.cpp
    ui/src/parameter_panel_model.cpp
    ui/src/patch_cable.cpp
    ui/src/plugin_catalog.cpp
    ui/src/plugin_editors_model.cpp
    ui/src/plugin_locations.cpp
    ui/src/plugin_manager.cpp
    ui/src/plugin_preset_service.cpp
    ui/src/plugin_scan_service.cpp
    ui/src/plugin_settings.cpp
    ui/src/plugin_settings_model.cpp
    ui/src/project_editor.cpp
    ui/src/project_session.cpp
    ui/src/recent_projects.cpp
    ui/src/settings_text.cpp
    ui/src/spectrum.cpp
    ui/src/hardware_cables.cpp
    ui/src/status_model.cpp
    ui/src/find.cpp
    ui/src/perform_model.cpp
    ui/src/command_mappings.cpp
    ui/src/controller_map_model.cpp
    ui/src/controller_switches.cpp
    ui/src/controller_answers.cpp
    ui/src/commands.cpp
    ui/src/status_text.cpp
    ui/src/strip_layout.cpp
    ui/src/copied_clips.cpp
    ui/src/takes_model.cpp
    ui/src/timeline_editor.cpp
    ui/src/timeline_layout.cpp
    ui/src/lanes_model.cpp
    ui/src/held_back_text.cpp
    ui/src/input_model.cpp
    ui/src/record_model.cpp
    ui/src/cv_patch_model.cpp
    ui/src/voltage_model.cpp
    ui/src/scope_model.cpp
    ui/src/scope_watch.cpp
    ui/src/slot_notes.cpp
    ui/src/kept_model.cpp
    ui/src/unused_files_model.cpp
    ui/src/slot_recorder.cpp
    ui/src/places_model.cpp
    ui/src/tempo_model.cpp
    ui/src/clip_curves_model.cpp
    ui/src/point_editor.cpp
    ui/src/timeline_model.cpp
    ui/src/timeline_views.cpp
    ui/src/chain_layout.cpp
    ui/src/cv_layout.cpp
    ui/src/segment_drawing.cpp
    ui/src/effect_picture.cpp
    ui/src/undo_history.cpp
    ui/src/unsaved_changes_guard.cpp
    ui/src/unsaved_projects.cpp
    ui/src/upkeep.cpp
    ui/src/own_files.cpp
    ui/src/tap_tempo.cpp
    ui/src/waveform_trace.cpp
    ui/src/waveform_zoom.cpp
)
add_library(evenflow::app_ui ALIAS evenflow_app_ui)
target_include_directories(evenflow_app_ui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/include"
)
target_link_libraries(evenflow_app_ui PUBLIC evenflow::engine)
evenflow_target_defaults(evenflow_app_ui)

# ---- JACK client (Linux) --------------------------------------------------
# Talks to libjack directly, not through JUCE (ADR 0011). It is JUCE-free, so
# the test runner links it too.
if(EVENFLOW_WITH_JACK)
    find_package(PkgConfig REQUIRED)
    # GLOBAL: the tests use the JACK API too, to look at the client from outside.
    pkg_check_modules(JACK REQUIRED IMPORTED_TARGET GLOBAL jack)

    add_library(evenflow_app_jack
        jack/src/jack_backend.cpp
        jack/src/jack_client.cpp
    )
    add_library(evenflow::app_jack ALIAS evenflow_app_jack)
    target_include_directories(evenflow_app_jack PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/jack/include"
    )
    target_link_libraries(evenflow_app_jack
        PUBLIC evenflow::engine evenflow::app_ui
        PRIVATE PkgConfig::JACK
    )
    evenflow_target_defaults(evenflow_app_jack)
endif()

# ---- Reports of crashes (Linux) ---------------------------------------------
# JUCE-free, as the program that crashes on purpose in the tests links it too.
if(EVENFLOW_WITH_JACK)
    # The commit goes in at every build, not when CMake last ran.
    set(evenflow_commit_header "${CMAKE_CURRENT_BINARY_DIR}/commit/evenflow_commit.hpp")
    add_custom_target(evenflow_commit
        COMMAND ${CMAKE_COMMAND} "-DSOURCE=${PROJECT_SOURCE_DIR}" "-DFILE=${evenflow_commit_header}"
            -P "${PROJECT_SOURCE_DIR}/cmake/WriteCommit.cmake"
        BYPRODUCTS "${evenflow_commit_header}"
        VERBATIM)

    add_library(evenflow_app_crash
        crash/src/crash_handler.cpp
        crash/src/own_build.cpp
        crash/src/places.cpp
    )
    add_library(evenflow::app_crash ALIAS evenflow_app_crash)
    target_include_directories(evenflow_app_crash
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/crash/include"
        PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/commit"
    )
    # A report names a build by the id the linker gives it.
    target_link_options(evenflow_app_crash PUBLIC -Wl,--build-id)
    add_dependencies(evenflow_app_crash evenflow_commit)
    evenflow_target_defaults(evenflow_app_crash)
endif()

# ---- The Evenflow app -----------------------------------------------------
# Linux only for now: the other platforms build and test the engine but have
# no audio device yet (milestone 1).
if(EVENFLOW_WITH_JACK)
    # JUCE compiles its module sources into the target that links them. Build
    # them in a library of their own, without our strict warnings, and pass on
    # their headers and definitions to the app.
    add_library(evenflow_juce_gui STATIC)
    target_link_libraries(evenflow_juce_gui
        PRIVATE juce::juce_gui_basics juce::juce_audio_devices
        PUBLIC juce::juce_recommended_config_flags
    )
    target_compile_definitions(evenflow_juce_gui PUBLIC
        JUCE_STANDALONE_APPLICATION=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
    )
    target_include_directories(evenflow_juce_gui SYSTEM INTERFACE
        $<TARGET_PROPERTY:evenflow_juce_gui,INCLUDE_DIRECTORIES>)
    target_compile_definitions(evenflow_juce_gui INTERFACE
        $<TARGET_PROPERTY:evenflow_juce_gui,COMPILE_DEFINITIONS>)

    # The typeface of the window (UI-60), so that it is there on every computer.
    juce_add_binary_data(evenflow_fonts
        HEADER_NAME Fonts.h
        NAMESPACE evenflow::fonts
        SOURCES
            fonts/IBMPlexSansCondensed-Regular.ttf
            fonts/IBMPlexSansCondensed-SemiBold.ttf
            fonts/IBMPlexSansCondensed-Bold.ttf
    )

    juce_add_gui_app(evenflow_app
        PRODUCT_NAME "Evenflow"
        NEEDS_WEB_BROWSER FALSE
        NEEDS_CURL FALSE
    )
    target_sources(evenflow_app PRIVATE
        src/audio_controller.cpp
        src/audio_settings_page.cpp
        src/chain_view.cpp
        src/preset_menu.cpp
        src/clip_view.cpp
        src/control_cell.cpp
        src/device_card.cpp
        src/cv_jack.cpp
        src/voltage_panel.cpp
        src/cv_editors.cpp
        src/midi_effect_pictures.cpp
        src/scope_window.cpp
        src/controller_map_view.cpp
        src/name_dialog.cpp
        src/own_files_menu.cpp
        src/mapping_list.cpp
        src/cv_strip.cpp
        src/cv_view.cpp
        src/detail_area.cpp
        src/left_panel.cpp
        src/part_keys.cpp
        src/patch_view.cpp
        src/next_action_editor.cpp
        src/open_stack.cpp
        src/scene_view.cpp
    src/tab_head.cpp
        src/note_editor_view.cpp
        src/groove_list.cpp
        src/region_handles.cpp
    src/groove_removal.cpp
    src/note_tabs.cpp
        src/parameter_panel.cpp
        src/parts.cpp
        src/report_window.cpp
        src/round_trip_window.cpp
        src/frozen_parts.cpp
        src/bounce_window.cpp
        src/tuner_window.cpp
        src/tuning_window.cpp
        src/tempo_sync_window.cpp
        src/unused_files_window.cpp
        src/midi_port_settings_page.cpp
        src/plugin_settings_page.cpp
        src/general_settings_page.cpp
        src/settings_pages.cpp
        src/juce_audio_backend.cpp
        src/grid_overview.cpp
        src/grid_view.cpp
        src/crossfade_panel.cpp
        src/next_panel.cpp
        src/slot_painter.cpp
        src/history_window.cpp
        src/export_window.cpp
        src/browser_panel.cpp
        src/preview_controls.cpp
        src/find_panel.cpp
        src/focus_keeper.cpp
        src/look_and_feel.cpp
        src/main.cpp
        src/media_link_actions.cpp
        src/meter_bar.cpp
        src/level_controls.cpp
        src/mixer_view.cpp
        src/timeline_painter.cpp
        src/curve_view.cpp
        src/clip_curves.cpp
        src/lane_rows.cpp
        src/take_rows.cpp
        src/place_flags.cpp
        src/places_list.cpp
        src/tempo_rows.cpp
        src/timeline_view.cpp
        src/modulation_view.cpp
        src/problem_list.cpp
        src/queued_input.cpp
        src/status_bar.cpp
        src/record_panel.cpp
        src/transport_bar.cpp
        src/typing.cpp
        src/value_slider.cpp
        src/modulated_control.cpp
        src/source_displays.cpp
        src/source_settings.cpp
        src/perform_view.cpp
        src/sounding_list.cpp
        src/source_tags.cpp
    )
    target_link_libraries(evenflow_app PRIVATE
        evenflow_juce_gui
        evenflow_fonts
        evenflow::engine
        evenflow::app_ui
        evenflow::app_crash
        evenflow::app_jack
    )
    # A sanitizer has a report of its own, and needs the signals for it.
    target_compile_definitions(evenflow_app PRIVATE
        EVENFLOW_SANITIZED=$<BOOL:${EVENFLOW_SANITIZER}>)
    evenflow_target_defaults(evenflow_app)
    # The tests of the window ask the app what it shows (docs/testing-the-window.md).
    if(EVENFLOW_BUILD_TESTS)
        target_sources(evenflow_app PRIVATE
            src/parts_sheet.cpp
            src/window_probe.cpp)
        target_compile_definitions(evenflow_app PRIVATE EVENFLOW_HAS_WINDOW_PROBE=1)
    endif()

    # The app finds the plugin scanner and the Sandbox beside its own
    # executable (app/ui/.../plugin_locations.hpp): on macOS that is inside the
    # bundle, in Contents/MacOS, which TARGET_FILE_DIR names. They are rebuilt
    # and copied whenever they change, not only when the app is relinked.
    add_custom_target(evenflow_app_programs ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:evenflow_app>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:evenflow_plugin_scanner>"
            "$<TARGET_FILE:evenflow_sandbox>"
            "$<TARGET_FILE_DIR:evenflow_app>"
        DEPENDS evenflow_plugin_scanner evenflow_sandbox
        COMMENT "Putting the plugin scanner and the Sandbox beside the app"
        VERBATIM)
    add_dependencies(evenflow_app evenflow_app_programs)
endif()
