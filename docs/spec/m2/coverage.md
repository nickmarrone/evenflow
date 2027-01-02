# What checks each requirement of milestone 2

The same list as [milestone 1's](../m1/coverage.md), for each requirement of milestone 2 and each [acceptance scenario](08-acceptance.md#scenarios), with the files that test it, up to three where there are more. Paths are under `tests/`. Where no test can tell, the row says what does.

The CTest `spec.coverage.m2` fails if a requirement or scenario has no row, if a row names a file without a test tagged for it, or if a row is for something the spec does not have.

## Scenarios

`ctest --preset debug -L acceptance` runs them all, with milestone 1's.

| Scenario | Checked by |
|---|---|
| 11 | `plugins/milestone_2_scenarios_test.cpp` |
| 12 | `engine/milestone_2_scenarios_test.cpp` |
| 13 | `engine/milestone_2_scenarios_test.cpp` |
| 14 | `plugins/milestone_2_scenarios_test.cpp` |
| 15 | `plugins/milestone_2_scenarios_test.cpp` |
| 16 | `plugins/milestone_2_scenarios_test.cpp` |
| 17 | `engine/voice_modulation_test.cpp` |
| 18 | `engine/milestone_2_scenarios_test.cpp` |
| 19 | `engine/milestone_2_scenarios_test.cpp` |
| 20 | `engine/milestone_2_scenarios_test.cpp` |
| 21 | `plugins/milestone_2_scenarios_test.cpp` |
| 22 | `engine/milestone_1_project_test.cpp`, `app/milestone_2_project_test.cpp` |
| 23 | `plugins/milestone_2_scenarios_test.cpp` |

## Launching and Next Actions

| Requirement | Checked by |
|---|---|
| GRID-30 | `engine/launch_mode_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-31 | `engine/launch_mode_test.cpp` |
| GRID-32 | `engine/launch_mode_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-33 | `engine/launch_mode_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-34 | `engine/launch_mode_test.cpp` |
| GRID-35 | `engine/launch_mode_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-36 | `engine/legato_test.cpp` |
| GRID-37 | `engine/legato_test.cpp` |
| GRID-40 | `engine/launch_mode_test.cpp`, `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-41 | `engine/launch_mode_test.cpp`, `engine/scene_tempo_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-42 | `engine/launch_mode_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-43 | `app/app_preferences_test.cpp`, `app/grid_model_test.cpp` |
| GRID-44 | `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| GRID-45 | `engine/scene_tempo_test.cpp`, `engine/next_action_test.cpp`, `ui/main_window_test.cpp` |
| GRID-46 | `engine/scene_tempo_test.cpp`, `app/grid_model_test.cpp`, `ui/main_window_test.cpp` |
| GRID-47 | `engine/scene_tempo_test.cpp` |
| TR-13 | `engine/scene_tempo_test.cpp`, `engine/metronome_test.cpp` |
| TR-14 | `engine/stop_all_sound_test.cpp`, `ui/transport_bar_test.cpp` |
| GRID-50 | `engine/nudge_test.cpp`, `ui/clip_view_test.cpp` |
| GRID-51 | `engine/nudge_test.cpp`, `ui/clip_view_test.cpp` |
| GRID-52 | `engine/nudge_test.cpp`, `ui/clip_view_test.cpp` |
| NEXT-1 | `engine/next_action_test.cpp`, `ui/clip_view_test.cpp` |
| NEXT-2 | `engine/next_action_test.cpp` |
| NEXT-3 | `engine/next_action_test.cpp` |
| NEXT-4 | `engine/next_action_test.cpp` |
| NEXT-5 | `engine/next_action_test.cpp` |
| NEXT-6 | `engine/next_action_test.cpp` |
| NEXT-7 | `engine/next_action_test.cpp`, `ui/clip_view_test.cpp` |
| NEXT-8 | `engine/next_action_test.cpp` |
| NEXT-9 | `engine/next_action_test.cpp`, `ui/clip_view_test.cpp` |
| NEXT-10 | `engine/next_action_test.cpp`, `ui/clip_view_test.cpp` |
| NEXT-11 | `engine/next_action_test.cpp`, `ui/clip_view_test.cpp` |
| NEXT-12 | `engine/next_action_test.cpp` |
| NEXT-13 | `engine/next_action_test.cpp` |
| NEXT-14 | `engine/next_action_test.cpp` |

## Groups, Returns, Sends and routing

| Requirement | Checked by |
|---|---|
| GRP-1 | `engine/group_playback_test.cpp`, `engine/group_test.cpp`, `ui/grid_view_test.cpp` |
| GRP-2 | `engine/group_test.cpp`, `engine/track_input_test.cpp`, `ui/grid_view_test.cpp` |
| GRP-3 | `plugins/group_effects_playback_test.cpp`, `engine/group_playback_test.cpp`, `ui/grid_view_test.cpp` |
| GRP-4 | `engine/track_output_playback_test.cpp`, `engine/track_output_test.cpp` |
| GRP-5 | `engine/group_test.cpp`, `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| GRP-6 | `engine/scene_launch_test.cpp`, `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| GRP-7 | `engine/group_test.cpp`, `engine/paste_test.cpp`, `app/grid_model_test.cpp` |
| SEND-1 | `engine/return_playback_test.cpp`, `engine/return_test.cpp`, `ui/grid_view_test.cpp` |
| SEND-2 | `engine/return_playback_test.cpp`, `engine/return_test.cpp`, `ui/mixer_view_test.cpp` |
| SEND-3 | `engine/return_playback_test.cpp`, `engine/return_test.cpp`, `ui/mixer_view_test.cpp` |
| SEND-4 | `engine/return_playback_test.cpp`, `engine/return_test.cpp`, `ui/mixer_view_test.cpp` |
| SEND-5 | `engine/return_playback_test.cpp`, `plugins/send_latency_test.cpp` |
| SEND-6 | `engine/return_playback_test.cpp`, `engine/solo_playback_test.cpp`, `engine/track_input_playback_test.cpp` |
| SEND-7 | `engine/return_playback_test.cpp`, `plugins/send_latency_test.cpp` |
| SIG-5 | `engine/effect_node_test.cpp`, `engine/return_playback_test.cpp`, `plugins/chain_test.cpp` |
| SIG-6 | `engine/clear_sound_test.cpp`, `plugins/instrument_playback_test.cpp`, `ui/chain_view_test.cpp` |
| MIX-10 | `engine/solo_playback_test.cpp`, `engine/track_input_playback_test.cpp`, `engine/track_output_playback_test.cpp` |
| MIX-11 | `engine/solo_playback_test.cpp` |
| MIX-12 | `plugins/plugin_sidechain_test.cpp` |
| MIX-13 | `engine/return_test.cpp`, `engine/solo_playback_test.cpp`, `ui/mixer_view_test.cpp` |
| TRK-20 | `engine/track_output_playback_test.cpp`, `engine/track_output_test.cpp`, `ui/mixer_view_test.cpp` |
| TRK-21 | `engine/track_output_playback_test.cpp` |
| TRK-22 | `engine/track_output_playback_test.cpp`, `engine/track_output_test.cpp`, `ui/mixer_view_test.cpp` |
| TRK-23 | `engine/track_input_playback_test.cpp`, `engine/track_input_test.cpp`, `ui/mixer_view_test.cpp` |
| TRK-24 | `engine/track_input_playback_test.cpp`, `plugins/track_input_latency_test.cpp`, `ui/mixer_view_test.cpp` |
| TRK-25 | `engine/track_input_playback_test.cpp`, `engine/track_input_test.cpp`, `ui/mixer_view_test.cpp` |
| TRK-26 | `engine/track_notes_routing_test.cpp`, `plugins/instrument_playback_test.cpp`, `ui/chain_view_test.cpp` |
| TRK-27 | `engine/track_input_test.cpp`, `engine/track_input_playback_test.cpp`, `ui/chain_view_test.cpp` |
| PLG-60 | `plugins/plugin_outputs_test.cpp`, `engine/track_input_test.cpp`, `ui/mixer_view_test.cpp` |
| PLG-61 | `app/plugin_outputs_model_test.cpp`, `ui/mixer_view_test.cpp` |
| PLG-62 | `app/plugin_outputs_model_test.cpp`, `ui/mixer_view_test.cpp` |
| SIDE-1 | `plugins/plugin_sidechain_test.cpp`, `engine/effect_sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| SIDE-2 | `engine/sidechain_test.cpp`, `plugins/plugin_sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| SIDE-3 | `engine/sidechain_test.cpp`, `engine/effect_sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| SIDE-4 | `engine/effect_sidechain_test.cpp`, `plugins/plugin_sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| SIDE-5 | `plugins/plugin_sidechain_test.cpp`, `app/sidechain_model_test.cpp`, `ui/chain_view_test.cpp` |
| SIDE-6 | `engine/sidechain_test.cpp`, `plugins/plugin_sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| TRK-30 | `engine/latency_plan_test.cpp`, `engine/track_delay_test.cpp`, `engine/midi_delay_test.cpp`, `ui/mixer_view_test.cpp` |
| LAT-4 | `engine/latency_plan_test.cpp`, `plugins/send_latency_test.cpp`, `engine/destination_values_test.cpp`, `plugins/track_input_latency_test.cpp` |
| LAT-5 | `engine/return_playback_test.cpp` |

## Stacks, Layers and Macros

| Requirement | Checked by |
|---|---|
| STK-1 | `plugins/instrument_stack_playback_test.cpp`, `engine/instrument_stack_test.cpp`, `ui/chain_view_test.cpp` |
| STK-2 | `engine/instrument_stack_test.cpp`, `plugins/instrument_stack_playback_test.cpp`, `ui/chain_view_test.cpp` |
| STK-3 | `engine/effect_stack_test.cpp`, `engine/paste_test.cpp`, `app/effect_stack_model_test.cpp` |
| STK-4 | `plugins/chain_test.cpp`, `engine/effect_stack_test.cpp` |
| STK-5 | `engine/effect_stack_test.cpp`, `engine/paste_test.cpp`, `ui/chain_view_test.cpp` |
| STK-10 | `engine/effect_stack_test.cpp`, `app/effect_stack_model_test.cpp`, `ui/chain_view_test.cpp` |
| STK-11 | `engine/effect_stack_test.cpp`, `app/effect_stack_model_test.cpp`, `ui/chain_view_test.cpp` |
| STK-20 | `engine/note_zones_test.cpp`, `plugins/instrument_stack_playback_test.cpp`, `ui/chain_view_test.cpp` |
| STK-21 | `engine/note_zones_test.cpp`, `engine/instrument_stack_test.cpp`, `ui/chain_view_test.cpp` |
| STK-22 | `engine/effect_stack_test.cpp`, `engine/instrument_stack_test.cpp`, `ui/modulation_view_test.cpp` |
| STK-23 | `plugins/instrument_stack_playback_test.cpp` |
| STK-24 | `engine/effect_stack_test.cpp` |
| STK-25 | `engine/effect_stack_test.cpp`, `plugins/instrument_stack_playback_test.cpp` |
| STK-26 | `engine/instrument_stack_test.cpp`, `app/instrument_stack_model_test.cpp`, `ui/modulation_view_test.cpp` |
| MAC-1 | `engine/macro_test.cpp`, `app/macro_model_test.cpp`, `ui/modulation_view_test.cpp` |
| MAC-2 | `engine/macro_test.cpp`, `app/macro_model_test.cpp`, `ui/modulation_view_test.cpp` |
| MAC-3 | `engine/macro_test.cpp`, `app/macro_model_test.cpp`, `ui/modulation_view_test.cpp` |
| MAC-4 | `engine/macro_test.cpp`, `app/macro_model_test.cpp`, `ui/modulation_view_test.cpp` |
| MAC-5 | `engine/macro_test.cpp` |
| MAC-6 | `app/macro_model_test.cpp`, `ui/modulation_view_test.cpp` |
| STK-30 | `engine/stack_modulator_test.cpp`, `app/clipboard_test.cpp`, `ui/modulation_view_test.cpp` |
| STK-31 | `engine/stack_modulator_test.cpp`, `app/clipboard_test.cpp`, `ui/modulation_view_test.cpp` |

## Modulators and per-voice modulation

| Requirement | Checked by |
|---|---|
| MOD-17 | `engine/modulation_document_test.cpp`, `engine/destination_values_test.cpp`, `ui/modulation_view_test.cpp` |
| MOD-18 | `engine/modulation_document_test.cpp`, `engine/paste_test.cpp`, `ui/modulation_view_test.cpp` |
| MOD-19 | `engine/destination_values_test.cpp`, `engine/modulation_document_test.cpp` |
| MOD-20 | `engine/destination_values_test.cpp` |
| MOD-21 | Now a gate that is patched in (TOOL-47): `app/envelope_model_test.cpp`, `ui/modulation_view_test.cpp` |
| MOD-22 | `engine/envelope_playback_test.cpp`, `engine/modulator_trigger_test.cpp` |
| ENV-1 | `engine/envelope_document_test.cpp`, `engine/cv_envelope_test.cpp`, `ui/modulation_view_test.cpp` |
| ENV-2 | `engine/cv_envelope_test.cpp`, `engine/envelope_document_test.cpp`, `ui/modulation_view_test.cpp` |
| ENV-3 | `engine/cv_envelope_test.cpp`, `engine/envelope_document_test.cpp`, `app/envelope_model_test.cpp` |
| ENV-4 | `engine/cv_envelope_test.cpp`, `engine/envelope_document_test.cpp`, `ui/modulation_view_test.cpp` |
| ENV-5 | `engine/cv_envelope_test.cpp`, `app/envelope_model_test.cpp`, `ui/modulation_view_test.cpp` |
| ENV-6 | `engine/cv_envelope_test.cpp`, `engine/modulator_trigger_test.cpp`, `ui/modulation_view_test.cpp` |
| ENV-7 | `engine/modulator_trigger_test.cpp`, `app/envelope_model_test.cpp` |
| FOL-1 | `engine/follower_test.cpp`, `engine/follower_playback_test.cpp`, `ui/modulation_view_test.cpp` |
| FOL-2 | `engine/follower_test.cpp`, `app/follower_model_test.cpp`, `ui/modulation_view_test.cpp` |
| FOL-3 | `engine/follower_test.cpp`, `app/follower_model_test.cpp`, `ui/modulation_view_test.cpp` |
| FOL-4 | `engine/follower_test.cpp`, `app/follower_model_test.cpp`, `ui/modulation_view_test.cpp` |
| FOL-5 | `engine/follower_test.cpp`, `app/follower_model_test.cpp`, `ui/modulation_view_test.cpp` |
| FOL-6 | `engine/follower_test.cpp`, `engine/follower_playback_test.cpp`, `ui/modulation_view_test.cpp` |
| FOL-7 | `engine/follower_playback_test.cpp`, `app/follower_model_test.cpp` |
| FOL-8 | `engine/follower_playback_test.cpp`, `app/follower_model_test.cpp`, `ui/modulation_view_test.cpp` |
| SEQ-1 | `engine/step_sequencer_test.cpp`, `engine/modulation_playback_test.cpp`, `ui/modulation_view_test.cpp` |
| SEQ-2 | `engine/step_sequencer_test.cpp`, `app/sequencer_model_test.cpp`, `ui/modulation_view_test.cpp` |
| SEQ-3 | `engine/cv_step_sequencer_test.cpp`, `engine/modulation_playback_test.cpp` |
| SEQ-4 | `engine/step_sequencer_test.cpp`, `app/sequencer_model_test.cpp`, `ui/modulation_view_test.cpp` |
| SEQ-5 | `engine/step_sequencer_test.cpp`, `app/sequencer_model_test.cpp`, `ui/modulation_view_test.cpp` |
| SEQ-6 | `engine/step_sequencer_test.cpp`, `app/sequencer_model_test.cpp`, `ui/modulation_view_test.cpp` |
| SEQ-7 | `engine/step_sequencer_test.cpp`, `app/sequencer_model_test.cpp`, `ui/modulation_view_test.cpp` |
| RND-1 | `engine/cv_random_test.cpp`, `app/random_model_test.cpp`, `ui/modulation_view_test.cpp` |
| RND-2 | `engine/random_modulator_test.cpp`, `app/random_model_test.cpp`, `ui/modulation_view_test.cpp` |
| RND-3 | `engine/cv_random_test.cpp`, `app/random_model_test.cpp`, `ui/modulation_view_test.cpp` |
| RND-4 | `engine/cv_random_test.cpp`, `app/random_model_test.cpp`, `ui/modulation_view_test.cpp` |
| RND-5 | `engine/cv_random_test.cpp`, `engine/modulation_playback_test.cpp`, `engine/per_voice_modulation_test.cpp` |
| RND-6 | `engine/cv_random_test.cpp` |
| RND-7 | `engine/cv_random_test.cpp` |
| RND-8 | `engine/random_modulator_test.cpp`, `app/random_model_test.cpp`, `engine/modulation_playback_test.cpp`, `ui/modulation_view_test.cpp` |
| VOX-1 | `engine/per_voice_modulation_test.cpp`, `engine/voice_modulation_test.cpp`, `ui/modulation_view_test.cpp` |
| VOX-2 | `engine/per_voice_modulation_test.cpp`, `engine/note_voices_test.cpp`, `ui/modulation_view_test.cpp` |
| VOX-3 | `plugins/per_note_modulation_test.cpp`, `engine/voice_modulation_test.cpp`, `ui/modulation_view_test.cpp` |
| VOX-4 | `engine/per_voice_modulation_test.cpp`, `engine/note_voices_test.cpp`, `plugins/per_note_modulation_test.cpp` |
| VOX-5 | `app/modulation_model_test.cpp`, `ui/modulation_view_test.cpp` |
| VOX-6 | `plugins/per_note_modulation_test.cpp`, `engine/voice_modulation_test.cpp` |
| VOX-7 | `engine/per_voice_modulation_test.cpp`, `plugins/per_note_modulation_test.cpp`, `engine/note_voices_test.cpp` |
| VOX-8 | `engine/note_voices_test.cpp`, `engine/per_voice_modulation_test.cpp` |
| VOX-9 | `plugins/per_note_modulation_test.cpp`, `plugins/instrument_stack_playback_test.cpp` |
| VOX-10 | `engine/note_voices_test.cpp` |

## Devices, presets and plugin panels

| Requirement | Checked by |
|---|---|
| DEV-1 | `plugins/plugin_state_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| DEV-2 | `engine/effect_document_test.cpp` |
| DEV-3 | `engine/preset_test.cpp`, `app/presets_model_test.cpp`, `ui/chain_view_test.cpp` |
| DEV-4 | `engine/preset_test.cpp`, `app/presets_model_test.cpp` |
| DEV-5 | `engine/preset_test.cpp`, `app/presets_model_test.cpp`, `ui/chain_view_test.cpp` |
| DEV-6 | `app/presets_model_test.cpp`, `ui/chain_view_test.cpp` |
| DEV-7 | `engine/built_in_presets_test.cpp`, `app/presets_model_test.cpp`, `ui/chain_view_test.cpp` |
| DEV-8 | `engine/preset_test.cpp`, `app/presets_model_test.cpp` |
| DEV-9 | `engine/devices_test.cpp`, `app/chain_model_test.cpp`, `ui/chain_view_test.cpp` |
| DEV-10 | `app/presets_model_test.cpp`, `app/tuning_model_test.cpp`, `app/audio_settings_test.cpp`, `app/chain_devices_test.cpp`, `ui/chain_view_test.cpp`, `ui/tuning_test.cpp` |
| PLG-70 | `engine/preset_test.cpp`, `app/parameter_panel_model_test.cpp`, `ui/modulation_view_test.cpp` |
| PLG-71 | `app/parameter_panel_model_test.cpp`, `ui/modulation_view_test.cpp` |
| PLG-72 | `engine/preset_test.cpp`, `app/presets_model_test.cpp` |

## Built-in effects

| Requirement | Checked by |
|---|---|
| FX-1 | `engine/effect_playback_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| FX-2 | `engine/effect_playback_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| FX-3 | `engine/eq_effect_test.cpp`, `engine/compressor_effect_test.cpp`, `engine/delay_effect_test.cpp` |
| FX-4 | `engine/effect_document_test.cpp`, `engine/compressor_effect_test.cpp`, `ui/chain_view_test.cpp` |
| FX-5 | `engine/delay_effect_test.cpp`, `engine/effect_node_test.cpp`, `engine/compressor_effect_test.cpp` |
| FX-6 | `engine/effect_playback_test.cpp`, `engine/effect_node_test.cpp`, `ui/chain_view_test.cpp` |
| FX-7 | `engine/compressor_effect_test.cpp` |
| FX-8 | `engine/parametric_eq_picture_test.cpp`, `plugins/plugin_sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| UTL-1 | `engine/utility_effect_test.cpp`, `engine/effect_document_test.cpp` |
| UTL-2 | `engine/utility_effect_test.cpp`, `engine/effect_document_test.cpp` |
| UTL-3 | `engine/utility_effect_test.cpp`, `engine/effect_document_test.cpp` |
| UTL-4 | `engine/utility_effect_test.cpp`, `engine/effect_document_test.cpp` |
| EQ-1 | `engine/eq_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| EQ-2 | `engine/eq_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| EQ-3 | `engine/eq_effect_test.cpp`, `engine/effect_document_test.cpp`, `app/chain_model_test.cpp` |
| EQ-4 | `engine/eq_effect_test.cpp` |
| PEQ-1 | `engine/parametric_eq_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| PEQ-2 | `engine/parametric_eq_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| PEQ-3 | `engine/parametric_eq_effect_test.cpp` |
| PEQ-4 | `engine/effect_document_test.cpp`, `engine/parametric_eq_effect_test.cpp`, `ui/chain_view_test.cpp` |
| PEQ-5 | `engine/effect_document_test.cpp`, `engine/effect_playback_test.cpp`, `ui/chain_view_test.cpp` |
| PEQ-6 | `engine/parametric_eq_effect_test.cpp` |
| PEQ-7 | `engine/parametric_eq_picture_test.cpp`, `engine/effect_playback_test.cpp`, `ui/chain_view_test.cpp` |
| PEQ-8 | `engine/effect_playback_test.cpp`, `engine/parametric_eq_picture_test.cpp`, `ui/chain_view_test.cpp` |
| CMP-1 | `engine/compressor_effect_test.cpp`, `app/compressor_model_test.cpp`, `ui/chain_view_test.cpp` |
| CMP-2 | `engine/compressor_effect_test.cpp`, `ui/chain_view_test.cpp` |
| CMP-3 | `engine/compressor_effect_test.cpp`, `ui/chain_view_test.cpp` |
| CMP-4 | `engine/compressor_effect_test.cpp`, `ui/chain_view_test.cpp` |
| CMP-5 | `engine/compressor_effect_test.cpp`, `app/compressor_model_test.cpp`, `ui/chain_view_test.cpp` |
| CMP-6 | `engine/effect_sidechain_test.cpp`, `engine/sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| CMP-7 | `engine/compressor_effect_test.cpp`, `app/compressor_model_test.cpp`, `ui/chain_view_test.cpp` |
| FLT-1 | `engine/effect_document_test.cpp`, `engine/filter_effect_test.cpp`, `ui/chain_view_test.cpp` |
| FLT-2 | `engine/filter_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| FLT-3 | `engine/filter_effect_test.cpp`, `engine/effect_document_test.cpp` |
| FLT-4 | `engine/effect_document_test.cpp`, `engine/effect_sidechain_test.cpp`, `ui/chain_view_test.cpp` |
| FLT-5 | `engine/effect_document_test.cpp`, `engine/filter_effect_test.cpp`, `ui/chain_view_test.cpp` |
| FLT-6 | `engine/filter_effect_test.cpp` |
| DLY-1 | `engine/delay_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| DLY-2 | `engine/delay_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| DLY-3 | `engine/delay_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| DLY-4 | `engine/delay_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| DLY-5 | `engine/effect_document_test.cpp`, `engine/delay_effect_test.cpp`, `ui/chain_view_test.cpp` |
| DLY-6 | `engine/delay_effect_test.cpp`, `engine/effect_document_test.cpp`, `ui/chain_view_test.cpp` |
| RVB-1 | `engine/reverb_effect_test.cpp`, `ui/chain_view_test.cpp` |
| RVB-2 | `engine/reverb_effect_test.cpp`, `ui/chain_view_test.cpp` |
| RVB-3 | `engine/reverb_effect_test.cpp`, `ui/chain_view_test.cpp` |
| RVB-4 | `engine/reverb_effect_test.cpp`, `ui/chain_view_test.cpp` |
| RVB-5 | `engine/reverb_effect_test.cpp`, `ui/chain_view_test.cpp` |
| RVB-6 | `engine/reverb_effect_test.cpp`, `ui/chain_view_test.cpp` |
| RVB-7 | `engine/reverb_effect_test.cpp` |
| RVB-9 | `engine/reverb_effect_test.cpp` |

## Project, window and performance

| Requirement | Checked by |
|---|---|
| PRJ-40 | `engine/milestone_1_project_test.cpp` |
| PRJ-41 | `app/milestone_2_project_test.cpp`; what each part adds is saved and undone in the tests of its own requirements |
| PRJ-42 | `engine/paste_test.cpp`, `plugins/plugin_state_test.cpp`, `app/clipboard_test.cpp`, `ui/chain_view_test.cpp`, `ui/cv_view_test.cpp` |
| UI-30 | `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| UI-31 | `app/mixer_model_test.cpp`, `ui/mixer_view_test.cpp` |
| UI-32 | `app/effect_stack_model_test.cpp`, `app/instrument_stack_model_test.cpp`, `ui/chain_view_test.cpp` |
| UI-33 | `app/instrument_stack_model_test.cpp`, `ui/chain_view_test.cpp`, `ui/modulation_view_test.cpp` |
| UI-34 | `ui/modulation_view_test.cpp` |
| UI-35 | `engine/next_action_test.cpp`, `ui/grid_view_test.cpp`, `ui/clip_view_test.cpp` |
| UI-36 | `ui/clip_view_test.cpp`, `ui/main_window_test.cpp` |
| UI-37 | `app/modulation_model_test.cpp`, `app/follower_model_test.cpp`, `ui/modulation_view_test.cpp` |
| UI-39 | `app/crash_handler_test.cpp`, `app/crash_report_test.cpp`, `ui/report_window_test.cpp` |
| UI-40 | `app/crash_report_test.cpp`, `ui/report_window_test.cpp` |
| PERF-4 | The benchmark `grouped-mix` |
| PERF-5 | The benchmark `voice-modulators` |
| PERF-6 | The benchmark `effects` |
| PERF-7 | `benchmarks/against_milestone.py`, which compares with milestone 1's engine |

## Milestone 2 acceptance

| Requirement | Checked by |
|---|---|
| TEST-6 | `engine/delay_effect_test.cpp`, `engine/compressor_effect_test.cpp`, `engine/filter_effect_test.cpp` |
| TEST-7 | `app/window_controls_test.cpp`, which holds [the list of controls](../../../tests/ui/controls.md) to the sources and to the tests |
| TEST-8 | `plugins/per_note_modulation_test.cpp`, `plugins/plugin_sidechain_test.cpp`, `plugins/instrument_stack_playback_test.cpp` |
| TEST-9 | A person, by [the list of what to play](listening.md) |
