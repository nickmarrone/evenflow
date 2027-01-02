include("${PROJECT_SOURCE_DIR}/third_party/Catch2/extras/Catch.cmake")

# Test-only CLAP and VST3 plugins, and the glue that loads them.
add_subdirectory(test_plugins)

# What every CTest test of the runner gets.
set(evenflow_test_properties "")
if(EVENFLOW_SANITIZER)
    # Leaks in system libraries that are not ours to fix (see the file).
    set(evenflow_test_properties
        ENVIRONMENT "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp")
endif()

# One runner for all unit tests. Add new test files to this list.
add_executable(evenflow_tests
    app/audio_session_test.cpp
    app/app_commands_test.cpp
    app/app_preferences_test.cpp
    app/audio_settings_test.cpp
    app/chain_devices_test.cpp
    app/chain_model_test.cpp
    app/effect_stack_model_test.cpp
    app/instrument_stack_model_test.cpp
    app/clipboard_test.cpp
    app/edit_commands_test.cpp
    app/presets_model_test.cpp
    app/macro_model_test.cpp
    app/perform_model_test.cpp
    app/command_mappings_test.cpp
    app/controller_answers_test.cpp
    app/controller_map_model_test.cpp
    app/controller_switches_test.cpp
    app/tap_tempo_test.cpp
    app/still_sounding_test.cpp
    app/stack_modulator_model_test.cpp
    app/clip_model_test.cpp
    app/clip_region_test.cpp
    app/compressor_model_test.cpp
    app/control_model_test.cpp
    app/cv_calibration_flow_test.cpp
    app/audio_gear_test.cpp
    app/hardware_device_test.cpp
    app/engine_hand_over_test.cpp
    app/grid_columns_test.cpp
    app/grid_layout_test.cpp
    app/grid_model_test.cpp
    app/export_model_test.cpp
    app/browser_model_test.cpp
    app/tuning_model_test.cpp
    app/tempo_sync_model_test.cpp
    app/browser_preview_test.cpp
    app/sound_index_test.cpp
    app/consolidator_test.cpp
    app/freezer_test.cpp
    app/history_model_test.cpp
    app/look_test.cpp
    app/window_frame_test.cpp
    app/main_chain_test.cpp
    app/media_relink_test.cpp
    app/meter_model_test.cpp
    app/midi_monitor_test.cpp
    app/midi_port_settings_model_test.cpp
    app/midi_port_settings_test.cpp
    app/control_modulation_test.cpp
    app/crash_report_test.cpp
    app/mixer_model_test.cpp
    app/envelope_model_test.cpp
    app/random_model_test.cpp
    app/sequencer_model_test.cpp
    app/clip_curves_model_test.cpp
    app/clip_modulation_model_test.cpp
    app/follower_model_test.cpp
    app/milestone_2_project_test.cpp
    app/milestone_3_project_test.cpp
    app/modulation_model_test.cpp
    app/grooves_model_test.cpp
    app/note_editor_model_test.cpp
    app/output_latency_test.cpp
    app/round_trip_test.cpp
    app/cv_patch_model_test.cpp
    app/voltage_model_test.cpp
    app/every_setting_test.cpp
    app/scope_model_test.cpp
    app/scope_watch_test.cpp
    app/voice_tuner_test.cpp
    app/parameter_panel_model_test.cpp
    app/patch_cable_test.cpp
    app/parametric_eq_picture_model_test.cpp
    app/plugin_catalog_test.cpp
    app/plugin_editors_model_test.cpp
    app/plugin_locations_test.cpp
    app/plugin_manager_test.cpp
    app/plugin_scan_service_test.cpp
    app/plugin_settings_model_test.cpp
    app/plugin_settings_test.cpp
    app/project_editor_test.cpp
    app/project_models_test.cpp
    app/project_session_test.cpp
    app/recent_projects_test.cpp
    app/plugin_crash_test.cpp
    app/plugin_outputs_model_test.cpp
    app/sidechain_model_test.cpp
    app/plugin_state_session_test.cpp
    app/status_model_test.cpp
    app/edit_lock_test.cpp
    app/find_test.cpp
    app/slot_state_test.cpp
    app/status_text_test.cpp
    app/strip_layout_test.cpp
    app/lanes_model_test.cpp
    app/loop_takes_test.cpp
    app/cv_scenarios_test.cpp
    app/milestone_4_scenarios_test.cpp
    app/milestone_5_scenarios_test.cpp
    app/main_input_test.cpp
    app/record_model_test.cpp
    app/held_back_text_test.cpp
    app/input_model_test.cpp
    app/kept_model_test.cpp
    app/unused_files_model_test.cpp
    app/count_in_test.cpp
    app/record_notes_test.cpp
    app/record_sound_test.cpp
    app/slot_notes_test.cpp
    app/slot_recording_test.cpp
    app/recording_survives_test.cpp
    app/places_model_test.cpp
    app/tempo_model_test.cpp
    app/point_editor_test.cpp
    app/takes_model_test.cpp
    app/timeline_editor_test.cpp
    app/timeline_layout_test.cpp
    app/timeline_model_test.cpp
    app/timeline_views_test.cpp
    app/chain_layout_test.cpp
    app/cv_layout_test.cpp
    app/segment_drawing_test.cpp
    app/effect_picture_test.cpp
    app/undo_history_test.cpp
    app/undo_test.cpp
    app/unsaved_changes_guard_test.cpp
    app/upkeep_test.cpp
    app/waveform_trace_test.cpp
    app/waveform_zoom_test.cpp
    app/window_controls_test.cpp
    app/window_look_test.cpp
    engine/audio_file_test.cpp
    engine/audio_file_writer_test.cpp
    engine/autosave_test.cpp
    engine/audio_file_info_test.cpp
    engine/audio_formats_test.cpp
    engine/block_cuts_test.cpp
    engine/clip_playback_test.cpp
    engine/clip_properties_test.cpp
    engine/clip_rate_test.cpp
    engine/compressor_effect_test.cpp
    engine/effect_sidechain_test.cpp
    engine/file_tempo_test.cpp
    engine/clock_output_test.cpp
    engine/cv_clock_test.cpp
    engine/outboard_test.cpp
    engine/hardware_effect_test.cpp
    engine/hardware_instrument_test.cpp
    engine/cv_level_device_test.cpp
    engine/automation_edit_test.cpp
    engine/automation_playback_test.cpp
    engine/clip_automation_test.cpp
    engine/clip_modulation_test.cpp
    engine/cv_modulation_test.cpp
    engine/cv_output_test.cpp
    engine/pitch_set_test.cpp
    engine/pitch_gate_device_test.cpp
    engine/heard_pitch_test.cpp
    engine/pitch_gate_output_test.cpp
    engine/voice_allocation_test.cpp
    engine/voice_modulation_document_test.cpp
    engine/expression_cv_test.cpp
    engine/mpe_output_test.cpp
    engine/voice_modulation_test.cpp
    engine/slices_test.cpp
  engine/stretch_test.cpp
    engine/stretch_playback_test.cpp
    engine/high_quality_stretch_test.cpp
    engine/transpose_test.cpp
    engine/decode_cache_test.cpp
    engine/delay_effect_test.cpp
    engine/reverb_effect_test.cpp
    engine/reverb_renders_test.cpp
    engine/delay_line_test.cpp
    engine/destination_kinds_test.cpp
    engine/cv_clip_modulation_test.cpp
    engine/cv_control_test.cpp
    engine/cv_curves_test.cpp
    engine/cv_envelope_test.cpp
    engine/cv_follower_test.cpp
    engine/cv_given_test.cpp
    engine/cv_graph_test.cpp
    engine/cv_lfo_test.cpp
    engine/cv_random_test.cpp
    engine/gate_sequencer_test.cpp
    engine/cv_segments_test.cpp
    engine/cv_step_sequencer_test.cpp
    engine/attenuverter_test.cpp
    engine/cv_chance_test.cpp
    engine/cv_holding_test.cpp
    engine/cv_keyframes_test.cpp
    engine/cv_mixing_test.cpp
    engine/module_kind_test.cpp
    engine/cv_notes_test.cpp
    engine/cv_notes_to_cv_test.cpp
    engine/notes_cable_test.cpp
    engine/notes_from_cv_test.cpp
    engine/cv_trigger_test.cpp
    engine/cv_voices_test.cpp
    engine/destination_values_test.cpp
    engine/devices_test.cpp
    engine/effect_document_test.cpp
    engine/effect_node_test.cpp
    engine/eq_effect_test.cpp
    engine/filter_effect_test.cpp
    engine/utility_effect_test.cpp
    engine/parametric_eq_effect_test.cpp
    engine/parametric_eq_picture_test.cpp
    engine/effect_playback_test.cpp
    engine/effect_stack_test.cpp
    engine/macro_test.cpp
    engine/paste_test.cpp
    engine/built_in_presets_test.cpp
    engine/preset_test.cpp
    engine/source_tag_test.cpp
    engine/stack_modulator_test.cpp
    engine/instrument_stack_test.cpp
    engine/note_voices_test.cpp
    engine/per_voice_modulation_test.cpp
    engine/note_zones_test.cpp
    engine/durable_file_test.cpp
    engine/engine_test.cpp
    engine/graphs_in_play_test.cpp
    engine/grid_editing_test.cpp
    engine/ipc_test.cpp
    engine/launch_mode_test.cpp
    engine/stop_all_sound_test.cpp
    engine/clear_sound_test.cpp
    engine/perform_controls_test.cpp
    engine/legato_test.cpp
    engine/milestone_1_project_test.cpp
    engine/milestone_2_scenarios_test.cpp
    engine/milestone_3_scenarios_test.cpp
    engine/milestone_5_scenarios_test.cpp
    engine/next_action_test.cpp
    engine/nudge_test.cpp
    engine/scene_tempo_test.cpp
    engine/launch_preparation_test.cpp
    engine/stretch_ahead_test.cpp
    engine/launch_quantization_test.cpp
    engine/live_midi_input_test.cpp
    engine/track_notes_routing_test.cpp
    engine/live_tempo_test.cpp
    engine/loopback_device_test.cpp
    engine/collect_test.cpp
    engine/plugin_state_files_test.cpp
    engine/media_search_test.cpp
    engine/media_test.cpp
    engine/midi_clip_test.cpp
    engine/gate_effect_test.cpp
    engine/groove_playback_test.cpp
    engine/groove_test.cpp
    engine/note_effects_test.cpp
    engine/arpeggiator_test.cpp
    engine/note_changers_test.cpp
    engine/midi_effect_document_test.cpp
    engine/midi_effect_playback_test.cpp
    engine/note_makers_test.cpp
    engine/note_odds_test.cpp
    engine/note_tools_test.cpp
    engine/note_transforms_test.cpp
    engine/missing_media_test.cpp
    engine/clock_source_test.cpp
    engine/clock_tempo_test.cpp
    engine/clock_transport_test.cpp
    engine/midi_clock_test.cpp
    engine/midi_delay_test.cpp
    engine/mpe_input_test.cpp
    engine/note_curves_test.cpp
    engine/midi_playback_test.cpp
    engine/midi_port_offset_test.cpp
    engine/latency_plan_test.cpp
    engine/rendered_from_test.cpp
    engine/track_routes_test.cpp
    engine/live_latency_test.cpp
    engine/track_delay_test.cpp
    engine/kernels/fft_test.cpp
    engine/kernels/median_test.cpp
    engine/kernels/peaks_test.cpp
    engine/kernels/phase_test.cpp
    engine/kernels/rate_filter_test.cpp
    engine/envelope_document_test.cpp
    engine/follower_test.cpp
    engine/follower_playback_test.cpp
    engine/random_modulator_test.cpp
    engine/step_sequencer_test.cpp
    engine/envelope_playback_test.cpp
    engine/modulator_trigger_test.cpp
    engine/lfo_test.cpp
    engine/limiter_effect_test.cpp
    engine/meter_test.cpp
    engine/mixer_playback_test.cpp
    engine/mixer_test.cpp
    engine/modulation_document_test.cpp
    engine/modulation_playback_test.cpp
    engine/crossfader_test.cpp
    engine/cue_playback_test.cpp
    engine/tuning_test.cpp
    engine/tuning_playback_test.cpp
    engine/sound_preview_test.cpp
    engine/metronome_test.cpp
    engine/musical_time_test.cpp
    engine/tempo_map_test.cpp
    engine/tempo_changes_test.cpp
    engine/offline_renderer_test.cpp
    engine/parallel_render_test.cpp
    engine/path_text_test.cpp
    engine/performance_monitor_test.cpp
    engine/plugin_effect_test.cpp
    engine/group_playback_test.cpp
    engine/return_playback_test.cpp
    engine/sidechain_test.cpp
    engine/solo_playback_test.cpp
    engine/group_test.cpp
    engine/return_test.cpp
    engine/main_effects_test.cpp
    engine/plugin_scan_test.cpp
    engine/problem_test.cpp
    engine/project_file_test.cpp
    engine/project_contents_test.cpp
    engine/project_snapshot_test.cpp
    engine/update_in_place_test.cpp
    engine/locate_test.cpp
    engine/grid_or_timeline_test.cpp
    engine/loop_range_test.cpp
    engine/places_test.cpp
    engine/timeline_playback_test.cpp
    engine/sound_memory_test.cpp
    engine/takes_test.cpp
    engine/timeline_edit_test.cpp
    engine/recording_moves_test.cpp
    engine/recorded_voltage_test.cpp
    engine/recording_test.cpp
    engine/reverse_test.cpp
    engine/timeline_fade_test.cpp
    engine/real_time_export_test.cpp
    engine/timeline_export_test.cpp
    engine/consolidate_test.cpp
    engine/bounce_test.cpp
    engine/freeze_test.cpp
    engine/controller_curve_test.cpp
    engine/controller_mapping_test.cpp
    engine/controller_playback_test.cpp
    engine/pick_up_test.cpp
    engine/control_trigger_test.cpp
    engine/pad_mapping_test.cpp
    engine/whole_document_test.cpp
    engine/timeline_project_test.cpp
    engine/project_test.cpp
    engine/quantized_launch_test.cpp
    engine/track_launch_test.cpp
    engine/track_output_playback_test.cpp
    engine/track_output_test.cpp
    engine/hardware_cv_in_test.cpp
    engine/hardware_cv_out_test.cpp
    engine/hardware_input_test.cpp
    engine/recording_list_test.cpp
    engine/sound_recorder_test.cpp
    engine/input_meters_test.cpp
    engine/track_input_test.cpp
    engine/track_input_playback_test.cpp
    engine/scene_launch_test.cpp
    engine/scope_feed_test.cpp
    engine/program_memory_test.cpp
    engine/realtime_priority_test.cpp
    engine/realtime_test.cpp
    engine/resample_test.cpp
    engine/disk_sound_test.cpp
    engine/beats_test.cpp
    engine/drum_loops.cpp
    engine/from_disk_test.cpp
    engine/modulation_effects_test.cpp
    engine/saturator_effect_test.cpp
    engine/spsc_queue_test.cpp
    engine/transients_test.cpp
    engine/shared_beat_test.cpp
    engine/tempo_sync_test.cpp
    engine/transport_test.cpp
    engine/version_test.cpp
    engine/voltage_delay_test.cpp
    engine/worker_pool_test.cpp
    plugins/acceptance_test.cpp
    plugins/milestone_2_scenarios_test.cpp
    plugins/milestone_3_scenarios_test.cpp
    plugins/milestone_5_scenarios_test.cpp
    plugins/chain_test.cpp
    plugins/clap_plugins_test.cpp
    plugins/crash_plugins_test.cpp
    plugins/recorder_log_test.cpp
    plugins/send_latency_test.cpp
    plugins/track_input_latency_test.cpp
    plugins/group_effects_playback_test.cpp
    plugins/instrument_playback_test.cpp
    plugins/instrument_stack_playback_test.cpp
    plugins/parameter_modulation_test.cpp
    plugins/mpe_test.cpp
    plugins/per_note_modulation_test.cpp
    plugins/plugin_editor_test.cpp
    plugins/plugin_edits_test.cpp
    plugins/latency_compensation_test.cpp
    plugins/record_sound_latency_test.cpp
    plugins/effect_chain_test.cpp
    plugins/main_effects_playback_test.cpp
    plugins/plugin_transport_test.cpp
    plugins/latency_notes_cv_test.cpp
    plugins/plugin_effect_playback_test.cpp
    plugins/plugin_loading_test.cpp
    plugins/plugin_outputs_test.cpp
    plugins/plugin_sidechain_test.cpp
    plugins/plugin_state_test.cpp
    plugins/process_support.cpp
    plugins/export_plugins_test.cpp
    plugins/sandbox_crash_test.cpp
    plugins/sandbox_modes_test.cpp
    plugins/sandbox_test.cpp
    plugins/test_desktop.cpp
    plugins/vst3_plugins_test.cpp
    third_party/clap_test.cpp
    third_party/rubberband_test.cpp
    third_party/vst3_test.cpp
)
evenflow_target_defaults(evenflow_tests)
# A debug build keeps the variables of every section of a test on the stack at once, and a test
# may have an Engine in each. Windows gives a program 1 MB, Linux 8: have the same on both.
if(MSVC)
    target_link_options(evenflow_tests PRIVATE /STACK:8388608)
