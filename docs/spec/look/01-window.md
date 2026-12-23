# The window

## Layout

- **UI-50** One window has, from top to bottom, the transport bar, the Grid with a mixer strip at the lower end of each column, the lower area, and the status bar. The left panel stands at the left of the Grid and the lower area. The settings, the history, a plugin's parameters and its editor keep windows of their own, which stay above the main one and do not block it. *Grid | Timeline* is not shown until there is a Timeline ([UI-120](../m3/09-window.md)); its place above the Scenes stays free.
- **UI-51** The window has two layouts, *Perform* and *Build*, and a switch between them in the transport bar. Perform is for playing live: a large Grid, the next change, CV outputs as voltages, and the controls chosen for playing. Build is for making tracks and reaches everything. The transport, the order and colours of the tracks, the Sources, and what clicks and shortcuts do are the same in both.
- **UI-52** Changing the layout never interrupts the sound or a launch that waits, and changes neither the selection nor the Project. Evenflow opens in the layout used last, the first time in Build.
- **UI-53** The window can be as small as 1280 × 720 points. As it gets smaller, things give way in this order: the left panel folds, by itself below a width of 1600, though the user can open and fold it at any size; the strips shrink to level, Mute and Solo; the lower area gets shorter; the Grid shrinks last. In a wide but low window the strips may shrink while the left panel stays open. The transport and the stop buttons are visible at every size.
- **UI-54** The lower area is made taller and shorter by dragging its upper edge. A button, and a key, make it fill the window under the transport and bring it back.
- **UI-55** The layout, the sizes, what is folded, which rows of the strips are hidden, and the opacity of the cables are remembered on the computer. They are not in the Project and not undo steps.

## Transport and status

- **UI-56** The transport bar has the menus, Play, Stop, *Stop all sound* ([TR-14](../m2/01-launching.md)), the position, tempo, time signature, launch quantization, metronome and its volume, *Next Actions*, the layout, *Patch view* and *Lock*. *Stop all sound* is red with round ends, beside Stop and unlike it. While the tempo follows a MIDI clock, or that clock is lost, the tempo says so.
- **UI-57** The status bar has the problems, the message of the last action, the clock sent, dropouts, CPU load, when the Project was last saved, what the audio runs on, and the button of the settings.
- **UI-58** The status bar shows the worst problem and how many there are; a click opens a list of them, the worst first: a crash, a clipping CV output, a lost clock, a missing file, dropouts, then all others. Of two of a kind the newer is first *(proposed)*. Each has its own action where there is one, such as *Reload*, *Link file...* or *Settings...*, and can be dismissed. Nothing opens over the Grid by itself.
- **UI-59** The left panel has the Sources (UI-90) and, under them, the CV outputs with their voltages. Folded, it keeps the tags of the Sources and a small bar for each CV output. Later parts, such as a browser, get tabs of their own in it.

## Look

- **UI-60** The typeface is IBM Plex Sans Condensed, which comes with Evenflow. No text is smaller than 12 points. Text has a contrast of at least 4.5:1 to what is behind it; the outlines and signs that show a control, 3:1. What a cable crosses (UI-95) is exempt. What can be clicked is at least 24 × 24 points, or has the spacing that WCAG 2.2 (2.5.8) asks for.
- **UI-61** No state is told by colour alone: it differs in shape, line, fill or text too. Hatching means an Offset and nothing else. Only what plays is filled solid; what waits to start is dashed.
- **UI-62** Text on a colour the user chose, such as a clip's, is dark or light, whichever has more contrast to it.

## Keyboard and screen readers

- **UI-63** The control with the keyboard focus has a yellow line around it, apart from it by a dark gap. Selection is a white line on the thing itself. Both can be seen at once.
- **UI-64** Everything can be done from the keyboard alone, on every system. F6 and Shift+F6 go from area to area, Tab and Shift+Tab from control to control, and the arrows move inside the Grid, a list or a row of tabs. The arrows also move a control that has the focus. Space plays and stops wherever the focus is, except while text is typed; Return presses a button *(proposed)*. Shift+F10 opens what a right-click does, and Alt with the arrows moves what a drag would *(proposed)*.
- **UI-65** Every control gives its name, role, value and state to screen readers. That screen readers work with it is promised on Windows and macOS only, since JUCE has no support for them on Linux; the manual says so.
- **UI-66** Every action of [milestone 1](../m1/README.md) and [milestone 2](../m2/README.md) has a place in the new window, which the design [lists](../../design/places-of-the-controls.md), and can be reached with the mouse too. Each is in the [window tests](../../../tests/ui/controls.md).
