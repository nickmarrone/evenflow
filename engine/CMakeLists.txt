# The engine: everything that makes sound, with no JUCE and no GUI (ADR 0004).
# It must stay testable without a window or an audio device.

add_subdirectory(kernels)

add_library(evenflow_engine
    src/audio_data.cpp
    src/automation.cpp
    src/automation_edit.cpp
    src/automation_span.cpp
    src/autosave.cpp
    src/background_worker.cpp
    src/aiff_reader.cpp
    src/audio_file.cpp
    src/audio_file_info.cpp
    src/audio_player.cpp
    src/block_renderer.cpp
    src/built_in_effect.cpp
    src/chain.cpp
    src/clip_places.cpp
    src/clip_player.cpp
    src/consolidate.cpp
    src/bounce.cpp
    src/freeze.cpp
    src/controller_curve.cpp
    src/controller_mapping.cpp
    src/controller_tables.cpp
    src/controllers.cpp
    src/pick_up.cpp
    src/compressor_effect.cpp
    src/sidechain_key.cpp
    src/recording_list.cpp
    src/sound_recorder.cpp
    src/sound_memory.cpp
    src/sound_takes.cpp
    src/media_copies.cpp
    src/beats.cpp
    src/transients.cpp
    src/unused_media.cpp
    src/disk_sound.cpp
    src/sound_source.cpp
    src/compressed_decoders.cpp
    src/decode_cache.cpp
    src/cv_control.cpp
    src/cv_curves.cpp
    src/cv_envelope.cpp
    src/cv_follower.cpp
    src/cv_given.cpp
    src/cv_graph.cpp
    src/cv_lfo.cpp
    src/cv_random.cpp
    src/cv_step_sequencer.cpp
    src/attenuverter.cpp
    src/bernoulli_gate.cpp
    src/div_mult.cpp
    src/gate_sequencer.cpp
    src/hardware_cv_in.cpp
    src/hardware_cv_out.cpp
    src/hardware_devices.cpp
    src/hardware_notes.cpp
    src/hold.cpp
    src/keyframes.cpp
    src/logic.cpp
    src/noise.cpp
    src/quantizer.cpp
    src/segments.cpp
    src/slew.cpp
    src/rectifier.cpp
    src/vca.cpp
    src/cv_note_events.cpp
    src/cv_notes.cpp
    src/cv_notes_to_cv.cpp
    src/cv_trigger.cpp
    src/cv_voices.cpp
    src/destination_kinds.cpp
    src/destination_values.cpp
    src/delay_effect.cpp
    src/distortion_effect.cpp
    src/devices.cpp
    src/durable_file.cpp
    src/effects.cpp
    src/effect_lfo.cpp
    src/effect_node.cpp
    src/eq_effect.cpp
    src/engine.cpp
    src/file_tempo.cpp
    src/filter_effect.cpp
    src/gate_effect.cpp
    src/high_quality_voice.cpp
    src/instrument_notes.cpp
    src/note_voices.cpp
    src/note_zones.cpp
    src/oscillator_link.cpp
    src/pitch_gate_voice.cpp
    src/pitch_gate_voices.cpp
    src/json.cpp
    src/live_midi.cpp
    src/live_capture.cpp
    src/loopback_device.cpp
    src/media.cpp
    src/media_search.cpp
    src/clock_tempo.cpp
    src/cv_clock.cpp
    src/outboard.cpp
    src/incoming_clock.cpp
    src/midi_clock.cpp
    src/midi_delay.cpp
    src/midi_file.cpp
    src/midi_note.cpp
    src/note_curves.cpp
    src/midi_clip_transforms.cpp
    src/groove.cpp
    src/groove_file.cpp
    src/halfband_iir.cpp
    src/heard_notes.cpp
    src/arpeggiator_effect.cpp
    src/chord_effect.cpp
    src/midi_effect_clip.cpp
    src/note_changers.cpp
    src/note_makers.cpp
    src/note_odds.cpp
    src/note_tools.cpp
    src/scales.cpp
    src/midi_player.cpp
    src/mpe_input.cpp
    src/input_meters.cpp
    src/level_meter.cpp
    src/clip_nodes.cpp
    src/device_connections.cpp
    src/graph_builder.cpp
    src/graph_devices.cpp
    src/graph_latency.cpp
    src/graph_modulation.cpp
    src/graph_notes.cpp
    src/latency_plan.cpp
    src/lfo.cpp
    src/limiter_effect.cpp
    src/note_effect.cpp
    src/note_effects.cpp
    src/note_length_effect.cpp
    src/look_ahead_delay.cpp
    src/peak_between_samples.cpp
    src/follower.cpp
    src/envelope.cpp
    src/follower_player.cpp
    src/random_modulator.cpp
    src/step_sequencer.cpp
    src/clip_modulation.cpp
    src/modulator.cpp
    src/mixer.cpp
    src/crossfader.cpp
    src/cue_output.cpp
    src/metronome.cpp
    src/tuning.cpp
    src/sound_preview.cpp
    src/musical_time.cpp
    src/tempo_map.cpp
    src/tempo_sync.cpp
    src/pace.cpp
    src/ipc.cpp
    src/offline_renderer.cpp
    src/parametric_eq_effect.cpp
    src/performance_monitor.cpp
    src/plugin_presets.cpp
    src/plugin_scan.cpp
    src/process.cpp
    src/reverb_effect.cpp
    src/reverb_tank.cpp
    src/program_memory.cpp
    src/realtime_priority.cpp
    src/mix_routes.cpp
    src/send_node.cpp
    src/strip_gains.cpp
    src/render_graph.cpp
    src/scene_player.cpp
    src/scope_feed.cpp
    src/voltage_tape.cpp
    src/recorded_voltage.cpp
    src/resample.cpp
    src/heard_pitch.cpp
    src/answer_test.cpp
    src/round_trip_test.cpp
    src/rubber_band_engine.cpp
    src/plugin_host.cpp
    src/plugin_parameters.cpp
    src/plugin_state.cpp
    src/sandbox.cpp
    src/slice_voice.cpp
  src/stretch.cpp
    src/stretcher.cpp
    src/sha256.cpp
    src/built_in_presets.cpp
    src/preset.cpp
    src/project.cpp
    src/project_file.cpp
    src/track_notes.cpp
    src/rendered_from.cpp
    src/track_routes.cpp
    src/next_action_node.cpp
    src/reverse.cpp
    src/recorder_disk.cpp
    src/recorder.cpp
    src/recording.cpp
    src/slot_recording.cpp
    src/audio_file_writer.cpp
    src/chorus_effect.cpp
    src/flac_writer.cpp
    src/flanger_effect.cpp
    src/oversampler.cpp
    src/phaser_effect.cpp
    src/phaser_notches.cpp
    src/timeline_export.cpp
    src/takes.cpp
    src/timeline_edit.cpp
    src/timeline_follower.cpp
    src/recent_transport.cpp
    src/classic_filter_effect.cpp
    src/saturator_effect.cpp
    src/shaper.cpp
    src/swept_delay.cpp
    src/timeline_runs.cpp
    src/track_launches.cpp
    src/transport.cpp
    src/utility_effect.cpp
    src/version.cpp
    src/wav_head.cpp
    src/waveform_overview.cpp
    src/worker_pool.cpp
)
add_library(evenflow::engine ALIAS evenflow_engine)
# Shared memory, cross-process signals and child processes (ADR 0014).
if(WIN32)
    target_sources(evenflow_engine PRIVATE src/ipc_windows.cpp)