endif()
target_compile_definitions(evenflow_tests PRIVATE
    EVENFLOW_SANITIZED=$<BOOL:${EVENFLOW_SANITIZER}>
    EVENFLOW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    EVENFLOW_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    EVENFLOW_EXPECTED_VERSION="${PROJECT_VERSION}"
    EVENFLOW_TEST_PROBE="$<TARGET_FILE:evenflow_test_plugin_probe>"
    EVENFLOW_PLUGIN_SCANNER="$<TARGET_FILE:evenflow_plugin_scanner>"
    EVENFLOW_SANDBOX="$<TARGET_FILE:evenflow_sandbox>")
add_dependencies(evenflow_tests evenflow_test_plugin_probe evenflow_plugin_scanner
    evenflow_sandbox)
find_package(Threads REQUIRED)
target_link_libraries(evenflow_tests PRIVATE
    evenflow::engine
    evenflow::kernels
    evenflow::app_ui
    Threads::Threads
    Catch2::Catch2WithMain
    evenflow::third_party::clap
    evenflow::third_party::rubberband
    evenflow::third_party::samplerate
    evenflow::third_party::vst3
    evenflow_test_plugin_host
)

# The tests of the plugins' editors look at their windows.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(X11 REQUIRED)
    target_link_libraries(evenflow_tests PRIVATE X11::X11)
    target_sources(evenflow_tests PRIVATE support/private_pipewire.cpp support/processes.cpp
        support/xvfb.cpp app/recording_killed_test.cpp)
