# What checks each requirement

Each requirement of milestone 1 and each [acceptance scenario](11-acceptance.md#scenarios), with the files that test it, up to three where there are more. Paths are under `tests/`. Every named file holds a test tagged with the requirement's id, so `ctest --preset debug -L AUD-3` runs all the tests of AUD-3, whether in a file named here or not. Where no test can tell, the row says what does.

The CTest `spec.coverage.m1` fails if a requirement or scenario has no row, if a row names a file without a test tagged for it, or if a row is for something the spec does not have.

The files under `tests/ui/` work the app through its real window ([how](../../testing-the-window.md)), and [a list](../../../tests/ui/controls.md) names the test of every control. They run on Linux and skip where a tool they need is missing.

## Scenarios

`ctest --preset debug -L acceptance` runs them all. Scenarios 5 and 6 need VCV Rack and are skipped without it.

| Scenario | Checked by |
|---|---|
| 1 | `engine/high_quality_stretch_test.cpp`, `engine/stretch_playback_test.cpp` |
| 2 | `engine/scene_launch_test.cpp` |
| 3 | `plugins/instrument_playback_test.cpp` |
| 4 | `engine/cv_modulation_test.cpp`, `plugins/acceptance_test.cpp` |
| 5 | `vcv/vcv_scenarios_test.cpp` |
| 6 | `vcv/vcv_scenarios_test.cpp` |
| 7 | `engine/clock_source_test.cpp`, `engine/clock_transport_test.cpp` |
| 8 | `app/plugin_crash_test.cpp`, `plugins/sandbox_crash_test.cpp`, `plugins/sandbox_modes_test.cpp` |
| 9 | `app/project_session_test.cpp`, `engine/project_file_test.cpp`, `plugins/acceptance_test.cpp` |
| 10 | By hand, with [the procedure for the UltraLite mk3](../../hardware/ultralite-mk3.md); the same against a simulated output: `engine/pitch_gate_output_test.cpp` |

## [Engine and audio I/O](01-engine-and-audio-io.md)

| Requirement | Checked by |
|---|---|
| IO-1 | `app/audio_session_test.cpp`, `app/jack_client_test.cpp`, `app/status_model_test.cpp` |
| IO-2 | By design: the app has one audio session, which opens one device. |
| IO-3 | `app/audio_session_test.cpp`, `app/audio_settings_test.cpp` |
| IO-4 | `app/audio_settings_test.cpp`, `app/jack_client_test.cpp`, `engine/cv_output_test.cpp` |
| IO-5 | `app/audio_session_test.cpp`, `engine/transport_test.cpp`, `plugins/sandbox_test.cpp` |
| IO-6 | `app/jack_client_test.cpp` |
| RT-1 | RealtimeSanitizer, in every test CI runs with the `rtsan` preset; for one, `engine/program_memory_test.cpp`, `plugins/plugin_effect_playback_test.cpp`, `plugins/sandbox_modes_test.cpp`, `plugins/sandbox_test.cpp` |
| RT-2 | `engine/clip_playback_test.cpp`, `engine/destination_values_test.cpp`, `engine/graphs_in_play_test.cpp`, `engine/update_in_place_test.cpp` |
| RT-3 | `engine/parallel_render_test.cpp`, `engine/realtime_priority_test.cpp`, `engine/stretch_ahead_test.cpp`, `engine/worker_pool_test.cpp` |
| RT-4 | `engine/performance_monitor_test.cpp`, `engine/stretch_ahead_test.cpp` |
| RT-5 | `engine/modulation_playback_test.cpp` |
| SIG-1 | By design: the engine's buffers are `float`; its sums and its time keeping are `double`. |
| SIG-4 | `engine/meter_test.cpp`, `engine/mixer_playback_test.cpp`, `engine/parallel_render_test.cpp` |
| SIG-2 | `app/meter_model_test.cpp`, `engine/audio_file_test.cpp`, `engine/meter_test.cpp` |
| SIG-3 | `engine/delay_line_test.cpp`, `engine/engine_test.cpp`, `engine/meter_test.cpp` |
| LAT-1 | `engine/latency_plan_test.cpp`, `engine/delay_line_test.cpp`, `engine/midi_delay_test.cpp`, `plugins/latency_compensation_test.cpp` |
| LAT-2 | `engine/delay_line_test.cpp`, `engine/midi_delay_test.cpp`, `engine/voltage_delay_test.cpp` |
| LAT-3 | `engine/latency_plan_test.cpp`, `app/audio_session_test.cpp`, `app/jack_client_test.cpp`, `app/output_latency_test.cpp` |
| PERF-1 | `evenflow-benchmarks stretched-tracks` and `fourier-transform` on the development machine, and for what keeps it fast: `engine/kernels/median_test.cpp`, `engine/kernels/phase_test.cpp`, `engine/launch_preparation_test.cpp`, `engine/performance_monitor_test.cpp`, `engine/stretch_ahead_test.cpp`, `engine/worker_pool_test.cpp` |
| PERF-2 | `evenflow-benchmarks lfo-destinations` on the development machine, and for the values it computes: `engine/destination_values_test.cpp` |
| PERF-3 | `evenflow-benchmarks open-project` on the development machine. |
| PLAT-1 | By hand: run the app under PipeWire, in an X11 or a Wayland session. |
| PLAT-2 | `engine/realtime_test.cpp`, `engine/version_test.cpp` |

## [Transport and the Grid](02-transport-and-grid.md)

| Requirement | Checked by |
|---|---|
| TR-1 | `engine/engine_test.cpp`, `engine/transport_test.cpp` |
| TR-2 | `engine/clip_playback_test.cpp`, `engine/clock_transport_test.cpp`, `engine/transport_test.cpp` |
| TR-3 | `engine/clip_playback_test.cpp`, `engine/clock_transport_test.cpp`, `engine/quantized_launch_test.cpp` |
| TR-4 | `engine/musical_time_test.cpp`, `engine/project_file_test.cpp`, `engine/transport_test.cpp` |
| TR-5 | `app/project_editor_test.cpp`, `engine/metronome_test.cpp`, `engine/musical_time_test.cpp` |
| TR-6 | `engine/metronome_test.cpp`, `engine/musical_time_test.cpp`, `engine/transport_test.cpp` |
| TR-7 | `app/audio_settings_test.cpp`, `engine/metronome_test.cpp`, `engine/mixer_playback_test.cpp` |
| TR-10 | `app/app_preferences_test.cpp`, `engine/launch_quantization_test.cpp`, `engine/quantized_launch_test.cpp` |
| TR-11 | `app/grid_model_test.cpp`, `engine/project_test.cpp`, `engine/quantized_launch_test.cpp` |
| TR-12 | `engine/clock_transport_test.cpp`, `engine/launch_quantization_test.cpp`, `engine/quantized_launch_test.cpp` |
| GRID-1 | `app/grid_model_test.cpp`, `engine/clip_playback_test.cpp`, `engine/project_test.cpp` |
| GRID-2 | `engine/clip_playback_test.cpp`, `engine/midi_playback_test.cpp`, `engine/quantized_launch_test.cpp` |
| GRID-3 | `engine/clip_playback_test.cpp`, `engine/quantized_launch_test.cpp`, `engine/track_launch_test.cpp` |
| GRID-4 | `ui/grid_view_test.cpp` |
| GRID-5 | `app/grid_model_test.cpp`, `engine/quantized_launch_test.cpp`, `engine/track_launch_test.cpp` |
| GRID-6 | `app/grid_model_test.cpp`, `engine/grid_editing_test.cpp`, `engine/modulation_document_test.cpp` |
| GRID-10 | `app/grid_model_test.cpp`, `engine/midi_playback_test.cpp`, `engine/scene_launch_test.cpp` |
| GRID-11 | `engine/midi_playback_test.cpp`, `engine/scene_launch_test.cpp` |
| GRID-12 | `app/grid_model_test.cpp`, `engine/grid_editing_test.cpp`, `engine/scene_launch_test.cpp` |
| GRID-20 | `engine/audio_file_test.cpp`, `engine/project_file_test.cpp`, `engine/project_test.cpp` |

## [Audio clips and Stretch](03-audio-clips.md)

| Requirement | Checked by |
|---|---|
| AUD-1 | `app/clip_model_test.cpp`, `engine/audio_file_test.cpp`, `engine/audio_formats_test.cpp` |
| AUD-2 | `app/app_preferences_test.cpp`, `engine/media_test.cpp`, `engine/project_test.cpp` |
| AUD-3 | `engine/decode_cache_test.cpp` |
| AUD-4 | `app/waveform_trace_test.cpp`, `engine/decode_cache_test.cpp` |
| AUD-5 | `engine/clip_properties_test.cpp`, `engine/clip_rate_test.cpp`, `engine/resample_test.cpp` |
| AUD-10 | `app/clip_model_test.cpp`, `engine/stretch_playback_test.cpp`, `engine/stretch_test.cpp` |
| AUD-11 | `app/clip_model_test.cpp`, `app/clip_region_test.cpp`, `app/grid_model_test.cpp` |
| AUD-12 | `app/clip_model_test.cpp`, `engine/project_file_test.cpp`, `engine/stretch_test.cpp` |
| AUD-20 | `engine/file_tempo_test.cpp`, `engine/stretch_test.cpp` |
| AUD-21 | `engine/project_file_test.cpp`, `engine/stretch_test.cpp` |
| AUD-22 | `app/clip_model_test.cpp` |
| AUD-23 | `app/clip_model_test.cpp` |
| AUD-24 | `app/clip_model_test.cpp` |
| AUD-25 | `app/clip_model_test.cpp` |
| AUD-26 | `engine/project_file_test.cpp` |
| AUD-30 | `app/clip_model_test.cpp`, `engine/high_quality_stretch_test.cpp`, `engine/transpose_test.cpp` |
| AUD-31 | `app/app_preferences_test.cpp`, `app/grid_model_test.cpp`, `app/project_session_test.cpp` |
| AUD-32 | `engine/clip_properties_test.cpp`, `engine/live_tempo_test.cpp`, `engine/transpose_test.cpp` |
| AUD-33 | `engine/high_quality_stretch_test.cpp`, `engine/live_tempo_test.cpp`, `engine/stretch_ahead_test.cpp`, `engine/stretch_playback_test.cpp` |
| AUD-34 | `engine/high_quality_stretch_test.cpp`, `engine/launch_preparation_test.cpp`, `engine/stretch_ahead_test.cpp` |
| AUD-40 | `app/clip_model_test.cpp`, `app/clip_region_test.cpp`, `engine/clip_properties_test.cpp` |
| AUD-41 | `app/clip_model_test.cpp`, `app/clip_region_test.cpp`, `engine/high_quality_stretch_test.cpp` |
| AUD-42 | `app/clip_model_test.cpp`, `app/engine_hand_over_test.cpp`, `engine/clip_properties_test.cpp` |
| AUD-43 | `app/clip_model_test.cpp`, `app/engine_hand_over_test.cpp`, `engine/transpose_test.cpp` |
| AUD-44 | `app/clip_model_test.cpp`, `engine/clip_properties_test.cpp` |
| AUD-45 | `app/clip_model_test.cpp`, `engine/clip_properties_test.cpp` |
| AUD-46 | `app/clip_model_test.cpp`, `engine/clip_properties_test.cpp`, `engine/track_launch_test.cpp` |
| AUD-47 | `app/clip_model_test.cpp`, `engine/clip_properties_test.cpp` |
| AUD-48 | `app/clip_model_test.cpp`, `engine/clip_properties_test.cpp`, `engine/high_quality_stretch_test.cpp` |
| AUD-50 | `app/media_relink_test.cpp`, `engine/media_search_test.cpp`, `engine/missing_media_test.cpp` |

## [MIDI clips and the note editor](04-midi-clips.md)

| Requirement | Checked by |
|---|---|
| MID-1 | `app/grid_model_test.cpp`, `engine/midi_clip_test.cpp` |
| MID-2 | `app/grid_model_test.cpp`, `engine/midi_clip_test.cpp`, `engine/midi_playback_test.cpp` |
| MID-3 | `app/note_editor_model_test.cpp`, `engine/midi_clip_test.cpp`, `engine/project_file_test.cpp` |
| MID-10 | `app/clip_model_test.cpp`, `app/note_editor_model_test.cpp`, `engine/midi_playback_test.cpp` |
| MID-11 | `engine/midi_delay_test.cpp`, `engine/midi_playback_test.cpp`, `plugins/instrument_playback_test.cpp` |
| MID-20 | `app/note_editor_model_test.cpp` |
| MID-21 | `app/note_editor_model_test.cpp` |
| MID-22 | `app/note_editor_model_test.cpp` |
| MID-23 | `app/note_editor_model_test.cpp` |
| MID-24 | `app/note_editor_model_test.cpp` |
| MID-25 | `app/note_editor_model_test.cpp`, `engine/midi_clip_test.cpp` |
| MID-26 | `app/note_editor_model_test.cpp` |
| MID-27 | `app/note_editor_model_test.cpp` |
| MID-28 | `app/chain_devices_test.cpp`, `app/note_editor_model_test.cpp`, `engine/midi_playback_test.cpp` |
| MID-29 | `app/undo_test.cpp` |
| MID-40 | `app/chain_devices_test.cpp`, `app/midi_monitor_test.cpp`, `engine/live_midi_input_test.cpp` |

## [Tracks and mixer](05-tracks-and-mixer.md)

| Requirement | Checked by |
|---|---|
| TRK-1 | `app/chain_devices_test.cpp`, `app/chain_model_test.cpp`, `engine/devices_test.cpp` |
| TRK-2 | `app/chain_model_test.cpp`, `engine/devices_test.cpp`, `plugins/plugin_loading_test.cpp` |
| TRK-40 | `engine/devices_test.cpp`, `app/chain_model_test.cpp`, `ui/chain_view_test.cpp` |
| TRK-3 | `app/chain_model_test.cpp`, `plugins/latency_compensation_test.cpp`, `plugins/plugin_loading_test.cpp` |
| TRK-4 | `engine/clip_playback_test.cpp`, `engine/mixer_playback_test.cpp` |
| TRK-10 | `app/audio_settings_test.cpp`, `app/chain_devices_test.cpp`, `engine/live_midi_input_test.cpp` |
| TRK-11 | `app/midi_monitor_test.cpp`, `engine/live_midi_input_test.cpp`, `engine/project_file_test.cpp` |
| TRK-12 | `app/audio_settings_test.cpp`, `app/chain_devices_test.cpp`, `engine/midi_playback_test.cpp` |
| TRK-13 | `app/audio_settings_test.cpp`, `engine/cv_output_test.cpp`, `engine/mixer_playback_test.cpp` |
| MIX-1 | `engine/mixer_playback_test.cpp`, `engine/mixer_test.cpp`, `engine/modulation_playback_test.cpp` |
| MIX-8 | `engine/destination_values_test.cpp`, `engine/modulation_playback_test.cpp` |
| MIX-2 | `app/mixer_model_test.cpp`, `engine/mixer_playback_test.cpp`, `engine/mixer_test.cpp` |
| MIX-3 | `app/mixer_model_test.cpp`, `engine/mixer_playback_test.cpp`, `engine/mixer_test.cpp` |
| MIX-4 | `app/mixer_model_test.cpp`, `engine/mixer_playback_test.cpp`, `engine/mixer_test.cpp` |
| MIX-5 | `app/meter_model_test.cpp`, `engine/meter_test.cpp`, `plugins/instrument_playback_test.cpp` |
| MIX-6 | `app/modulation_model_test.cpp`, `engine/modulation_document_test.cpp`, `engine/modulation_playback_test.cpp` |
| MIX-7 | `engine/main_effects_test.cpp`, `engine/mixer_playback_test.cpp`, `plugins/main_effects_playback_test.cpp` |

## [Plugins](06-plugins.md)

| Requirement | Checked by |
|---|---|
| PLG-1 | `app/plugin_settings_model_test.cpp`, `app/plugin_settings_test.cpp`, `engine/plugin_scan_test.cpp` |
| PLG-2 | `app/plugin_locations_test.cpp`, `app/plugin_scan_service_test.cpp`, `engine/plugin_scan_test.cpp` |
| PLG-3 | `app/plugin_scan_service_test.cpp`, `app/plugin_settings_model_test.cpp`, `engine/plugin_scan_test.cpp` |
| PLG-4 | `app/chain_devices_test.cpp`, `app/plugin_catalog_test.cpp`, `plugins/instrument_playback_test.cpp` |
| PLG-10 | `app/plugin_settings_model_test.cpp`, `app/plugin_settings_test.cpp`, `plugins/sandbox_modes_test.cpp` |
| PLG-11 | `engine/ipc_test.cpp`, `plugins/plugin_effect_playback_test.cpp`, `plugins/sandbox_test.cpp` |
| PLG-12 | `app/plugin_crash_test.cpp`, `plugins/sandbox_crash_test.cpp`, `plugins/sandbox_modes_test.cpp` |
| PLG-13 | `app/plugin_manager_test.cpp`, `plugins/plugin_loading_test.cpp`, `plugins/sandbox_crash_test.cpp` |
| PLG-20 | `app/chain_devices_test.cpp`, `app/parameter_panel_model_test.cpp`, `plugins/parameter_modulation_test.cpp` |
| PLG-21 | `app/plugin_editors_model_test.cpp` |
| PLG-22 | `app/parameter_panel_model_test.cpp`, `app/plugin_editors_model_test.cpp`, `plugins/plugin_edits_test.cpp` |
| PLG-23 | `plugins/acceptance_test.cpp`, `plugins/clap_plugins_test.cpp`, `plugins/parameter_modulation_test.cpp` |
| PLG-24 | `plugins/clap_plugins_test.cpp`, `plugins/instrument_playback_test.cpp`, `plugins/sandbox_test.cpp` |
| PLG-30 | `app/plugin_editors_model_test.cpp`, `plugins/plugin_editor_test.cpp` |
| PLG-31 | `plugins/plugin_editor_test.cpp` |
| PLG-40 | `plugins/latency_compensation_test.cpp` |
| PLG-50 | `app/plugin_state_session_test.cpp`, `engine/plugin_state_files_test.cpp`, `plugins/plugin_state_test.cpp` |

## [CV and MIDI sync](07-cv-and-sync.md)

| Requirement | Checked by |
|---|---|
| CV-1 | `app/audio_settings_test.cpp`, `app/chain_devices_test.cpp`, `engine/cv_output_test.cpp` |
| CV-2 | `app/audio_settings_test.cpp`, `engine/cv_output_test.cpp`, `engine/pitch_gate_output_test.cpp` |
| CV-3 | `app/audio_settings_test.cpp`, `app/cv_calibration_flow_test.cpp`, `engine/cv_output_test.cpp` |
| CV-4 | `app/chain_devices_test.cpp`, `engine/cv_modulation_test.cpp`, `engine/cv_output_test.cpp` |
| CV-5 | `engine/clock_output_test.cpp`, `engine/cv_modulation_test.cpp`, `engine/cv_output_test.cpp` |
| CV-6 | `engine/voltage_delay_test.cpp`, `plugins/latency_notes_cv_test.cpp`, `vcv/vcv_scenarios_test.cpp` |
| CV-7 | `engine/cv_output_test.cpp`, `engine/midi_clock_test.cpp`, `engine/pitch_gate_output_test.cpp` |
| CV-10 | `app/chain_devices_test.cpp`, `engine/pitch_gate_device_test.cpp`, `engine/pitch_gate_output_test.cpp` |
| CV-11 | `app/chain_devices_test.cpp`, `engine/pitch_gate_device_test.cpp`, `engine/pitch_gate_output_test.cpp` |
| CV-12 | `app/chain_devices_test.cpp`, `engine/pitch_gate_device_test.cpp`, `engine/pitch_gate_output_test.cpp` |
| CV-13 | `engine/pitch_gate_device_test.cpp`, `engine/pitch_gate_output_test.cpp`, `engine/voice_allocation_test.cpp` |
| CV-14 | `app/chain_devices_test.cpp`, `engine/pitch_gate_device_test.cpp`, `engine/pitch_gate_output_test.cpp` |
| CV-15 | `app/chain_devices_test.cpp`, `engine/voice_allocation_test.cpp` |
| CV-16 | `engine/pitch_gate_output_test.cpp`, `engine/voice_allocation_test.cpp` |
| CV-17 | `app/modulation_model_test.cpp`, `engine/voice_modulation_document_test.cpp`, `engine/voice_modulation_test.cpp` |
| CV-20 | `app/chain_devices_test.cpp`, `engine/cv_modulation_test.cpp`, `engine/modulation_document_test.cpp` |
| CV-21 | `app/chain_devices_test.cpp`, `engine/cv_output_test.cpp`, `engine/project_file_test.cpp` |
| CV-30 | `app/chain_devices_test.cpp`, `engine/clock_output_test.cpp`, `engine/project_file_test.cpp` |
| CV-31 | `app/chain_devices_test.cpp`, `engine/clock_output_test.cpp`, `engine/project_file_test.cpp` |
| CV-32 | `app/chain_devices_test.cpp`, `engine/clock_output_test.cpp`, `vcv/vcv_scenarios_test.cpp` |
| CV-33 | `engine/clock_output_test.cpp`, `vcv/vcv_scenarios_test.cpp` |
| SYNC-1 | `app/jack_client_test.cpp`, `app/midi_port_settings_test.cpp`, `engine/midi_clock_test.cpp` |
| SYNC-2 | `engine/midi_clock_test.cpp`, `plugins/latency_notes_cv_test.cpp` |
| SYNC-3 | `app/midi_port_settings_model_test.cpp`, `app/midi_port_settings_test.cpp`, `engine/midi_port_offset_test.cpp` |
| SYNC-4 | `app/midi_port_settings_model_test.cpp`, `app/midi_port_settings_test.cpp`, `engine/live_midi_input_test.cpp` |
| SYNC-5 | `app/midi_port_settings_model_test.cpp`, `app/midi_port_settings_test.cpp`, `engine/clock_source_test.cpp` |
| SYNC-6 | `app/chain_devices_test.cpp`, `app/jack_client_test.cpp`, `engine/midi_playback_test.cpp` |
| SYNC-10 | `app/jack_client_test.cpp`, `engine/clock_source_test.cpp`, `engine/clock_tempo_test.cpp` |
| SYNC-11 | `engine/clock_source_test.cpp`, `engine/clock_tempo_test.cpp`, `engine/clock_transport_test.cpp` |
| SYNC-12 | `engine/clock_output_test.cpp`, `engine/clock_transport_test.cpp` |
| SYNC-13 | `app/upkeep_test.cpp`, `engine/clock_transport_test.cpp` |

## [Projects, saving and undo](08-project.md)

| Requirement | Checked by |
|---|---|
| PRJ-1 | `app/project_session_test.cpp`, `engine/project_file_test.cpp` |
| PRJ-2 | `app/unsaved_changes_guard_test.cpp`, `engine/modulation_document_test.cpp`, `engine/project_file_test.cpp`, `engine/project_contents_test.cpp` |
| PRJ-3 | `app/media_relink_test.cpp`, `engine/modulation_document_test.cpp`, `engine/project_file_test.cpp` |
| PRJ-4 | `engine/collect_test.cpp`, `engine/media_test.cpp`, `engine/path_text_test.cpp` |
| PRJ-5 | `app/audio_settings_test.cpp`, `app/chain_devices_test.cpp`, `engine/project_file_test.cpp` |
| PRJ-10 | `app/unsaved_changes_guard_test.cpp`, `engine/durable_file_test.cpp`, `engine/project_file_test.cpp` |
| PRJ-11 | `app/project_session_test.cpp`, `app/unsaved_changes_guard_test.cpp`, `engine/project_file_test.cpp` |
| PRJ-57 | `app/recent_projects_test.cpp`, `ui/project_files_test.cpp` |
| PRJ-58 | `app/project_session_test.cpp`, `ui/project_files_test.cpp` |
| PRJ-12 | `app/grid_model_test.cpp`, `app/media_relink_test.cpp`, `engine/collect_test.cpp` |
| PRJ-13 | `app/plugin_state_session_test.cpp`, `engine/plugin_state_files_test.cpp`, `plugins/plugin_state_test.cpp` |
| PRJ-20 | `app/project_session_test.cpp`, `app/unsaved_changes_guard_test.cpp`, `engine/autosave_test.cpp` |
| PRJ-21 | `app/project_session_test.cpp`, `app/unsaved_changes_guard_test.cpp`, `engine/autosave_test.cpp` |
| PRJ-22 | `app/plugin_crash_test.cpp`, `app/plugin_state_session_test.cpp`, `app/project_session_test.cpp` |
| PRJ-30 | `app/project_editor_test.cpp`, `app/undo_history_test.cpp`, `app/undo_test.cpp`, `engine/project_contents_test.cpp` |
| PRJ-31 | `app/history_model_test.cpp`, `app/undo_test.cpp`, `engine/project_snapshot_test.cpp`, `engine/project_contents_test.cpp` |
| PRJ-32 | `app/history_model_test.cpp`, `app/undo_history_test.cpp` |

## [Modulation and the LFO](09-modulation.md)

| Requirement | Checked by |
|---|---|
| MOD-1 | `engine/cv_modulation_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_playback_test.cpp` |
| MOD-2 | `engine/destination_values_test.cpp`, `plugins/acceptance_test.cpp`, `plugins/parameter_modulation_test.cpp` |
| MOD-3 | `app/modulation_model_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp` |
| MOD-4 | `app/modulation_model_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp` |
| MOD-5 | `app/chain_devices_test.cpp`, `app/modulation_model_test.cpp`, `engine/modulation_document_test.cpp` |
| MOD-6 | `app/chain_devices_test.cpp`, `app/control_modulation_test.cpp`, `app/modulation_model_test.cpp`, `engine/modulation_playback_test.cpp` |
| MOD-7 | `app/modulation_model_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp` |
| MOD-8 | `engine/destination_values_test.cpp`, `engine/modulation_playback_test.cpp`, `plugins/parameter_modulation_test.cpp` |
| MOD-9 | `engine/modulation_document_test.cpp`, `engine/modulation_playback_test.cpp` |
| MOD-16 | `app/modulation_model_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp` |
| MOD-10 | `app/modulation_model_test.cpp`, `engine/modulation_document_test.cpp`, `engine/modulation_playback_test.cpp` |
| MOD-11 | `app/modulation_model_test.cpp`, `engine/modulation_document_test.cpp`, `engine/modulation_playback_test.cpp` |
| MOD-12 | `app/control_modulation_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp`, `plugins/parameter_modulation_test.cpp` |
| MOD-13 | `engine/cv_modulation_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_playback_test.cpp` |
| MOD-14 | `engine/destination_values_test.cpp`, `plugins/latency_compensation_test.cpp`, `plugins/latency_notes_cv_test.cpp` |
| MOD-15 | `engine/destination_values_test.cpp`, `engine/modulation_playback_test.cpp` |
| LFO-1 | `app/modulation_model_test.cpp`, `engine/modulation_document_test.cpp`, `engine/modulation_playback_test.cpp` |
| LFO-2 | `engine/destination_values_test.cpp`, `engine/lfo_test.cpp`, `engine/modulation_document_test.cpp` |
| LFO-3 | `app/modulation_model_test.cpp`, `engine/cv_lfo_test.cpp`, `engine/modulation_document_test.cpp` |
| LFO-4 | `app/modulation_model_test.cpp`, `engine/lfo_test.cpp`, `engine/modulation_document_test.cpp` |
| LFO-5 | `app/modulation_model_test.cpp`, `engine/cv_lfo_test.cpp`, `engine/lfo_test.cpp` |
| LFO-6 | `app/modulation_model_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp` |
| LFO-7 | `engine/cv_lfo_test.cpp`, `engine/modulation_document_test.cpp`, `engine/modulation_playback_test.cpp` |
| LFO-8 | `app/modulation_model_test.cpp`, `engine/cv_lfo_test.cpp`, `engine/modulation_playback_test.cpp` |
| LFO-9 | `app/modulation_model_test.cpp`, `engine/cv_lfo_test.cpp`, `engine/modulation_document_test.cpp` |

## [The milestone 1 user interface](10-ui.md)

| Requirement | Checked by |
|---|---|
| UI-2 | `app/grid_model_test.cpp`, `engine/musical_time_test.cpp` |
| UI-3 | `app/grid_layout_test.cpp`, `app/grid_model_test.cpp`, `engine/track_launch_test.cpp` |
| UI-4 | `app/chain_devices_test.cpp`, `app/chain_model_test.cpp`, `app/clip_region_test.cpp` |
| UI-5 | `app/chain_devices_test.cpp`, `app/modulation_model_test.cpp` |
| UI-10 | `app/app_preferences_test.cpp`, `app/plugin_settings_model_test.cpp`, `app/project_session_test.cpp` |
| UI-20 | `app/chain_model_test.cpp`, `app/grid_model_test.cpp`, `app/unsaved_changes_guard_test.cpp` |
| UI-21 | `app/chain_devices_test.cpp`, `app/clip_region_test.cpp`, `app/control_model_test.cpp`, `ui/chain_view_test.cpp` |
| UI-22 | `app/plugin_catalog_test.cpp`, `app/plugin_manager_test.cpp`, `app/status_model_test.cpp` |
| UI-23 | `ui/main_window_test.cpp` |

## [Milestone 1 acceptance](11-acceptance.md)

| Requirement | Checked by |
|---|---|
| TEST-1 | By design: every test under `tests/engine/` is one, and CI runs them on all three platforms. |
| TEST-2 | `engine/cv_modulation_test.cpp`, `engine/loopback_device_test.cpp`, `engine/midi_playback_test.cpp` |
| TEST-3 | `vcv/vcv_rack_test.cpp`, `vcv/vcv_scenarios_test.cpp` |
| TEST-4 | By hand, with [the procedure for the UltraLite mk3](../../hardware/ultralite-mk3.md); its steps against a simulated output: `engine/pitch_gate_output_test.cpp` |
| TEST-5 | `plugins/instrument_playback_test.cpp`, `plugins/parameter_modulation_test.cpp`, `plugins/sandbox_test.cpp` |
