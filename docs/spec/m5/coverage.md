# What checks each requirement of milestone 5

As for [milestone 4](../m4/coverage.md): each requirement and each [scenario](11-acceptance.md#scenarios), with the files that test it, under ``, or what does where no test can tell. What is not built yet names the [ticket](tickets.md) that will build it, and that ticket puts its tests here.

`cmake/check_requirement_coverage.cmake` fails if a requirement or scenario has no row, if a row names a file without a test tagged for it, or if a row is for something the spec does not have. Milestone 5 is accepted once no row says *Not built yet*.

## Controllers, cue and crossfader

| Requirement | Checked by |
|---|---|
| MAP-1 | `engine/controller_mapping_test.cpp`, `engine/controller_playback_test.cpp`, `app/midi_port_settings_test.cpp`; the switch in `ui/settings_window_test.cpp` |
| MAP-2 | `engine/controller_mapping_test.cpp`, `engine/controller_playback_test.cpp`, `engine/pad_mapping_test.cpp`, `app/controller_map_model_test.cpp`, `ui/controller_map_test.cpp` |
| MAP-3 | `app/controller_map_model_test.cpp`, `ui/controller_map_test.cpp` |
| MAP-4 | `engine/controller_mapping_test.cpp`, `app/command_mappings_test.cpp`, `ui/recording_test.cpp` |
| MAP-5 | `engine/controller_playback_test.cpp`, `app/perform_model_test.cpp` |
| MAP-6 | `engine/pick_up_test.cpp`, `engine/controller_playback_test.cpp` |
| MAP-7 | `engine/pick_up_test.cpp`, `engine/controller_playback_test.cpp`, `app/controller_map_model_test.cpp` |
| MAP-8 | `engine/pick_up_test.cpp`, `engine/controller_playback_test.cpp`. `app/controller_map_model_test.cpp`, `ui/controller_map_test.cpp` |
| MAP-9 | `engine/control_trigger_test.cpp`, `app/command_mappings_test.cpp`, `app/grid_model_test.cpp`, `ui/recording_test.cpp`, `app/app_commands_test.cpp` |
| MAP-10 | `engine/controller_playback_test.cpp`, `engine/cv_control_test.cpp`, `engine/control_trigger_test.cpp`, `engine/block_cuts_test.cpp` |
| MAP-11 | `app/controller_map_model_test.cpp`, `ui/controller_map_test.cpp` |
| MAP-12 | `app/controller_map_model_test.cpp`, `ui/controller_map_test.cpp` |
| GRID-80 | `engine/pad_mapping_test.cpp`, `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-81 | `engine/pad_mapping_test.cpp`, `ui/clip_view_test.cpp` |
| GRID-82 | `engine/pad_mapping_test.cpp` |
| MAP-13 | `app/controller_answers_test.cpp`, `app/midi_port_settings_test.cpp`, `app/midi_port_settings_model_test.cpp`, `ui/settings_window_test.cpp`, `app/app_commands_test.cpp` |
| MAP-14 | `app/controller_answers_test.cpp` |
| MAP-15 | `engine/pad_mapping_test.cpp`, `app/controller_switches_test.cpp`, `app/controller_map_model_test.cpp`, `app/controller_answers_test.cpp`, `ui/controller_map_test.cpp` |
| MAP-16 | `app/tap_tempo_test.cpp`, `app/controller_switches_test.cpp`, `ui/controller_map_test.cpp` |
| CUE-1 | `engine/cue_playback_test.cpp`, `app/audio_settings_test.cpp`, `ui/settings_window_test.cpp` |
| CUE-2 | `engine/cue_playback_test.cpp` |
| CUE-3 | `engine/cue_playback_test.cpp`, `app/audio_settings_test.cpp`; the browser's preview in `engine/sound_preview_test.cpp` |
| CUE-4 | `plugins/send_latency_test.cpp` |
| XFD-1 | `engine/crossfader_test.cpp` |
| XFD-2 | `engine/crossfader_test.cpp` |
| XFD-3 | `engine/crossfader_test.cpp` |

## Working on notes, and grooves

| Requirement | Checked by |
|---|---|
| NOTE-1 | `engine/note_tools_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-2 | `engine/note_tools_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-3 | `engine/note_tools_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-4 | `engine/note_tools_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-5 | `engine/note_transforms_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-6 | `engine/note_odds_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-7 | `engine/note_odds_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-8 | `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-9 | `engine/note_transforms_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-10 | `engine/note_makers_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| NOTE-11 | `ui/note_editor_test.cpp`, `app/note_editor_model_test.cpp` |
| NOTE-12 | `engine/note_tools_test.cpp`, `app/note_editor_model_test.cpp`, `app/edit_commands_test.cpp`, `ui/note_editor_test.cpp` |
| GRV-1 | `engine/groove_test.cpp` |
| GRV-2 | `engine/groove_test.cpp`, `engine/groove_playback_test.cpp`, `app/note_editor_model_test.cpp`, `app/grooves_model_test.cpp`, `app/clip_model_test.cpp`, `ui/note_editor_test.cpp`, `ui/clip_view_test.cpp` |
| GRV-3 | `engine/groove_test.cpp`, `engine/groove_playback_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| GRV-4 | `engine/groove_playback_test.cpp`, `app/note_editor_model_test.cpp`, `app/grooves_model_test.cpp`, `ui/note_editor_test.cpp` |
| GRV-5 | `engine/groove_playback_test.cpp`, `engine/slices_test.cpp`, `app/note_editor_model_test.cpp`, `ui/note_editor_test.cpp` |
| GRV-6 | `engine/slices_test.cpp`, `app/clip_model_test.cpp`, `app/browser_model_test.cpp`, `ui/clip_view_test.cpp` |
| GRV-7 | `engine/groove_playback_test.cpp` |
| GRV-8 | `app/grooves_model_test.cpp`, `engine/groove_playback_test.cpp`, `ui/note_editor_test.cpp`, `ui/browser_test.cpp` |

## Tunings, and expression for single notes

| Requirement | Checked by |
|---|---|
| SCL-1 | `engine/tuning_test.cpp` |
| SCL-2 | `engine/tuning_test.cpp`, `engine/tuning_playback_test.cpp` |
| SCL-3 | `engine/tuning_test.cpp`, `engine/tuning_playback_test.cpp`, `app/tuning_model_test.cpp`, `ui/tuning_test.cpp` |
| SCL-4 | `engine/tuning_playback_test.cpp` |
| SCL-5 | `plugins/per_note_modulation_test.cpp` |
| SCL-6 | `engine/tuning_playback_test.cpp`, `plugins/per_note_modulation_test.cpp`, `app/tuning_model_test.cpp`, `ui/tuning_test.cpp` |
| SCL-7 | `engine/tuning_playback_test.cpp` |
| SCL-8 | `engine/cv_holding_test.cpp` |
| MPE-1 | `engine/mpe_input_test.cpp`, `app/midi_port_settings_test.cpp`, `app/midi_port_settings_model_test.cpp`, `plugins/mpe_test.cpp`, `ui/settings_window_test.cpp` |
| MPE-2 | `engine/mpe_input_test.cpp`, `engine/note_curves_test.cpp`, `plugins/mpe_test.cpp` |
| MPE-3 | `engine/note_curves_test.cpp`, `engine/consolidate_test.cpp`, `app/record_notes_test.cpp` |
| MPE-4 | `engine/mpe_output_test.cpp`, `app/clip_curves_model_test.cpp`, `ui/note_editor_test.cpp` |
| MPE-5 | `plugins/mpe_test.cpp` |
| MPE-6 | `plugins/mpe_test.cpp` |
| MPE-7 | `engine/expression_cv_test.cpp` |
| MPE-8 | `plugins/mpe_test.cpp` |
| MPE-9 | `engine/mpe_output_test.cpp`, `ui/chain_view_test.cpp`, `ui/settings_window_test.cpp` |

## More effects

| Requirement | Checked by |
|---|---|
| FX-9 | `engine/saturator_effect_test.cpp`, `ui/chain_view_test.cpp` |
| FX-10 | `engine/filter_effect_test.cpp`, `engine/modulation_effects_test.cpp`, `ui/chain_view_test.cpp` |
| LIM-1 | `engine/limiter_effect_test.cpp`, `ui/chain_view_test.cpp` |
| LIM-2 | `engine/limiter_effect_test.cpp`, `ui/chain_view_test.cpp` |
| LIM-3 | `engine/limiter_effect_test.cpp`, `ui/chain_view_test.cpp` |
| GAT-1 | `engine/gate_effect_test.cpp`, `ui/chain_view_test.cpp` |
| GAT-2 | `engine/gate_effect_test.cpp`, `ui/chain_view_test.cpp` |
| GAT-3 | `engine/effect_sidechain_test.cpp`, `app/envelope_model_test.cpp`, `ui/chain_view_test.cpp` |
| SAT-1 | `engine/saturator_effect_test.cpp`, `ui/chain_view_test.cpp` |
| SAT-2 | `engine/saturator_effect_test.cpp`, `ui/chain_view_test.cpp` |
| DST-1 | `engine/saturator_effect_test.cpp`, `ui/chain_view_test.cpp` |
| DST-2 | `engine/saturator_effect_test.cpp`, `ui/chain_view_test.cpp` |
| DST-3 | `engine/saturator_effect_test.cpp`, `ui/chain_view_test.cpp` |
| CHO-1 | `engine/modulation_effects_test.cpp`, `ui/chain_view_test.cpp` |
| PHA-1 | `engine/modulation_effects_test.cpp`, `ui/chain_view_test.cpp` |
| PHA-2 | `engine/modulation_effects_test.cpp` |
| FLA-1 | `engine/modulation_effects_test.cpp`, `ui/chain_view_test.cpp` |
| FLA-2 | `engine/modulation_effects_test.cpp` |

## MIDI effects

| Requirement | Checked by |
|---|---|
| MFX-1 | `engine/midi_effect_document_test.cpp`, `engine/midi_effect_playback_test.cpp`, `engine/note_effects_test.cpp`, `app/chain_model_test.cpp`, `ui/chain_view_test.cpp` |
| MFX-2 | `engine/midi_effect_playback_test.cpp`, `engine/note_effects_test.cpp` |
| MFX-3 | `engine/note_effects_test.cpp` |
| MFX-4 | `engine/midi_effect_playback_test.cpp`, `app/note_editor_model_test.cpp`, `ui/chain_view_test.cpp` |
| MFX-5 | `engine/note_effects_test.cpp` |
| MFX-6 | `engine/midi_effect_playback_test.cpp`, `engine/midi_effect_document_test.cpp`, `app/chain_model_test.cpp`, `ui/chain_view_test.cpp` |
| ARP-1 | `engine/arpeggiator_test.cpp` |
| ARP-2 | `engine/arpeggiator_test.cpp` |
| ARP-3 | `engine/arpeggiator_test.cpp` |
| ARP-4 | `engine/arpeggiator_test.cpp` |
| CHD-1 | `engine/note_changers_test.cpp` |
| SCA-1 | `engine/note_changers_test.cpp` |
| LEN-1 | `engine/note_effects_test.cpp`, `engine/midi_effect_playback_test.cpp` |
| NRN-1 | `engine/note_changers_test.cpp` |
| NRN-2 | `engine/note_changers_test.cpp` |

## Freeze and bounce

| Requirement | Checked by |
|---|---|
| FRZ-1 | `engine/freeze_test.cpp` |
| FRZ-2 | `engine/freeze_test.cpp` |
| FRZ-3 | `engine/freeze_test.cpp` |
| FRZ-4 | `engine/freeze_test.cpp` |
| FRZ-5 | `engine/freeze_test.cpp`, `engine/stretch_ahead_test.cpp` |
| FRZ-6 | `app/freezer_test.cpp`, `engine/freeze_test.cpp`, `engine/track_routes_test.cpp` |
| FRZ-7 | `app/freezer_test.cpp`, `engine/rendered_from_test.cpp` |
| FRZ-8 | `engine/real_time_export_test.cpp` |
| FRZ-9 | `engine/freeze_test.cpp`, `app/freezer_test.cpp` |
| BNC-1 | `engine/bounce_test.cpp`, `app/freezer_test.cpp`, `ui/freeze_test.cpp`, `engine/rendered_from_test.cpp` |
| BNC-2 | `engine/bounce_test.cpp`, `ui/freeze_test.cpp` |
| BNC-3 | `engine/bounce_test.cpp` |
| BNC-4 | `engine/bounce_test.cpp` |

## The browser

| Requirement | Checked by |
|---|---|
| BRW-1 | `app/browser_model_test.cpp`, `ui/browser_test.cpp`, `app/tuning_model_test.cpp` |
| BRW-2 | `app/sound_index_test.cpp`, `engine/audio_file_info_test.cpp` |
| BRW-3 | `app/sound_index_test.cpp`, `app/browser_model_test.cpp` |
| BRW-4 | `app/sound_index_test.cpp` |
| BRW-5 | `app/sound_index_test.cpp`, `engine/audio_file_info_test.cpp`, `app/browser_model_test.cpp`, `ui/browser_test.cpp` |
| BRW-6 | `app/browser_model_test.cpp`, `ui/browser_test.cpp`, `app/tuning_model_test.cpp` |
| BRW-7 | `app/browser_model_test.cpp`, `ui/browser_test.cpp` |
| BRW-8 | `engine/sound_preview_test.cpp`, `app/browser_preview_test.cpp`, `app/main_input_test.cpp`, `ui/browser_test.cpp` |
| BRW-9 | `app/presets_model_test.cpp` |
| BRW-10 | `app/browser_model_test.cpp` |
| BRW-11 | `app/sound_index_test.cpp` |

## Tempo sync, places and recorded voltages

| Requirement | Checked by |
|---|---|
| SYNC-19 | `engine/tempo_sync_test.cpp`, `ui/tempo_sync_test.cpp` |
| SYNC-20 | `engine/shared_beat_test.cpp`, `engine/tempo_sync_test.cpp` |
| SYNC-21 | `engine/shared_beat_test.cpp`, `engine/tempo_sync_test.cpp`, `ui/tempo_sync_test.cpp` |
| SYNC-22 | `engine/shared_beat_test.cpp`, `engine/tempo_sync_test.cpp`, `ui/tempo_sync_test.cpp` |
| SYNC-23 | `app/tempo_sync_model_test.cpp`, `engine/tempo_sync_test.cpp`, `ui/tempo_sync_test.cpp` |
| TLN-14 | `engine/places_test.cpp`, `app/places_model_test.cpp`, `ui/place_flags_test.cpp` |
| TLN-15 | `engine/places_test.cpp`, `ui/place_flags_test.cpp`, `engine/block_cuts_test.cpp` |
| TLN-16 | `app/places_model_test.cpp`, `app/export_model_test.cpp`, `ui/place_flags_test.cpp` |
| TLN-17 | `engine/places_test.cpp`, `app/places_model_test.cpp`, `ui/place_flags_test.cpp`, `engine/block_cuts_test.cpp` |
| REC-40 | `engine/recorded_voltage_test.cpp`, `app/voltage_model_test.cpp`, `ui/cv_view_test.cpp` |
| REC-41 | `app/voltage_model_test.cpp`, `ui/cv_view_test.cpp` |
| REC-42 | `engine/recorded_voltage_test.cpp`, `app/voltage_model_test.cpp`, `ui/chain_view_test.cpp` |
| TOOL-73 | `engine/per_voice_modulation_test.cpp`, `app/cv_patch_model_test.cpp`, `ui/cv_view_test.cpp` |
| TOOL-74 | `engine/per_voice_modulation_test.cpp`, `app/cv_patch_model_test.cpp`, `ui/cv_view_test.cpp` |
| TOOL-75 | `engine/per_voice_modulation_test.cpp` |

## Project and performance

| Requirement | Checked by |
|---|---|
| PRJ-54 | `app/milestone_5_scenarios_test.cpp`, `engine/note_curves_test.cpp` |
| PRJ-55 | `app/milestone_5_scenarios_test.cpp`, `engine/freeze_test.cpp` |
| PRJ-56 | `engine/paste_test.cpp`, `app/clipboard_test.cpp` |
| PERF-21 | The benchmark `controller-mappings` |
| PERF-22 | The benchmark `later-effects` |
| PERF-23 | The benchmark `expressive-notes` |
| PERF-24 | The benchmark `freezing`, `engine/stretch_ahead_test.cpp` |
| PERF-25 | The benchmark `browser-list` |
| PERF-26 | `benchmarks/against_milestone.py`, which compares with milestone 4's engine |

## The window

| Requirement | Checked by |
|---|---|
| UI-158 | `ui/controller_map_test.cpp` |
| UI-159 | `ui/controller_map_test.cpp` |
| UI-160 | `app/strip_layout_test.cpp`, `ui/mixer_view_test.cpp` |
| UI-161 | `ui/note_editor_test.cpp`; *Groove* comes with T17 and T18, Pressure and Slide with T36 |
| UI-162 | `app/chain_model_test.cpp`, `engine/midi_effect_playback_test.cpp`, `ui/chain_view_test.cpp` |
| UI-163 | `app/effect_picture_test.cpp`, `ui/chain_view_test.cpp` |
| UI-164 | `ui/freeze_test.cpp` |
| UI-165 | `app/window_frame_test.cpp`, `ui/browser_test.cpp` |
| UI-166 | `ui/place_flags_test.cpp` |
| UI-167 | `ui/tempo_sync_test.cpp` |
| UI-168 | `app/edit_lock_test.cpp` |
| UI-169 | `app/find_test.cpp`, `app/browser_model_test.cpp`, `ui/find_test.cpp`, `ui/patch_view_test.cpp` |
| UI-171 | `app/waveform_zoom_test.cpp`, `app/waveform_trace_test.cpp`, `app/clip_model_test.cpp`, `ui/clip_view_test.cpp` |
| UI-172 | `app/clip_region_test.cpp`, `app/clip_model_test.cpp`, `ui/clip_view_test.cpp`, `ui/note_editor_test.cpp` |
| UI-173 | `app/grid_model_test.cpp`, `app/clip_model_test.cpp`, `app/edit_commands_test.cpp`, `ui/grid_view_test.cpp` |
| UI-174 | `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| UI-170 | `ui/keyboard_test.cpp`; that each control has a row in `tests/ui/controls.md` is checked with UI-66 |

## Milestone 5 acceptance

| Requirement | Checked by |
|---|---|
| TEST-26 | `engine/controller_playback_test.cpp`, `app/controller_answers_test.cpp`, `plugins/mpe_test.cpp` |
| TEST-27 | `engine/limiter_effect_test.cpp`, `engine/gate_effect_test.cpp`, `engine/saturator_effect_test.cpp`, `engine/modulation_effects_test.cpp` |
| TEST-28 | `plugins/mpe_test.cpp`, `app/record_notes_test.cpp` |
| TEST-29 | `engine/tempo_sync_test.cpp` |
| TEST-30 | `ui/place_flags_test.cpp`, `ui/find_test.cpp`, `ui/patch_view_test.cpp`, `ui/keyboard_test.cpp` |
| TEST-31 | A person: [A set for the stage](../../hardware/a-set-for-the-stage.md) |
| 64 | `app/milestone_5_scenarios_test.cpp` |
| 65 | `app/milestone_5_scenarios_test.cpp` |
| 66 | `engine/milestone_5_scenarios_test.cpp` |
| 67 | `engine/milestone_5_scenarios_test.cpp` |
| 68 | `engine/note_odds_test.cpp` |
| 69 | `plugins/milestone_5_scenarios_test.cpp` |
| 70 | `plugins/milestone_5_scenarios_test.cpp` |
| 71 | `engine/milestone_5_scenarios_test.cpp` |
| 72 | `engine/milestone_5_scenarios_test.cpp` |
| 73 | `plugins/milestone_5_scenarios_test.cpp` |
| 74 | `engine/bounce_test.cpp` |
| 75 | `app/milestone_5_scenarios_test.cpp`; with 100 000 files the benchmark `browser-list` |
| 76 | `engine/tempo_sync_test.cpp` |
| 77 | `app/milestone_5_scenarios_test.cpp` |
| 78 | `app/milestone_5_scenarios_test.cpp` |
| 79 | `app/milestone_5_scenarios_test.cpp` |
| 80 | A person: [A set for the stage](../../hardware/a-set-for-the-stage.md) |

## The Classic Filter

| Requirement | Checked by |
|---|---|
| CLF-1 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-2 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-3 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-4 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-5 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-6 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-7 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-8 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-9 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-10 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-11 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-12 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-13 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-14 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-15 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-16 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-17 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-18 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-19 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| CLF-20 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| PERF-27 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |
| TEST-32 | Not built yet ([#648](https://github.com/nickmarrone/evenflow/issues/648)) |

## The Multiband Compressor

| Requirement | Checked by |
|---|---|
| MBC-1 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-2 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-3 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-4 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-5 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-6 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-7 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-8 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-9 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-10 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-11 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-12 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-13 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-14 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-15 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-16 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| MBC-17 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| PERF-28 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |
| TEST-33 | Not built yet ([#651](https://github.com/nickmarrone/evenflow/issues/651)) |

## The Classic Compressor

| Requirement | Checked by |
|---|---|
| CLC-1 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-2 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-3 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-4 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-5 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-6 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-7 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-8 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-9 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-10 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-11 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-12 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-13 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-14 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-15 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-16 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-17 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-18 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| CLC-19 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| PERF-29 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
| TEST-34 | Not built yet ([#652](https://github.com/nickmarrone/evenflow/issues/652)) |