endif()

# The JACK client's tests need libjack's headers, and a running JACK server to
# do more than skip.
if(EVENFLOW_WITH_JACK)
    target_sources(evenflow_tests PRIVATE app/jack_client_test.cpp)
    target_link_libraries(evenflow_tests PRIVATE evenflow::app_jack PkgConfig::JACK)

    # The build puts the plugin scanner and the Sandbox where the app looks for
    # them: beside its executable (PLG-2, PLG-11).
    add_test(NAME app.programs-beside-executable
        COMMAND ${CMAKE_COMMAND}
            -DFOLDER=$<TARGET_FILE_DIR:evenflow_app>
            -DSCANNER=evenflow-plugin-scanner${CMAKE_EXECUTABLE_SUFFIX}
            -DSANDBOX=evenflow-sandbox${CMAKE_EXECUTABLE_SUFFIX}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check_app_programs.cmake")
    set_tests_properties(app.programs-beside-executable PROPERTIES LABELS "app;PLG-2;PLG-11")

    # Crashes on purpose, so that the tests can read its report (UI-39).
    add_executable(evenflow_crash_probe crash_probe/main.cpp)
    evenflow_target_defaults(evenflow_crash_probe)
    target_link_libraries(evenflow_crash_probe PRIVATE evenflow::app_crash Threads::Threads)
    target_sources(evenflow_tests PRIVATE app/crash_handler_test.cpp)
    target_link_libraries(evenflow_tests PRIVATE evenflow::app_crash)
    target_compile_definitions(evenflow_tests PRIVATE
        EVENFLOW_CRASH_PROBE="$<TARGET_FILE:evenflow_crash_probe>")
    add_dependencies(evenflow_tests evenflow_crash_probe)

    # Two Evenflows and a program with Link alone, for a network of their own (TEST-29).
    add_executable(evenflow_tempo_sync_peers tempo_sync/main.cpp)
    evenflow_target_defaults(evenflow_tempo_sync_peers)
    target_link_libraries(evenflow_tempo_sync_peers PRIVATE
        evenflow::engine evenflow::third_party::link)
    target_compile_definitions(evenflow_tests PRIVATE
        EVENFLOW_TEMPO_SYNC_PEERS="$<TARGET_FILE:evenflow_tempo_sync_peers>")
    add_dependencies(evenflow_tests evenflow_tempo_sync_peers)

    # An oscillator that follows a voltage, out of tune, for the tuner (TUN-1).
    add_executable(evenflow_test_oscillator test_oscillator/main.cpp)
    evenflow_target_defaults(evenflow_test_oscillator)
    target_link_libraries(evenflow_test_oscillator PRIVATE PkgConfig::JACK)
    target_compile_definitions(evenflow_tests PRIVATE
        EVENFLOW_TEST_OSCILLATOR="$<TARGET_FILE:evenflow_test_oscillator>")
    add_dependencies(evenflow_tests evenflow_test_oscillator)

    # A MIDI controller, for the tests of the window (TEST-26).
    add_executable(evenflow_test_controller test_controller/main.cpp)
    evenflow_target_defaults(evenflow_test_controller)
    target_link_libraries(evenflow_test_controller PRIVATE PkgConfig::JACK)
    target_compile_definitions(evenflow_tests PRIVATE
        EVENFLOW_TEST_CONTROLLER="$<TARGET_FILE:evenflow_test_controller>")
    add_dependencies(evenflow_tests evenflow_test_controller)

    # The tests that work the app through its window (docs/testing-the-window.md).
    target_sources(evenflow_tests PRIVATE
        ui/app_window.cpp
        ui/chain_view_test.cpp
        ui/clip_view_test.cpp
        ui/desktop.cpp
        ui/done_test.cpp
        ui/evidence.cpp
        ui/evidence_test.cpp
        ui/song.cpp
        ui/explore.cpp
        ui/export_window_test.cpp
        ui/browser_test.cpp
        ui/tuning_test.cpp
        ui/tempo_sync_test.cpp
        ui/freeze_test.cpp
        ui/find_test.cpp
        ui/controller_map_test.cpp
        ui/grid_view_test.cpp
        ui/left_panel_test.cpp
        ui/main_window_test.cpp
        ui/mixer_view_test.cpp
        ui/look_scenarios_test.cpp
        ui/lock_test.cpp
        ui/keyboard_test.cpp
        ui/perform_test.cpp
        ui/performance_test.cpp
        ui/timeline_edit_test.cpp
        ui/timeline_keys_test.cpp
        ui/lanes_test.cpp
        ui/take_rows_test.cpp
    ui/record_test.cpp
    ui/recording_test.cpp
    ui/place_flags_test.cpp
    ui/tempo_rows_test.cpp
        ui/timeline_view_test.cpp
        ui/modulation_view_test.cpp
        ui/cv_view_test.cpp
        ui/patch_view_test.cpp
        ui/note_editor_test.cpp
        ui/parts_sheet_test.cpp
        ui/png_writer.cpp
        ui/project_files_test.cpp
        ui/report_window_test.cpp
        ui/settings_window_test.cpp
        ui/status_bar_test.cpp
        ui/transport_bar_test.cpp
        ui/tuner_window_test.cpp
    )
    target_compile_definitions(evenflow_tests PRIVATE
        EVENFLOW_APP="$<TARGET_FILE:evenflow_app>"
        EVENFLOW_UI_FAILURES="${CMAKE_BINARY_DIR}/ui-failures")
    target_link_libraries(evenflow_tests PRIVATE ${CMAKE_DL_LIBS})
    add_dependencies(evenflow_tests evenflow_app)

    # The VCV Rack tests (TEST-3) start real processes (a private PipeWire and a
    # headless Rack) and skip where those are missing. They are CTest tests of
    # their own, each run alone through pw-jack, not one test per case: the
    # harness's, and acceptance scenarios 5 and 6.
    set(EVENFLOW_VCV_RACK_DIR "" CACHE PATH
        "Folder with VCV Rack's executable, for the TEST-3 tests (else ~/bin/Rack2Free)")
    target_sources(evenflow_tests PRIVATE vcv/vcv_harness.cpp vcv/vcv_rack_test.cpp
        vcv/vcv_scenarios_test.cpp)
    target_compile_definitions(evenflow_tests PRIVATE
        EVENFLOW_VCV_PATCHES="${CMAKE_CURRENT_SOURCE_DIR}/vcv"
        EVENFLOW_VCV_RACK_DIR="${EVENFLOW_VCV_RACK_DIR}")
    find_program(EVENFLOW_PW_JACK pw-jack)
    if(NOT EVENFLOW_PW_JACK)
        set(EVENFLOW_PW_JACK "")
    endif()
    # Without pw-jack the tests skip themselves (they need PipeWire's libjack).
    function(evenflow_add_vcv_test name spec labels)
        add_test(NAME ${name}
            COMMAND ${EVENFLOW_PW_JACK} "$<TARGET_FILE:evenflow_tests>" "${spec}")
        set_tests_properties(${name} PROPERTIES
            LABELS "vcv;TEST-3;${labels}" RUN_SERIAL TRUE TIMEOUT 240 SKIP_RETURN_CODE 4
            ${evenflow_test_properties})
    endfunction()
    evenflow_add_vcv_test(vcv.rack "[vcv]~[chord]~[sequencer]~[tuner]" "")
    evenflow_add_vcv_test(vcv.calibrated-chord "[vcv][chord]" "CV-3;CV-6;CV-10;CV-11;CV-13")
    evenflow_add_vcv_test(vcv.tuner "[vcv][tuner]" "TUN-9;TEST-22;CV-35")
    evenflow_add_vcv_test(vcv.clocked-sequencer "[vcv][sequencer]" "CV-30;CV-31;CV-32;CV-33")
endif()

# Each TEST_CASE becomes a CTest test; its tags (such as [PLAT-2]) become
# labels, so `ctest -L PLAT-2` runs the tests covering a requirement.
# Tests tagged [serial] judge how long something takes, so they run alone: with the
# rest of the suite running beside them on every core, a busy machine makes them fail.
# Those tagged [sound] play through a sound server of their own, and count as two, so
# that fewer run at a time. A sanitizer makes the app so slow that they run alone too.
if(EVENFLOW_SANITIZER)
    set(evenflow_sound_test_properties RUN_SERIAL TRUE)
else()
    set(evenflow_sound_test_properties PROCESSORS 2)
endif()
catch_discover_tests(evenflow_tests
    ADD_TAGS_AS_LABELS
    DISCOVERY_MODE PRE_TEST
    TEST_SPEC "~[serial]~[sound]~[vcv]"
    PROPERTIES ${evenflow_test_properties}
)
catch_discover_tests(evenflow_tests
    ADD_TAGS_AS_LABELS
    DISCOVERY_MODE PRE_TEST
    TEST_SPEC "[sound]~[serial]"
    PROPERTIES ${evenflow_sound_test_properties} ${evenflow_test_properties}
)
catch_discover_tests(evenflow_tests
    ADD_TAGS_AS_LABELS
    DISCOVERY_MODE PRE_TEST
    TEST_SPEC "[serial]"
    PROPERTIES RUN_SERIAL TRUE ${evenflow_test_properties}
)

add_test(NAME engine.without-juce
    COMMAND "${CMAKE_COMMAND}"
        "-DLINK_CLOSURE_FILE=${EVENFLOW_ENGINE_LINK_CLOSURE_FILE}"
        "-DENGINE_DIR=${PROJECT_SOURCE_DIR}/engine"
        -P "${PROJECT_SOURCE_DIR}/cmake/check_engine_without_juce.cmake"
)
set_tests_properties(engine.without-juce PROPERTIES LABELS "engine")

# JUCE is for the app only (ADR 0004), so its smoke test is a separate program,
# never linked into the test runner.
# JUCE compiles its module sources into the consuming target, so our strict
# warnings (evenflow_target_defaults) would apply to JUCE's code: leave them off.
add_executable(evenflow_juce_smoke third_party/juce_smoke.cpp)
target_compile_definitions(evenflow_juce_smoke PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(evenflow_juce_smoke PRIVATE juce::juce_core)
add_test(NAME third-party.juce COMMAND evenflow_juce_smoke)
set_tests_properties(third-party.juce PROPERTIES LABELS "third_party;ADR-0004")

# Every submodule must have a licence row in THIRD_PARTY_NOTICES.md.
add_test(NAME third-party.notices
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        -P "${PROJECT_SOURCE_DIR}/cmake/check_third_party_notices.cmake"
)
set_tests_properties(third-party.notices PROPERTIES LABELS "third_party")

# Every requirement and acceptance scenario of a milestone must say what checks
# it in the milestone's coverage.md, and the tests it names must be there.
foreach(milestone IN ITEMS m1 m2 look m3 m4 m5)
    add_test(NAME spec.coverage.${milestone}
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DMILESTONE=${milestone}"
            -P "${PROJECT_SOURCE_DIR}/cmake/check_requirement_coverage.cmake"
    )
    set_tests_properties(spec.coverage.${milestone} PROPERTIES LABELS "spec")
endforeach()

# RealtimeSanitizer self-check (RT-1): an allocation inside a function marked
# EVENFLOW_REALTIME must be reported. Only meaningful where the sanitizer is on.
if(EVENFLOW_SANITIZER STREQUAL "realtime")
    add_executable(evenflow_rtsan_allocation rtsan/allocation_in_realtime.cpp)
    evenflow_target_defaults(evenflow_rtsan_allocation)
    target_link_libraries(evenflow_rtsan_allocation PRIVATE evenflow::engine)

    add_test(NAME realtime.detects-allocation COMMAND evenflow_rtsan_allocation)
    set_tests_properties(realtime.detects-allocation PROPERTIES
        LABELS "engine;RT-1;PLAT-2"
        PASS_REGULAR_EXPRESSION "RealtimeSanitizer: unsafe-library-call"
    )
endif()
