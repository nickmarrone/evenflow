# What checks each requirement of milestone 4

As for [milestone 3](../m3/coverage.md): each requirement and each [scenario](10-acceptance.md#scenarios), with the files that test it, under `tests/`, or what does where no test can tell. What is not built yet names the [proposed ticket](tickets.md) that will build it, which becomes the number of an issue, and that ticket puts its tests here.

`cmake/check_requirement_coverage.cmake` fails if a requirement or scenario has no row, if a row names a file without a test tagged for it, or if a row is for something the spec does not have. Milestone 4 is accepted once no row says *Not built yet*.

## Inputs, monitoring and latency

| Requirement | Checked by |
|---|---|
| TRK-31 | `engine/hardware_input_test.cpp`; `engine/track_input_test.cpp`; `ui/mixer_view_test.cpp` |
| TRK-32 | `engine/hardware_input_test.cpp`; `engine/track_input_test.cpp`; `ui/mixer_view_test.cpp` |
| TRK-33 | `app/main_input_test.cpp`; `app/mixer_model_test.cpp`; `app/takes_model_test.cpp`; `ui/mixer_view_test.cpp` |
| IO-7 | `engine/hardware_input_test.cpp` |
| IO-8 | `engine/input_meters_test.cpp`; `app/input_model_test.cpp`; `ui/settings_window_test.cpp` |
| TRK-34 | `engine/hardware_input_test.cpp`; `engine/track_input_test.cpp`; `ui/mixer_view_test.cpp` |
| TRK-35 | `engine/live_midi_input_test.cpp` |
| TRK-36 | `engine/hardware_input_test.cpp` |
| TRK-37 | `engine/hardware_input_test.cpp`; `engine/live_midi_input_test.cpp`; `app/input_model_test.cpp`; `ui/recording_test.cpp` |
| TRK-38 | `engine/hardware_input_test.cpp` |
| TRK-39 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| LAT-6 | `app/round_trip_test.cpp`, `app/audio_session_test.cpp`, `app/audio_settings_test.cpp`, `app/jack_client_test.cpp`, `ui/settings_window_test.cpp` |
| LAT-7 | `app/round_trip_test.cpp`, `app/audio_settings_test.cpp`, `ui/settings_window_test.cpp`; by hand: with a cable on a real interface |
| LAT-8 | `engine/live_latency_test.cpp`, `engine/delay_line_test.cpp`, `app/held_back_text_test.cpp`, `ui/mixer_view_test.cpp` |
| LAT-9 | `engine/outboard_test.cpp`, `app/audio_gear_test.cpp`, `ui/settings_window_test.cpp` |
| LAT-10 | `engine/outboard_test.cpp`, `app/audio_gear_test.cpp` |
| LAT-11 | `engine/outboard_test.cpp` |
| SYNC-16 | `engine/outboard_test.cpp` |
| MID-41 | `engine/live_midi_input_test.cpp`; `plugins/instrument_playback_test.cpp` |
| MID-42 | `engine/pitch_gate_output_test.cpp`; `plugins/instrument_playback_test.cpp` |
| CV-34 | `engine/pitch_gate_output_test.cpp` |

## Recording

| Requirement | Checked by |
|---|---|
| REC-10 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| REC-11 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| REC-12 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp`, `plugins/record_sound_latency_test.cpp` |
| REC-13 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp`, `engine/project_file_test.cpp`, `ui/mixer_view_test.cpp`, `ui/chain_view_test.cpp` |
| REC-14 | `app/record_sound_test.cpp`, `engine/stretch_test.cpp` |
| REC-15 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| REC-16 | `app/record_sound_test.cpp` |
| REC-17 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| REC-18 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| REC-19 | `app/count_in_test.cpp`, `ui/recording_test.cpp` |
| REC-20 | `app/count_in_test.cpp`, `app/record_notes_test.cpp` |
| REC-21 | `app/count_in_test.cpp`, `app/record_notes_test.cpp`, `ui/recording_test.cpp`, `app/loop_takes_test.cpp` |
| REC-22 | `app/loop_takes_test.cpp` |
| GRID-72 | `app/slot_recording_test.cpp`; `ui/recording_test.cpp` |
| GRID-73 | `app/slot_recording_test.cpp`; `ui/recording_test.cpp` |
| GRID-74 | `app/slot_recording_test.cpp` |
| GRID-75 | `app/slot_recording_test.cpp`; `ui/recording_test.cpp` |
| GRID-76 | `app/slot_notes_test.cpp`; `ui/recording_test.cpp` |
| GRID-77 | `app/slot_recording_test.cpp`; `ui/recording_test.cpp` |
| GRID-78 | `app/slot_recording_test.cpp` |
| GRID-79 | `app/slot_recording_test.cpp` |
| REC-23 | `app/record_notes_test.cpp` |
| REC-24 | `app/record_notes_test.cpp`, `app/loop_takes_test.cpp` |
| REC-25 | `app/record_notes_test.cpp`, `app/loop_takes_test.cpp` |
| MID-43 | `engine/controller_curve_test.cpp`; `app/record_notes_test.cpp`; `app/clip_curves_model_test.cpp` |
| MID-44 | `engine/controller_curve_test.cpp`; `engine/pitch_gate_output_test.cpp` |
| MID-45 | `engine/controller_curve_test.cpp` |
| REC-26 | `engine/sound_recorder_test.cpp`; `app/record_sound_test.cpp` |
| REC-27 | `app/record_sound_test.cpp` |
| REC-28 | `app/recording_survives_test.cpp`; `app/recording_killed_test.cpp`; `ui/recording_test.cpp` |
| REC-29 | `engine/sound_recorder_test.cpp`; the `rtsan` job |
| REC-30 | `engine/sound_recorder_test.cpp`; what the status bar says by UI-146 |
| REC-31 | `engine/sound_recorder_test.cpp`; `app/input_model_test.cpp` |
| REC-32 | `app/record_sound_test.cpp`; `app/input_model_test.cpp`; `ui/recording_test.cpp` |
| REC-33 | `app/record_sound_test.cpp` |
| REC-34 | `app/recording_killed_test.cpp`; `app/recording_survives_test.cpp` |
| REC-35 | `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| REC-36 | `app/record_sound_test.cpp` |
| REC-37 | `app/record_sound_test.cpp` |
| REC-38 | `engine/sound_memory_test.cpp`; `app/kept_model_test.cpp`; `app/app_preferences_test.cpp`; `ui/recording_test.cpp` |
| REC-39 | `engine/sound_memory_test.cpp`; `app/kept_model_test.cpp`; `ui/recording_test.cpp` |

## Takes

| Requirement | Checked by |
|---|---|
| TAKE-1 | `engine/takes_test.cpp`, `app/record_sound_test.cpp`, `app/record_notes_test.cpp` |
| TAKE-2 | `engine/takes_test.cpp`, `engine/timeline_edit_test.cpp` |
| TAKE-3 | `app/loop_takes_test.cpp` |
| TAKE-4 | `engine/takes_test.cpp`, `engine/timeline_edit_test.cpp`, `app/record_sound_test.cpp` |
| TAKE-5 | `engine/takes_test.cpp`, `app/takes_model_test.cpp`, `ui/take_rows_test.cpp` |
| TAKE-6 | `engine/takes_test.cpp` |
| TAKE-7 | `app/takes_model_test.cpp`, `ui/take_rows_test.cpp` |
| TAKE-8 | `app/takes_model_test.cpp`, `ui/take_rows_test.cpp` |
| TAKE-9 | `engine/takes_test.cpp`, `engine/timeline_edit_test.cpp` |
| TAKE-10 | `engine/takes_test.cpp`, `app/takes_model_test.cpp`, `ui/take_rows_test.cpp` |
| TAKE-11 | `engine/takes_test.cpp`, `engine/timeline_edit_test.cpp` |
| TAKE-12 | `engine/takes_test.cpp` |

## Playing from the disk

| Requirement | Checked by |
|---|---|
| DSK-1 | `engine/from_disk_test.cpp`; `engine/disk_sound_test.cpp`; `app/app_preferences_test.cpp` |
| DSK-2 | `engine/from_disk_test.cpp` |
| DSK-3 | `engine/from_disk_test.cpp` |
| DSK-4 | `engine/from_disk_test.cpp`; `engine/disk_sound_test.cpp` |
| DSK-5 | `engine/from_disk_test.cpp`; `app/status_model_test.cpp` |
| DSK-6 | `engine/from_disk_test.cpp` |
| DSK-7 | `engine/from_disk_test.cpp`; `app/project_session_test.cpp` |
| DSK-8 | `engine/from_disk_test.cpp` |
| TLN-13 | `engine/from_disk_test.cpp` |

## Transients, tempo and Slices

| Requirement | Checked by |
|---|---|
| AUD-51 | `engine/transients_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-52 | `engine/transients_test.cpp` |
| AUD-53 | `engine/transients_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-54 | `engine/beats_test.cpp`; `app/clip_model_test.cpp` |
| AUD-55 | `engine/beats_test.cpp` |
| AUD-56 | `engine/beats_test.cpp` |
| AUD-57 | `engine/beats_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-58 | `engine/beats_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-59 | `engine/beats_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-60 | `engine/beats_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-61 | `engine/slices_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-62 | `engine/slices_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-63 | `engine/slices_test.cpp`; `app/clip_model_test.cpp`; `ui/clip_view_test.cpp` |
| AUD-64 | `engine/slices_test.cpp` |
| AUD-65 | `engine/slices_test.cpp`; `engine/from_disk_test.cpp`; `app/clip_model_test.cpp` |
| AUD-66 | `engine/slices_test.cpp` |
| AUD-67 | `app/clip_model_test.cpp` |

## Hardware Instruments and Hardware Effects

| Requirement | Checked by |
|---|---|
| HWD-1 | `engine/hardware_instrument_test.cpp`, `app/hardware_device_test.cpp`, `ui/chain_view_test.cpp` |
| HWD-2 | `engine/hardware_instrument_test.cpp`, `app/hardware_device_test.cpp`, `ui/chain_view_test.cpp` |
| HWD-3 | `engine/hardware_instrument_test.cpp` |
| HWD-4 | `engine/hardware_effect_test.cpp`, `app/hardware_device_test.cpp`, `ui/chain_view_test.cpp` |
| HWD-5 | `app/hardware_device_test.cpp`, `ui/chain_view_test.cpp` |
| HWD-6 | `engine/hardware_effect_test.cpp` |
| HWD-7 | `engine/hardware_effect_test.cpp`, `engine/hardware_instrument_test.cpp` |
| HWD-8 | `app/control_model_test.cpp`, `engine/hardware_effect_test.cpp`, `engine/hardware_instrument_test.cpp`, `app/hardware_device_test.cpp`, `ui/chain_view_test.cpp` |
| HWD-9 | `engine/hardware_instrument_test.cpp` |
| HWD-10 | `engine/hardware_effect_test.cpp`, `engine/hardware_instrument_test.cpp`, `app/hardware_device_test.cpp` |
| HWD-11 | `engine/hardware_effect_test.cpp`, `engine/hardware_instrument_test.cpp`, `app/hardware_device_test.cpp` |
| HWD-12 | `engine/hardware_effect_test.cpp`, `engine/hardware_instrument_test.cpp`, `app/hardware_device_test.cpp` |
| EXP-17 | `ui/export_window_test.cpp`, `engine/real_time_export_test.cpp`, `app/export_model_test.cpp` |
| EXP-18 | `ui/export_window_test.cpp`, `engine/real_time_export_test.cpp`, `app/export_model_test.cpp` |
| EXP-19 | `ui/export_window_test.cpp`, `engine/real_time_export_test.cpp`, `app/export_model_test.cpp` |
| EXP-20 | `engine/real_time_export_test.cpp`, `app/export_model_test.cpp`, `ui/export_window_test.cpp` |
| EXP-21 | `engine/real_time_export_test.cpp` |

## The oscillator tuner

| Requirement | Checked by |
|---|---|
| TUN-1 | `ui/tuner_window_test.cpp` |
| TUN-2 | `ui/tuner_window_test.cpp` |
| TUN-3 | `app/voice_tuner_test.cpp` |
| TUN-4 | `engine/heard_pitch_test.cpp` |
| TUN-5 | `app/voice_tuner_test.cpp` |
| TUN-6 | `app/voice_tuner_test.cpp`. That the user is asked to mute the others comes with #509 |
| TUN-7 | `ui/tuner_window_test.cpp` |
| TUN-8 | `engine/pitch_gate_output_test.cpp` |
| TUN-9 | `app/voice_tuner_test.cpp`; `vcv/vcv_scenarios_test.cpp` |
| TUN-10 | `engine/pitch_gate_output_test.cpp`; `engine/project_file_test.cpp`; `app/audio_settings_test.cpp`; `app/chain_devices_test.cpp`; `ui/chain_view_test.cpp` |
| TUN-11 | `app/voice_tuner_test.cpp`; `ui/tuner_window_test.cpp` |
| TUN-12 | `app/voice_tuner_test.cpp` |
| TUN-13 | `app/voice_tuner_test.cpp` |
| CV-35 | `engine/pitch_gate_output_test.cpp`; `ui/settings_window_test.cpp`; `app/voice_tuner_test.cpp` |

## Project and performance

| Requirement | Checked by |
|---|---|
| PRJ-48 | `app/count_in_test.cpp`; `app/milestone_4_scenarios_test.cpp` |
| PRJ-49 | `engine/takes_test.cpp`; `engine/controller_curve_test.cpp` |
| PRJ-50 | `engine/recording_list_test.cpp`; `app/recording_survives_test.cpp`; `ui/recording_test.cpp` |
| PRJ-51 | `app/unused_files_model_test.cpp`; `ui/project_files_test.cpp` |
| PRJ-52 | `app/unsaved_changes_guard_test.cpp` |
| PRJ-53 | `engine/from_disk_test.cpp` |
| PERF-14 | The benchmark `recorded-inputs` |
| PERF-15 | The benchmark `from-the-disk` |
| PERF-16 | The benchmark `sound-in-memory` |
| PERF-17 | The benchmark `found-transients` |
| PERF-18 | The benchmark `slices` |
| PERF-19 | `benchmarks/against_milestone.py`, which compares with milestone 3's engine |

## The window

| Requirement | Checked by |
|---|---|
| UI-140 | `app/input_model_test.cpp`; `ui/recording_test.cpp` |
| UI-141 | `app/input_model_test.cpp`; `ui/recording_test.cpp` |
| UI-142 | `ui/mixer_view_test.cpp`; `ui/recording_test.cpp` |
| UI-143 | `ui/recording_test.cpp` |
| UI-144 | `app/input_model_test.cpp`; `app/slot_recording_test.cpp`; `ui/recording_test.cpp` |
| UI-145 | `ui/recording_test.cpp`; `ui/transport_bar_test.cpp` |
| UI-146 | `app/input_model_test.cpp`; `ui/recording_test.cpp` |
| UI-147 | `app/takes_model_test.cpp`, `ui/take_rows_test.cpp` |
| UI-148 | `ui/take_rows_test.cpp` |
| UI-149 | `ui/clip_view_test.cpp` |
| UI-150 | `app/clip_curves_model_test.cpp`; `ui/note_editor_test.cpp` |
| UI-151 | `ui/tuner_window_test.cpp`, `app/hardware_device_test.cpp`, `ui/chain_view_test.cpp` |
| UI-152 | `ui/settings_window_test.cpp` |
| UI-153 | `ui/take_rows_test.cpp`; `app/slot_recording_test.cpp` |
| UI-154 | `app/takes_model_test.cpp`; `app/kept_model_test.cpp`; `app/slot_recording_test.cpp` |
| UI-155 | `app/find_test.cpp`; `ui/take_rows_test.cpp`; `ui/patch_view_test.cpp` |
| UI-156 | `ui/recording_test.cpp`; `ui/take_rows_test.cpp`; `ui/clip_view_test.cpp`; `app/input_model_test.cpp` |
| UI-157 | `ui/recording_test.cpp` |

## CV

| Requirement | Checked by |
|---|---|
| TOOL-42 | `engine/cv_graph_test.cpp`; in a Project `engine/modulation_document_test.cpp` and `engine/destination_values_test.cpp`. Not built yet, the control for the limit: #539 |
| TOOL-43 | `engine/cv_lfo_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp`. Not built yet, choosing it in the window: #539 |
| TOOL-44 | `engine/cv_control_test.cpp`, `engine/destination_values_test.cpp` |
| TOOL-45 | `engine/destination_values_test.cpp`; `engine/modulation_document_test.cpp`. Not built yet in the window: #539 |
| TOOL-3 | `engine/cv_graph_test.cpp`; `engine/cv_trigger_test.cpp` |
| TOOL-38 | `engine/cv_graph_test.cpp`; in a Project `engine/destination_values_test.cpp` |
| TOOL-39 | `engine/cv_graph_test.cpp`; `engine/cv_follower_test.cpp`; `engine/cv_random_test.cpp` |
| TOOL-40 | `engine/cv_follower_test.cpp` |
| TOOL-46 | `app/window_controls_test.cpp`; `ui/left_panel_test.cpp` |
| TOOL-1 | `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp` |
| TOOL-2 | `engine/cv_graph_test.cpp`, `engine/destination_values_test.cpp`, `app/modulation_model_test.cpp` |
| TOOL-4 | `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp`, `app/modulation_model_test.cpp` |
| TOOL-5 | `engine/cv_graph_test.cpp`, `engine/attenuverter_test.cpp`, `engine/destination_values_test.cpp`, `app/modulation_model_test.cpp` |
| TOOL-6 | `engine/per_voice_modulation_test.cpp` |
| TOOL-7 | `engine/cv_random_test.cpp`, `engine/cv_chance_test.cpp`, `engine/cv_holding_test.cpp` |
| TOOL-47 | `engine/modulator_trigger_test.cpp`, `engine/envelope_document_test.cpp`, `engine/envelope_playback_test.cpp`; `app/envelope_model_test.cpp`. The jacks in the window: #539 |
| TOOL-48 | `engine/notes_cable_test.cpp`. Not built yet, joining them in the window: #539 |
| TOOL-49 | `engine/notes_cable_test.cpp`; `plugins/instrument_stack_playback_test.cpp` |
| TOOL-50 | `engine/notes_cable_test.cpp`. Not built yet, its look and the switch: #539 |
| TOOL-51 | `engine/cv_notes_test.cpp`, `engine/notes_from_cv_test.cpp`, `engine/notes_cable_test.cpp`; `plugins/instrument_stack_playback_test.cpp`; `app/control_modulation_test.cpp`. The jacks in the window: #539 |
| TOOL-52 | `engine/notes_from_cv_test.cpp`; `app/record_notes_test.cpp` |
| TOOL-53 | `engine/cv_notes_test.cpp`, `engine/cv_notes_to_cv_test.cpp`; `plugins/per_note_modulation_test.cpp`. Not built yet, what the cable says: #539 |
| TOOL-54 | `engine/cv_notes_to_cv_test.cpp`, `engine/notes_cable_test.cpp`. Not built yet, its card: #540 |
| TOOL-8 | `engine/attenuverter_test.cpp`, `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-9 | `engine/attenuverter_test.cpp`, `engine/modulation_document_test.cpp`. Not built yet, its button: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-37 | `engine/cv_mixing_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-36 | `engine/cv_mixing_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-10 | `engine/cv_mixing_test.cpp`. Not built yet, its card: #540 |
| TOOL-11 | `engine/cv_holding_test.cpp`. Not built yet, its card: #540 |
| TOOL-12 | `engine/cv_holding_test.cpp`, `engine/notes_cable_test.cpp`. Not built yet, its card: #540 |
| TOOL-13 | `engine/cv_mixing_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-14 | `engine/cv_mixing_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-15 | `engine/cv_mixing_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-16 | `engine/cv_chance_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-17 | `engine/cv_chance_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-18 | `engine/cv_chance_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-55 | `engine/gate_sequencer_test.cpp`. Not built yet, its card: #540 |
| TOOL-56 | `engine/gate_sequencer_test.cpp`. Not built yet, its card: #540 |
| TOOL-57 | `engine/gate_sequencer_test.cpp`. Not built yet, its card: #540 |
| TOOL-58 | `engine/gate_sequencer_test.cpp`. Not built yet, its card: #540 |
| TOOL-59 | `engine/gate_sequencer_test.cpp`. Not built yet, its card: #540 |
| TOOL-19 | `engine/cv_holding_test.cpp`. Not built yet, its card: #540 |
| TOOL-20 | `engine/cv_holding_test.cpp`. Not built yet, its card: #540 |
| TOOL-60 | `engine/cv_holding_test.cpp`. Not built yet, its card: #540; the module as the user changed it on 2026-12-25: #557 |
| TOOL-21 | `engine/cv_keyframes_test.cpp`. Not built yet, its card: #540 |
| TOOL-22 | `engine/cv_keyframes_test.cpp`. Not built yet, its card: #540 |
| TOOL-23 | `engine/cv_keyframes_test.cpp`. Not built yet, its card: #540 |
| TOOL-24 | `engine/cv_keyframes_test.cpp`. Not built yet, its card: #540 |
| TOOL-25 | `engine/cv_keyframes_test.cpp`. Not built yet, its card: #540 |
| TOOL-26 | `engine/cv_segments_test.cpp`. Not built yet, its card: #540 |
| TOOL-27 | `engine/cv_segments_test.cpp`. Not built yet, its card: #540 |
| TOOL-28 | `engine/cv_segments_test.cpp`. Not built yet, its card: #540 |
| TOOL-29 | `engine/cv_segments_test.cpp`. Not built yet, its card: #540 |
| TOOL-30 | `engine/cv_segments_test.cpp`. Not built yet, its card: #540 |
| TOOL-31 | `engine/cv_segments_test.cpp`. Not built yet, its card: #540 |
| TOOL-32 | `app/cv_patch_model_test.cpp`. Not built yet, the tab: #540 |
| TOOL-41 | `engine/modulation_document_test.cpp`, `app/cv_patch_model_test.cpp`. Not built yet, the cards: #540 |
| TOOL-33 | `app/cv_patch_model_test.cpp`. Not built yet, the tab: #540 |
| TOOL-34 | `engine/hardware_cv_out_test.cpp`. Not built yet, the card of a CV level: #539 |
| TOOL-35 | Not built yet: #541 |
| TOOL-61 | `engine/scope_feed_test.cpp`, `app/scope_watch_test.cpp`. Not built yet, the panel: #547 |
| TOOL-62 | `engine/scope_feed_test.cpp`, `app/scope_watch_test.cpp`. Not built yet, the panel: #547 |
| TOOL-63 | `app/scope_model_test.cpp`. Not built yet, the panel: #547 |
| TOOL-64 | `app/scope_model_test.cpp`. Not built yet, the panel: #547 |
| TOOL-65 | `engine/scope_feed_test.cpp`, `app/scope_watch_test.cpp`. Not built yet, the panel: #547 |
| TOOL-66 | Not built yet: #558 |
| TOOL-67 | Not built yet: #558 |
| TOOL-68 | Not built yet: #540 |
| TOOL-69 | Not built yet: #540 |
| TOOL-70 | Not built yet: #540 |
| TOOL-71 | Not built yet: #558 |
| CV-36 | `engine/hardware_cv_in_test.cpp`, `app/audio_gear_test.cpp`, `ui/settings_window_test.cpp` |
| CV-37 | `engine/hardware_cv_in_test.cpp` |
| CV-38 | `app/audio_gear_test.cpp`, `ui/settings_window_test.cpp`. The user on their interface: #542 |
| CV-40 | `engine/hardware_cv_in_test.cpp` |
| CV-39 | `engine/hardware_cv_in_test.cpp`. Its name as missing in the window, not built yet: #540 |
| SYNC-17 | `engine/cv_clock_test.cpp`, `app/audio_gear_test.cpp`, `ui/settings_window_test.cpp` |
| SYNC-18 | `engine/cv_clock_test.cpp`, `ui/settings_window_test.cpp` |
| PERF-20 | The benchmark `cv-modules` |

## Acceptance

| Requirement | Checked by |
|---|---|
| TEST-18 | `app/round_trip_test.cpp`, `app/record_sound_test.cpp`, `app/record_notes_test.cpp`, `plugins/record_sound_latency_test.cpp` |
| TEST-19 | `engine/sound_recorder_test.cpp`; `engine/from_disk_test.cpp` |
| TEST-20 | `app/recording_killed_test.cpp`; a power cut is not tried |
| TEST-21 | `engine/transients_test.cpp`; `engine/beats_test.cpp` |
| TEST-22 | `app/voice_tuner_test.cpp`; `vcv/vcv_scenarios_test.cpp` |
| TEST-23 | `ui/recording_test.cpp` |
| TEST-24 | `engine/outboard_test.cpp`; `engine/hardware_instrument_test.cpp`; a person: [An evening with the modular](../../hardware/recording-a-modular.md) |
| TEST-25 | A person, by [the list of what to play](listening.md) |
| 44 | `app/milestone_4_scenarios_test.cpp` |
| 45 | `app/milestone_4_scenarios_test.cpp` |
| 46 | `app/loop_takes_test.cpp`; `ui/take_rows_test.cpp` |
| 47 | `app/count_in_test.cpp` |
| 48 | `app/milestone_4_scenarios_test.cpp` |
| 49 | `app/kept_model_test.cpp` |
| 50 | `engine/sound_recorder_test.cpp` |
| 51 | `app/record_sound_test.cpp`; `app/recording_killed_test.cpp` |
| 52 | `engine/from_disk_test.cpp` |
| 53 | `engine/slices_test.cpp` |
| 54 | `engine/outboard_test.cpp`; `engine/hardware_instrument_test.cpp` |
| 55 | `engine/hardware_instrument_test.cpp`; `engine/hardware_effect_test.cpp` |
| 56 | `engine/real_time_export_test.cpp` |
| 57 | `app/voice_tuner_test.cpp`; `vcv/vcv_scenarios_test.cpp` |
| 58 | `engine/pitch_gate_output_test.cpp` |
| 59 | `app/milestone_4_scenarios_test.cpp` |
| 60 | A person: [An evening with the modular](../../hardware/recording-a-modular.md) |
| 61 | `app/cv_scenarios_test.cpp`. Not built yet, in VCV Rack: #540 |
| 62 | `app/cv_scenarios_test.cpp` |
| 63 | `engine/cv_clock_test.cpp` |
