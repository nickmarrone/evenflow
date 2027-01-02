# Shortcuts and gestures

## Keys

| Keys | |
| --- | --- |
| Space | Play or stop. Also in the settings, history and parameter windows |
| Return | Launch the selected clip or Scene, or record into the selected empty Slot of an armed track and end that. Hold it for a clip's [launch mode](grid.md#what-holding-the-triangle-does) |
| Ctrl+F | Find a track, Scene, clip, take, place, device, Outboard, [CV module](modulation.md) or anything in the [browser](browser.md) by part of its name, or a module by its tag, such as L1: the arrows choose, Return goes there |
| Ctrl+Z | Undo |
| Ctrl+Shift+Z, Ctrl+Y | Redo |
| Ctrl+Shift+Left, Ctrl+Shift+Right | Move the playing clip of the selected track back or forward |
| Ctrl+. | Stop all clips |
| Ctrl+Alt+Space | Tap the [tempo](grid.md#the-transport), twice or more in time |
| Ctrl+Shift+Space | [Stop all sound](grid.md#stop-all-sound) at once |
| Ctrl+Shift+. | Cancel the launches and stops that wait |
| Ctrl+C, Ctrl+V | Copy and paste tracks, devices, Layers or a Modulator |
| Ctrl+D | Duplicate what is selected |
| Ctrl+A | Select every clip, or every note while the notes have the keys |
| Ctrl+G, Ctrl+Shift+G | Group the selected tracks, or ungroup a Group |
| Delete, Backspace | Delete the selected clip, track, Scene or notes, or the devices or the CV module selected in the lower area |
| Ctrl+N | New Project |
| Ctrl+O | Open a Project |
| Ctrl+S | Save |
| Ctrl+Shift+S | Save as a new folder |
| Ctrl+, | Settings |
| Ctrl+L | Let the lower area fill the window, and back |
| Ctrl+Shift+O | Open or close the [Scope](cv-modules.md#seeing-it-the-scope) |
| Ctrl+Shift+E | Hide or show the plugins' windows |
| Ctrl+Alt+B | Open or close the [browser](browser.md) |
| Ctrl+Shift+M | [Map controllers](controllers.md); Escape ends it |
| Ctrl+Page Down, Ctrl+Page Up | Select the next or the previous Scene |
| Ctrl+Q | Quit |

On the [Timeline](timeline.md):

| Keys | |
| --- | --- |
| Ctrl+T | Show the Timeline or the Grid |
| Ctrl+R | Record what the Grid plays, or stop recording |
| Ctrl+J | Arm or disarm the selected tracks |
| Ctrl+Shift+P | Switch *Punch* on or off |
| Ctrl+Shift+K | [Keep what was played](recording.md#keep-what-you-played) |
| Ctrl+Shift+Return | Record into the selected Scene on all armed tracks |
| Ctrl+Shift+T | Show or hide the takes of the selected tracks |
| Ctrl+Up, Ctrl+Down | Use the previous or the next take |
| Ctrl+U | Quantize the audio clip in the **Clip** tab |
| Home, End | Go to the start, or to the end of the last clip |
| Ctrl+Shift+L | Switch the loop range on or off |
| Ctrl+Alt+L | Set the loop range to the selection |
| Ctrl+B, Ctrl+Shift+B | Bring the selected tracks, or all, back from the Grid |
| Ctrl+K | Split the selected clips at the position, or at the ends of the time selected |
| Ctrl+M | Consolidate |
| Ctrl+X, Ctrl+C, Ctrl+V, Ctrl+D, Delete | Cut, copy, paste, duplicate and delete clips or time |
| Ctrl+Shift+X | Keep only the time selected |
| Ctrl+I, Ctrl+Shift+I | Insert or remove time |
| Ctrl+Shift+A | Show or hide the lanes of the selected tracks |
| Ctrl+Shift+R | Release all controls taken over by hand |
| Ctrl+Alt+P | Add a [place](timeline.md#places) at the position |
| Ctrl+Alt+Page Down, Ctrl+Alt+Page Up | Go to the next or the previous place |
| Ctrl++, Ctrl+- | Zoom |

Everything can also be done [with the keys alone](#with-the-keys-alone).

In the note editor:

| Keys | |
| --- | --- |
| Ctrl+A | Select all notes |
| Left, Right | Move the selected notes by a grid step |
| Up, Down | Move them by a semitone |
| Shift+Up, Shift+Down | Move them by an octave |
| Ctrl+Left, Ctrl+Right | Select the note before or after |
| Alt+Left, Alt+Right | Make the selected notes shorter or longer by a grid step |
| Ctrl+C, Ctrl+X, Ctrl+V | Copy, cut and paste notes |
| Ctrl+D | Duplicate the selected notes behind themselves |
| Ctrl+Return | Add a note after the selected one |
| Alt+Return | Play from the selected note |
| Ctrl++, Ctrl+- | Zoom |
| Escape | Cancel a drag, or select nothing |

While you type in a field, the keys go to the field. Return accepts what you typed.

## With the keys alone

A yellow line is around what the keys go to. It is not the selection, which has a white line: a clip can be selected while the keys are on a slider.

| Keys | |
| --- | --- |
| F6, Shift+F6 | Go to the next or the previous area: the transport bar, the left panel, the Grid, the mixer, the lower area, the status bar, and the problems list while it is open |
| Tab, Shift+Tab | Go to the next or the previous control |
| Return | Press a button, open a list, select a device's card, or type a slider's value |
| Arrows | Move a slider, choose from a list, or go along the tabs |
| Shift+arrows | Move a slider ten times finer |
| Delete on a slider | Back to the default |
| Shift+F10 | Open what a right-click opens |

| Where | Keys | |
| --- | --- | --- |
| The Grid | Arrows | Go from Slot to Slot, to the Scenes at the left and the names of the tracks at the top |
| | Shift+Left, Shift+Right | On the names, select several tracks |
| | Alt+arrows | Move the selected clip, Scene or track |
| The clips of the Timeline | Arrows | Go from clip to clip, and from row to row. While clips are selected, move them |
| | Return | Select the clip, or make a clip of the time selected, on a MIDI Track |
| | Shift+arrows | Select time, from the position on; or move the end of the selected clips |
| | Alt+Shift+Left, Alt+Shift+Right | Move the start of the selected clips |
| | Alt+Left, Alt+Right | Slide what the selected clips play |
| | Escape | Select nothing |
| The ruler of the Timeline | Left, Right | Move the position or the loop range by a bar, with Shift by a beat |
| | Up, Down | Choose which of them |
| The strip of all tracks | Arrows, Return | Choose a track, and go to it |
| The waveform | Left, Right | Choose a place, or the Anchor near it |
| | Alt+Left, Alt+Right | Slide the sound under the Anchor |
| | Return | Play from there |
| The steps of a sequencer | Left, Right | Choose a step |
| | Up, Down | Change it by 1%, with Shift by 10% |
| The edge of the lower area | Up, Down | Make it taller or lower |

To map a CV module with the keys, press its **Map**, go to a control and press Return.

### Screen readers

Every control has a name, and says its value and its state. On Windows and macOS, screen readers read them. On Linux they cannot: JUCE, which Evenflow's window is made with, does not support them there.

## Every slider and number

| Gesture | |
| --- | --- |
| Drag | Change the value, from where it is. The distance counts, not the length of the slider |
| Shift+drag, Shift+wheel | Ten times finer. Press or let go of Shift while you drag |
| Double-click the slider | Back to the default |
| Double-click the number, type, Return | Set it exactly |

## The Grid

| Gesture | |
| --- | --- |
| Click a triangle | Launch the clip or the Scene |
| Click a name | Select |
| Ctrl+click or Shift+click a track's name | Select several |
| Ctrl+click or Shift+click a clip | Select several |
| Drop a track on the middle of a Group's name | Put it into the Group |
| Click the square of an empty Slot, or beside a track's name | Stop the track |
| Double-click a name | Rename |
| Click an empty Slot | Import an audio file, or make a MIDI clip |
| Drag a clip, a track or a Scene | Move it |
| Drag a clip with Ctrl or Alt | Copy it |
| Drop files on a Slot | Import them |
| Right-click | Everything that can be done there |
| Wheel | Scroll up and down |
| Shift+wheel | Scroll sideways |

## The mixer

| Gesture | |
| --- | --- |
| Shift+click on **S** | Solo this track too, beside the others |
| Ctrl+click on a Return's **S** | Never silence it for another track's solo |
| Click the box over a meter | Clear the mark that says it was over 0 dB |

## The waveform

| Gesture | |
| --- | --- |
| Ctrl+click | Play from there |
| Double-click an empty place | Add an Anchor |
| Drag an Anchor | Slide the sound under it |
| Shift+drag an Anchor | Move it to another beat |
| Ctrl+Shift+drag an Anchor | Move it without snapping to a beat |
| Right-click | Add or delete an Anchor, set the downbeat, fit to bars |

## The note editor

| Gesture | |
| --- | --- |
| Ctrl+click the ruler | Play from there |
| Double-click an empty place | Add a note |
| Double-click a note | Delete it |
| Drag from an empty place | Select notes |
| Shift+click a note | Add it to the selection, or take it away |
| Drag a note | Move the selected notes |
| Ctrl+drag a note | Copy them |
| Drag a note's edge | Change the length |
| Hold Alt while dragging | Ignore the grid |
| Shift+Alt+drag a note | Change the velocity |
| Drag a handle at the bottom | Change the velocity |
| Wheel | Scroll through the pitches |
| Shift+wheel | Scroll through time |
| Ctrl+wheel | Zoom |

## The chain

| Gesture | |
| --- | --- |
| Click a card | Select the device |
| Shift+click another | Select all from the one to the other |
| Drag a band of the parametric EQ | Frequency and gain |
| Wheel over a band | Q |

## The list of problems

| Gesture | |
| --- | --- |
| Click the message at the left of the status bar | Open the list, or close it |
| Click the button of a problem | Do something about it, such as reload a plugin or link a file |
| Click the cross | Dismiss it |
