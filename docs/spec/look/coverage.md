# What checks each requirement of the new look

As for [milestone 2](../m2/coverage.md): each requirement and each [scenario](06-acceptance.md#scenarios), with the files that test it, under `tests/`, or what does where no test can tell. What is not built yet names the ticket that will build it, and that ticket puts its tests here.

The CTest `spec.coverage.look` fails if a requirement or scenario has no row, if a row names a file without a test tagged for it, or if a row is for something the spec does not have. The look is accepted once #377 is done.

## The window

| Requirement | Checked by |
|---|---|
| UI-50 | `app/window_frame_test.cpp`, `ui/main_window_test.cpp` |
| UI-51 | `app/window_frame_test.cpp`, `ui/perform_test.cpp` |
| UI-52 | `app/window_frame_test.cpp`, `ui/perform_test.cpp` |
| UI-53 | `app/window_frame_test.cpp`, `ui/main_window_test.cpp` |
| UI-54 | `app/window_frame_test.cpp`, `ui/main_window_test.cpp` |
| UI-55 | `app/window_frame_test.cpp`, `ui/main_window_test.cpp` |
| UI-56 | `app/status_text_test.cpp`, `ui/main_window_test.cpp`. The layout, *Patch view* and *Lock* come with their tickets |
| UI-57 | `app/project_session_test.cpp`, `app/status_model_test.cpp`, `app/status_text_test.cpp`, `ui/main_window_test.cpp`, `ui/status_bar_test.cpp` |
| UI-58 | `app/status_model_test.cpp`, `ui/status_bar_test.cpp` |
| UI-59 | `engine/cv_modulation_test.cpp`, `ui/left_panel_test.cpp` |
| UI-60 | `app/look_test.cpp`, `ui/parts_sheet_test.cpp`; that no text is smaller, and which colours there are: `app/window_look_test.cpp` |
| UI-61 | `app/look_test.cpp`, `ui/parts_sheet_test.cpp`; by eye |
| UI-62 | `app/look_test.cpp` |
| UI-63 | `app/look_test.cpp`, `ui/parts_sheet_test.cpp` |
| UI-64 | `app/note_editor_model_test.cpp`, `ui/keyboard_test.cpp` |
| UI-65 | `ui/keyboard_test.cpp` |
| UI-66 | `app/window_controls_test.cpp` |

## Grid and mixer

| Requirement | Checked by |
|---|---|
| UI-70 | `app/grid_model_test.cpp`, `app/status_text_test.cpp`, `app/slot_state_test.cpp`, `engine/next_action_test.cpp`, `ui/grid_view_test.cpp` |
| UI-71 | `app/grid_columns_test.cpp`, `ui/grid_view_test.cpp` |
| UI-72 | `app/grid_columns_test.cpp`, `ui/grid_view_test.cpp` |
| UI-73 | `app/grid_columns_test.cpp`, `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| UI-74 | `app/grid_model_test.cpp`, `ui/grid_view_test.cpp` |
| UI-75 | `app/strip_layout_test.cpp`, `ui/mixer_view_test.cpp` |
| UI-76 | `app/strip_layout_test.cpp`, `app/window_frame_test.cpp`, `ui/mixer_view_test.cpp` |
| UI-77 | `app/find_test.cpp`, `ui/find_test.cpp` |

## The lower area

| Requirement | Checked by |
|---|---|
| UI-80 | `ui/main_window_test.cpp` |
| UI-81 | `app/chain_layout_test.cpp`, `app/effect_picture_test.cpp`, `ui/chain_view_test.cpp` |
| UI-82 | `plugins/chain_test.cpp`, `ui/chain_view_test.cpp` |
| UI-83 | `ui/mixer_view_test.cpp`, `ui/modulation_view_test.cpp` |
| UI-84 | `app/effect_stack_model_test.cpp`, `app/macro_model_test.cpp`, `ui/chain_view_test.cpp` |
| UI-85 | `app/clip_model_test.cpp`, `ui/clip_view_test.cpp`, `ui/note_editor_test.cpp` |
| UI-86 | `app/grid_model_test.cpp`, `ui/clip_view_test.cpp` |

## Sources, Patch view and taking over

| Requirement | Checked by |
|---|---|
| UI-90 | `app/modulation_model_test.cpp`, `app/macro_model_test.cpp`, `ui/left_panel_test.cpp` |
| MOD-23 | `engine/source_tag_test.cpp`, `app/modulation_model_test.cpp`, `ui/left_panel_test.cpp` |
| UI-91 | `ui/modulation_view_test.cpp` |
| UI-92 | `ui/left_panel_test.cpp`, `ui/modulation_view_test.cpp` |
| UI-93 | `ui/left_panel_test.cpp`, `ui/modulation_view_test.cpp` |
| UI-94 | `app/modulation_model_test.cpp`, `app/window_frame_test.cpp`, `ui/patch_view_test.cpp` |
| UI-95 | `app/patch_cable_test.cpp`, `ui/patch_view_test.cpp` |
| UI-96 | `engine/modulation_document_test.cpp`, `app/modulation_model_test.cpp`, `ui/patch_view_test.cpp` |
| UI-97 | `ui/patch_view_test.cpp` |
| MOD-24 | `engine/destination_values_test.cpp`, `app/control_modulation_test.cpp`, `app/modulation_model_test.cpp`, `ui/modulation_view_test.cpp` |
| MOD-25 | `engine/destination_values_test.cpp`, `app/control_modulation_test.cpp`, `app/modulation_model_test.cpp`, `ui/modulation_view_test.cpp` |

## Perform and Lock

| Requirement | Checked by |
|---|---|
| UI-100 | `app/grid_layout_test.cpp`, `app/window_frame_test.cpp`, `ui/perform_test.cpp` |
| UI-101 | `engine/next_action_test.cpp`, `app/grid_model_test.cpp`, `ui/perform_test.cpp` |
| UI-102 | `ui/perform_test.cpp` |
| UI-103 | `app/perform_model_test.cpp`, `app/window_frame_test.cpp`, `ui/perform_test.cpp` |
| PRJ-43 | `engine/perform_controls_test.cpp`, `app/perform_model_test.cpp`, `ui/perform_test.cpp` |
| UI-104 | `engine/clear_sound_test.cpp`, `app/perform_model_test.cpp`, `ui/perform_test.cpp` |
| UI-105 | `app/still_sounding_test.cpp`, `ui/perform_test.cpp` |
| UI-110 | `app/edit_lock_test.cpp`, `ui/lock_test.cpp` |
| UI-111 | `app/edit_lock_test.cpp`, `ui/lock_test.cpp` |

## Acceptance

| Requirement | Checked by |
|---|---|
| TEST-10 | `app/look_test.cpp`, and `ui/parts_sheet_test.cpp`, which keeps a picture of every state to compare by eye |
| TEST-11 | `ui/keyboard_test.cpp`; and every window test fails where it sees a control that Tab does not reach or that has no name |
| TEST-12 | `ui/main_window_test.cpp`, `ui/performance_test.cpp`, which `benchmarks/with_window.py` runs |
| 24 | `ui/look_scenarios_test.cpp`; the user accepted the look on 2026-12-23 |
| 25 | `ui/look_scenarios_test.cpp`; the user accepted the look on 2026-12-23 |
| 26 | `ui/status_bar_test.cpp` |
| 27 | `ui/perform_test.cpp`: that all goes on; no layout calls the engine, which is why the sound is the same |
| 28 | `app/milestone_2_project_test.cpp` |
