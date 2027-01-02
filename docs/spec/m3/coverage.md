# What checks each requirement of milestone 3

As for [the new look](../look/coverage.md): each requirement and each [scenario](10-acceptance.md#scenarios), with the files that test it, under `tests/`, or what does where no test can tell. What is not built yet names the [ticket](tickets.md) that will build it, which puts its tests here.

`cmake/check_requirement_coverage.cmake` fails if a requirement or scenario has no row, if a row names a file without a test tagged for it, or if a row is for something the spec does not have. Milestone 3 is accepted once no row says *Not built yet*.

## The Timeline

| Requirement | Checked by |
|---|---|
| TLN-1 | `engine/timeline_project_test.cpp`, `engine/timeline_playback_test.cpp` |
| TLN-2 | `engine/timeline_project_test.cpp`, `engine/timeline_edit_test.cpp` |
| TLN-3 | `engine/timeline_project_test.cpp`, `engine/timeline_playback_test.cpp` |
| TLN-4 | `engine/timeline_project_test.cpp`, `engine/timeline_playback_test.cpp` |
| TLN-5 | `engine/timeline_playback_test.cpp` |
| TLN-6 | `engine/timeline_playback_test.cpp` |
| TLN-7 | `engine/timeline_playback_test.cpp` |
| TLN-8 | `engine/timeline_playback_test.cpp` |
| TLN-9 | `engine/timeline_project_test.cpp` |
| TLN-10 | `engine/envelope_playback_test.cpp` |
| TLN-11 | `engine/timeline_project_test.cpp` |
| TLN-12 | `engine/timeline_playback_test.cpp` |
| TR-15 | `engine/locate_test.cpp` |
| TR-16 | `engine/timeline_playback_test.cpp`, `engine/locate_test.cpp` |
| TR-17 | `engine/locate_test.cpp` |
| TR-18 | `engine/loop_range_test.cpp`, `app/timeline_model_test.cpp`, `ui/timeline_view_test.cpp` |
| TR-19 | `engine/loop_range_test.cpp`, `engine/block_cuts_test.cpp` |
| TR-20 | `engine/loop_range_test.cpp` |
| TR-21 | `engine/timeline_playback_test.cpp` |
| SYNC-14 | `engine/midi_clock_test.cpp`, `engine/clock_output_test.cpp` |
| SYNC-15 | `engine/clock_transport_test.cpp` |
| PLG-73 | `plugins/plugin_transport_test.cpp` |

## Grid and Timeline

| Requirement | Checked by |
|---|---|
| GRID-60 | `engine/grid_or_timeline_test.cpp` |
| GRID-61 | `engine/grid_or_timeline_test.cpp` |
| GRID-62 | `engine/grid_or_timeline_test.cpp` |
| GRID-63 | `engine/grid_or_timeline_test.cpp` |
| GRID-64 | `engine/grid_or_timeline_test.cpp` |
| GRID-65 | `engine/grid_or_timeline_test.cpp` |
| GRID-66 | `engine/grid_or_timeline_test.cpp` |
| GRID-67 | `engine/grid_or_timeline_test.cpp` |
| GRID-68 | `engine/grid_or_timeline_test.cpp` |
| GRID-69 | `engine/grid_or_timeline_test.cpp` |
| GRID-70 | `app/grid_model_test.cpp` |
| GRID-71 | `engine/grid_or_timeline_test.cpp` |
| REC-1 | `engine/recording_test.cpp`, `app/record_model_test.cpp`, `ui/record_test.cpp` |
| REC-2 | `engine/recording_test.cpp` |
| REC-3 | `engine/recording_test.cpp` |
| REC-4 | `engine/recording_moves_test.cpp`, `app/record_model_test.cpp`, `plugins/plugin_edits_test.cpp` |
| REC-5 | `engine/recording_moves_test.cpp` |
| REC-6 | `engine/recording_test.cpp`, `app/record_model_test.cpp` |
| REC-7 | `engine/recording_test.cpp` |
| REC-8 | `engine/recording_test.cpp` |
| REC-9 | `engine/recording_test.cpp`, `app/record_model_test.cpp` |

## Editing in the Timeline

| Requirement | Checked by |
|---|---|
| TED-1 | `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-2 | `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-3 | `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-4 | `engine/timeline_edit_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-5 | `engine/timeline_edit_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-6 | `engine/timeline_edit_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-7 | `engine/timeline_edit_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-8 | `app/timeline_editor_test.cpp`, `app/clip_model_test.cpp`, `app/note_editor_model_test.cpp`, `ui/timeline_edit_test.cpp`, `ui/clip_view_test.cpp` |
| TED-9 | `engine/consolidate_test.cpp`, `app/consolidator_test.cpp` |
| TED-10 | `engine/reverse_test.cpp`; in the window `app/clip_model_test.cpp`, `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-11 | `engine/timeline_fade_test.cpp`, `app/timeline_editor_test.cpp`, `app/clip_model_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-12 | `engine/timeline_fade_test.cpp` |
| TED-13 | `engine/timeline_fade_test.cpp`, `app/timeline_editor_test.cpp`, `app/clip_model_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-14 | `engine/timeline_fade_test.cpp`, `app/timeline_editor_test.cpp` |
| TED-15 | `app/project_models_test.cpp`, `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-16 | `engine/tempo_map_test.cpp`, `engine/timeline_edit_test.cpp`, `engine/automation_edit_test.cpp`, `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-17 | `app/project_models_test.cpp`, `app/timeline_editor_test.cpp`, `app/app_preferences_test.cpp`, `engine/automation_edit_test.cpp`, `ui/lanes_test.cpp` |
| TED-18 | `engine/timeline_edit_test.cpp`, `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |
| TED-19 | `app/project_models_test.cpp`, `engine/timeline_edit_test.cpp`, `app/timeline_editor_test.cpp`, `ui/timeline_edit_test.cpp` |

## Automation

| Requirement | Checked by |
|---|---|
| AUT-1 | `engine/destination_kinds_test.cpp` |
| AUT-2 | `engine/destination_kinds_test.cpp`, `engine/automation_playback_test.cpp` |
| MIX-14 | `engine/modulation_playback_test.cpp`, `engine/destination_kinds_test.cpp`; in the window `app/mixer_model_test.cpp`, `ui/left_panel_test.cpp` |
| AUT-3 | `engine/automation_playback_test.cpp` |
| AUT-4 | `engine/destination_kinds_test.cpp`, two points at a tick; `engine/automation_playback_test.cpp` |
| AUT-5 | `engine/automation_playback_test.cpp`, `plugins/parameter_modulation_test.cpp` |
| AUT-6 | `plugins/parameter_modulation_test.cpp` |
| AUT-7 | `engine/automation_playback_test.cpp`, `engine/clip_automation_test.cpp` |
| AUT-8 | `engine/automation_playback_test.cpp`, `app/lanes_model_test.cpp`, `ui/lanes_test.cpp` |
| AUT-9 | `engine/automation_playback_test.cpp` |
| AUT-10 | `app/control_modulation_test.cpp`, `app/point_editor_test.cpp`, `ui/timeline_view_test.cpp` |
| MOD-26 | `engine/automation_playback_test.cpp`; in the window `ui/timeline_view_test.cpp` |
| MOD-27 | `engine/automation_playback_test.cpp` |
| AUT-11 | `app/lanes_model_test.cpp`, `ui/lanes_test.cpp` |
| AUT-12 | `app/point_editor_test.cpp`, `app/lanes_model_test.cpp`, `ui/lanes_test.cpp` |
| AUT-13 | `app/point_editor_test.cpp`, `ui/lanes_test.cpp` |
| AUT-14 | `app/point_editor_test.cpp`, `ui/lanes_test.cpp` |
| AUT-15 | `engine/automation_edit_test.cpp`, `app/point_editor_test.cpp`, `ui/lanes_test.cpp` |
| AUT-16 | `engine/automation_edit_test.cpp`, `app/point_editor_test.cpp`, `ui/lanes_test.cpp` |
| AUT-17 | `engine/automation_edit_test.cpp`, `app/point_editor_test.cpp`, `ui/lanes_test.cpp` |
| AUT-18 | `engine/automation_edit_test.cpp`, `app/point_editor_test.cpp`, `ui/lanes_test.cpp` |
| AUT-19 | `app/lanes_model_test.cpp`, `ui/lanes_test.cpp` |
| AUT-20 | `engine/destination_kinds_test.cpp` |

## Clip Automation and Clip Modulation

| Requirement | Checked by |
|---|---|
| CLA-1 | `engine/clip_automation_test.cpp`, `plugins/parameter_modulation_test.cpp`, `app/control_modulation_test.cpp` |
| CLA-2 | `engine/clip_automation_test.cpp`, `engine/clip_modulation_test.cpp` |
| CLA-3 | `ui/clip_view_test.cpp`, `app/clip_curves_model_test.cpp` |
| CLA-4 | `engine/clip_automation_test.cpp`, `plugins/parameter_modulation_test.cpp` |
| CLA-5 | `engine/clip_automation_test.cpp`, `app/timeline_editor_test.cpp`, `app/clip_curves_model_test.cpp` |
| CLA-6 | `engine/clip_automation_test.cpp`, `app/grid_model_test.cpp` |
| CLM-1 | `engine/clip_modulation_test.cpp`, `app/clip_modulation_model_test.cpp`, `ui/modulation_view_test.cpp` |
| CLM-2 | `engine/clip_modulation_test.cpp`, `ui/modulation_view_test.cpp` |
| CLM-3 | `engine/clip_modulation_test.cpp` |
| CLM-4 | `engine/clip_modulation_test.cpp` |
| CLM-5 | `engine/clip_modulation_test.cpp`, `app/clip_modulation_model_test.cpp` |

## Tempo and time signature over time

| Requirement | Checked by |
|---|---|
| TMP-1 | `engine/tempo_map_test.cpp`, `engine/tempo_changes_test.cpp` |
| TMP-2 | `engine/tempo_map_test.cpp`, `engine/tempo_changes_test.cpp` |
| TMP-3 | `engine/tempo_map_test.cpp`, `engine/tempo_changes_test.cpp`, `engine/block_cuts_test.cpp` |
| TMP-4 | `engine/tempo_changes_test.cpp` |
| TMP-5 | `engine/tempo_changes_test.cpp` |
| TMP-6 | `engine/tempo_changes_test.cpp` |
| TMP-7 | `engine/tempo_changes_test.cpp` |
| TMP-8 | `engine/tempo_map_test.cpp`, `engine/tempo_changes_test.cpp`, `app/timeline_layout_test.cpp`, `app/clip_region_test.cpp` |
| TMP-9 | `app/tempo_model_test.cpp`, `ui/tempo_rows_test.cpp` |
| TMP-10 | `engine/tempo_changes_test.cpp`, `app/tempo_model_test.cpp`, `ui/tempo_rows_test.cpp` |
| TMP-11 | `engine/tempo_changes_test.cpp`, `app/tempo_model_test.cpp`, `ui/tempo_rows_test.cpp` |
| TMP-12 | `app/tempo_model_test.cpp`, `ui/tempo_rows_test.cpp` |
| TMP-13 | `engine/timeline_edit_test.cpp`, `app/timeline_editor_test.cpp`, `ui/tempo_rows_test.cpp` |

## Export

| Requirement | Checked by |
|---|---|
| EXP-1 | `engine/timeline_export_test.cpp`, `app/export_model_test.cpp` |
| EXP-2 | `engine/timeline_export_test.cpp` |
| EXP-3 | `engine/timeline_export_test.cpp`, `plugins/export_plugins_test.cpp` |
| EXP-4 | `engine/timeline_export_test.cpp` |
| EXP-5 | `engine/timeline_export_test.cpp` |
| EXP-6 | `engine/audio_file_writer_test.cpp` |
| EXP-7 | `engine/audio_file_writer_test.cpp` |
| EXP-8 | `engine/audio_file_writer_test.cpp` |
| EXP-9 | `engine/timeline_export_test.cpp` |
| EXP-10 | `engine/timeline_export_test.cpp` |
| EXP-11 | `engine/timeline_export_test.cpp`, `plugins/export_plugins_test.cpp` |
| EXP-12 | `engine/timeline_export_test.cpp`, `plugins/export_plugins_test.cpp`, `app/export_model_test.cpp`, `ui/export_window_test.cpp` |
| EXP-13 | `engine/timeline_export_test.cpp`, `plugins/export_plugins_test.cpp` |
| EXP-14 | `plugins/export_plugins_test.cpp` |
| EXP-15 | `engine/timeline_export_test.cpp`, `app/export_model_test.cpp` |
| EXP-16 | `app/export_model_test.cpp`, `ui/export_window_test.cpp` |

## Project and performance

| Requirement | Checked by |
|---|---|
| PRJ-44 | `engine/timeline_project_test.cpp`, `engine/loop_range_test.cpp`, `app/lanes_model_test.cpp`, `ui/lanes_test.cpp`, `app/milestone_3_project_test.cpp` |
| PRJ-45 | `engine/timeline_project_test.cpp`, `engine/destination_kinds_test.cpp` |
| PRJ-46 | `engine/timeline_project_test.cpp` |
| PRJ-47 | `engine/timeline_project_test.cpp`, `engine/destination_kinds_test.cpp` |
| PERF-8 | The benchmark `timeline-song`, `engine/launch_preparation_test.cpp` |
| PERF-9 | The benchmarks `timeline-loop` and `timeline-locate` |
| PERF-10 | The benchmark `timeline-edits` |
| PERF-11 | The benchmark `timeline-export` |
| PERF-12 | `benchmarks/against_milestone.py`, which compares with milestone 2's engine |
| PERF-13 | The benchmark `open-timeline` |

## The window

| Requirement | Checked by |
|---|---|
| UI-120 | `ui/timeline_view_test.cpp` |
| UI-121 | `app/timeline_model_test.cpp`, `app/timeline_layout_test.cpp`, `ui/timeline_view_test.cpp` |
| UI-122 | `app/timeline_model_test.cpp`, `ui/timeline_view_test.cpp` |
| UI-123 | `app/grid_model_test.cpp`, `ui/timeline_view_test.cpp` |
| UI-124 | `app/timeline_layout_test.cpp`, `app/timeline_model_test.cpp`, `app/status_text_test.cpp`, `ui/timeline_view_test.cpp` |
| UI-125 | `app/timeline_layout_test.cpp`, `app/timeline_views_test.cpp`, `ui/timeline_view_test.cpp` |
| UI-126 | `app/lanes_model_test.cpp`, `app/timeline_layout_test.cpp`, `ui/lanes_test.cpp` |
| UI-127 | `ui/lanes_test.cpp` |
| UI-128 | `app/grid_model_test.cpp`, `ui/timeline_view_test.cpp` |
| UI-129 | `app/clip_model_test.cpp`, `app/clip_curves_model_test.cpp`, `ui/timeline_edit_test.cpp`, `ui/clip_view_test.cpp` |
| UI-130 | `app/record_model_test.cpp`, `ui/record_test.cpp` |
| UI-131 | `ui/perform_test.cpp` |
| UI-132 | `app/edit_lock_test.cpp`, `ui/lock_test.cpp` |
| UI-133 | `ui/patch_view_test.cpp` |
| UI-134 | `app/find_test.cpp`, `ui/find_test.cpp` |
| UI-135 | `ui/timeline_view_test.cpp` |
| UI-136 | `app/export_model_test.cpp`, `ui/export_window_test.cpp` |
| UI-137 | `ui/timeline_keys_test.cpp`, `ui/lanes_test.cpp` |
| UI-138 | `ui/timeline_keys_test.cpp` |
| UI-139 | `app/timeline_model_test.cpp`, `ui/timeline_keys_test.cpp`, `ui/lanes_test.cpp` |

## Acceptance

| Requirement | Checked by |
|---|---|
| TEST-13 | `engine/timeline_playback_test.cpp` |
| TEST-14 | `engine/timeline_edit_test.cpp`, `app/timeline_editor_test.cpp` |
| TEST-15 | `engine/audio_file_writer_test.cpp`, `engine/timeline_export_test.cpp` |
| TEST-16 | `ui/timeline_keys_test.cpp`, `ui/lanes_test.cpp` |
| TEST-17 | `plugins/plugin_transport_test.cpp`, `plugins/export_plugins_test.cpp` |
| 29 | `engine/milestone_3_scenarios_test.cpp` |
| 30 | `engine/grid_or_timeline_test.cpp` |
| 31 | `engine/grid_or_timeline_test.cpp` |
| 32 | `engine/recording_moves_test.cpp` |
| 33 | `engine/loop_range_test.cpp`, `engine/clock_output_test.cpp`, `engine/midi_clock_test.cpp` |
| 34 | `engine/milestone_3_scenarios_test.cpp` |
| 35 | `plugins/milestone_3_scenarios_test.cpp` |
| 36 | `engine/automation_playback_test.cpp` |
| 37 | `engine/clip_automation_test.cpp`, `engine/clip_modulation_test.cpp` |
| 38 | `engine/tempo_changes_test.cpp` |
| 39 | `engine/milestone_3_scenarios_test.cpp` |
| 40 | `engine/automation_playback_test.cpp` |
| 41 | `plugins/milestone_3_scenarios_test.cpp` |
| 42 | `app/milestone_3_project_test.cpp` |
| 43 | `plugins/milestone_3_scenarios_test.cpp` |