else()
    target_sources(evenflow_engine PRIVATE src/ipc_posix.cpp)
endif()

target_include_directories(evenflow_engine PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_features(evenflow_engine PUBLIC cxx_std_20)
target_compile_definitions(evenflow_engine PRIVATE EVENFLOW_VERSION="${PROJECT_VERSION}")
evenflow_target_defaults(evenflow_engine)
target_link_libraries(evenflow_engine PRIVATE
    evenflow::kernels
    evenflow::third_party::audio_decoders
    evenflow::third_party::rubberband
    evenflow::third_party::samplerate
    evenflow::third_party::link
    ${CMAKE_DL_LIBS}
)

# The Sandbox: the process plugins run in (ADR 0005, ADR 0014, PLG-11). Like
# the scanner, the app finds it next to its own executable. It shares the
# protocol header in src/ with the engine. It hosts CLAP and VST3 plugins.
find_package(Threads REQUIRED)
add_executable(evenflow_sandbox
    sandbox/sandbox_main.cpp
    sandbox/clap_plugin.cpp
    sandbox/vst3_plugin.cpp
)
# The windows its plugins' editors open in (PLG-30).
if(WIN32)
    target_sources(evenflow_sandbox PRIVATE sandbox/editor_window_win32.cpp)
elseif(APPLE)
    target_sources(evenflow_sandbox PRIVATE sandbox/editor_window_cocoa.mm)
    set_source_files_properties(sandbox/editor_window_cocoa.mm PROPERTIES
        LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++;-fobjc-arc")
    target_link_libraries(evenflow_sandbox PRIVATE "-framework Cocoa")
else()
    find_package(X11 REQUIRED)
    target_sources(evenflow_sandbox PRIVATE sandbox/editor_window_x11.cpp)
    target_link_libraries(evenflow_sandbox PRIVATE X11::X11)
endif()
evenflow_target_defaults(evenflow_sandbox)
set_target_properties(evenflow_sandbox PROPERTIES OUTPUT_NAME "evenflow-sandbox")
target_include_directories(evenflow_sandbox PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(evenflow_sandbox PRIVATE
    evenflow::engine
    evenflow::third_party::clap
    evenflow::third_party::vst3_hosting
    Threads::Threads
    ${CMAKE_DL_LIBS}
)

# The scanner: one short-lived process per plugin file, so a plugin that crashes
# or hangs while it is scanned takes down only that process (PLG-2). It is
# found by the app next to its own executable.
add_executable(evenflow_plugin_scanner scanner/scanner_main.cpp)
evenflow_target_defaults(evenflow_plugin_scanner)
set_target_properties(evenflow_plugin_scanner PROPERTIES OUTPUT_NAME "evenflow-plugin-scanner")
target_link_libraries(evenflow_plugin_scanner PRIVATE
    evenflow::engine
    evenflow::third_party::clap
    evenflow::third_party::vst3_hosting
    ${CMAKE_DL_LIBS}
)
