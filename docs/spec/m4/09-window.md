# The window

This adds to [the new look](../look/README.md) and to the window of [milestone 3](../m3/09-window.md), whose rules hold here too. The place of *Arm* in the rows is in [frame 8](../../design/frame-8-room-for-later-1920x1080.png). The rest needs [drawings](tickets.md#t2), approved as those before were, before it is built.

## Recording

- **UI-140** *Arm* is a round button in the head of each row of the Timeline and in each strip of the Grid, beside Mute and Solo, on Audio Tracks and MIDI Tracks. It stays when the strips shrink ([UI-76](../look/02-grid-and-mixer.md)). Armed and recording differ in shape and words, and not by colour alone ([UI-61](../look/01-window.md)). A track that has no input, or whose input is missing, says so on the button.
- **UI-141** While a track is armed or its input is monitored, its meter shows the level of the input beside that of the track, with the clip indicator of [IO-8](01-inputs-and-monitoring.md). A MIDI Track shows that notes come in.
- **UI-142** The *Input* row of a strip offers the hardware inputs first, then *Main*, then tracks and the outputs of plugins, and the monitor as *Auto*, *On* or *Off*. *Placed as heard* ([REC-13](02-recording.md)) is in its menu.
- **UI-143** Beside *Record* a small menu has *Count-in*, *Punch*, *Add notes* and *Disarm all*, and shows which of the first three are on. With *Punch* on the loop range has a sign of its own on the ruler. *Record* says in words what it does: *Waiting*, *Count-in 2*, *Recording 3 tracks*, and *Performance* when no track is armed.
- **UI-144** A clip that is being recorded grows in the Timeline and in its Slot, with its waveform or notes at most 0.2 s behind *(proposed)*. A Slot that records shows how many bars it has, and how many are left if there is a length.
- **UI-145** *Keep what was played* is a button beside *Record* while a track is armed. It says how long the memory reaches back.
- **UI-146** While recording, the time left on the disk stands in the status bar if [REC-31](02-recording.md) asks for it. Everything that REC-29 to REC-37 say to the user is in the status bar and the list of problems, and nothing opens over the music ([UI-22](../m1/10-ui.md)). A dropout in a recorded clip has a mark at its place, which says how long it was and can be dismissed.

## Takes

- **UI-147** A button in the head of a row, with the number of takes, opens the take rows under it, above the lanes. Each has a name, *Listen* and *Use*. The parts of a take that the track uses are tinted as a clip is and the rest is an outline; hatching is not used for it, since it means an Offset. Take rows can be made higher and lower together.
- **UI-148** Dragging over a take makes a time selection; Return or a double-click uses it. With *Use* held down as the tool, dragging uses it at once.

## The Clip tab, Devices and settings

- **UI-149** The Clip tab shows transients as short marks over the waveform, *Sensitivity*, *Quantize*, and the settings of the Stretch mode that is chosen. In Slices the waveform shows the slices. How the tempo was found, and whether that is sure, stands beside it.
- **UI-150** Under the notes of a MIDI clip a choice shows the velocities, a controller curve ([MID-43](02-recording.md)) or a curve of the clip ([UI-129](../m3/09-window.md)).
- **UI-151** The cards of the Hardware Devices show ports, levels in and out, the round trip and *Measure*. The tuner is a window of its own that stays above the main one: how far off the pitch is, large enough to read from 2 m, the table as a curve, and the progress. It can be worked with Space or Return alone, since hands are on the oscillator.
- **UI-152** The audio settings have the inputs with their levels, the round trip and *Measure round trip*, the Outboards, the memory for *Keep what was played* and the limit for playing from the disk.

## Around it

- **UI-153** In Perform a Slot that can record, waits to or does so is as large and as clear as one that plays ([UI-100](../look/05-perform-and-lock.md)), and *Arm* is in the strips. The next change ([UI-101](../look/05-perform-and-lock.md)) counts recordings that start and end. Take rows are closed there.
- **UI-154** *Lock* ([UI-110](../look/05-perform-and-lock.md)) holds back arming, *Record*, *Punch*, *Add notes* to a clip, *Keep what was played* into the Timeline, and every edit of this milestone. It does not hold back disarming, monitors, *Count-in*, or recording into an empty Slot of a track that was armed before, which changes nothing that is there ([Q7](open-points.md#q7)). What is recorded when Lock is switched on goes on and can be ended ([UI-132](../m3/09-window.md)).
- **UI-155** *Patch view* has jacks at the settings of Hardware Devices as at any Device's. *Find* finds takes, and Outboards by the tracks that hear them, beside what it finds now ([UI-134](../m3/09-window.md)).
- **UI-156** The keys, besides those there are ([UI-137](../m3/09-window.md)), all *(proposed)*, with Cmd for Ctrl on macOS:

  | Keys | |
  |---|---|
  | Ctrl+J | Arm or disarm the selected tracks |
  | Return on an empty Slot of an armed track | Record into it, or end that |
  | Ctrl+Shift+Return | *Record Scene* |
  | Ctrl+Shift+K | *Keep what was played* |
  | Ctrl+Shift+P | *Punch* on or off |
  | Ctrl+Shift+T | Open or close the takes of the selected tracks |
  | Ctrl+Up, Ctrl+Down | *Previous take*, *Next take* |
  | Ctrl+U | *Quantize* |

- **UI-157** Everything in this milestone can be reached by mouse and from the keyboard, says its name and state to screen readers ([UI-65](../look/01-window.md)), and has a row in the [window tests](../../../tests/ui/controls.md) ([UI-66](../look/01-window.md)). At 1280 × 720 *Arm*, *Record* and what records are in sight.
