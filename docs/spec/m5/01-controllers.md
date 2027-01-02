# Controllers, cue and crossfader

Knobs, faders, pads and pedals that work Evenflow. It adds to [ports and their switches](../m1/07-cv-and-sync.md) and to [launching](../m2/01-launching.md).

## Mappings

- **MAP-1** A *controller mapping* joins a control on a MIDI input to something in Evenflow: a parameter that is a [Destination](../../../GLOSSARY.md), a switch or a list, a switch of a track or a Device (MAP-15), a command, a Slot or a Scene. Only a port whose *Remote* switch is on ([SYNC-4](../m1/07-cv-and-sync.md)) is listened to for it.
- **MAP-2** What can be mapped from is a control change, a note, pitch bend, channel pressure or a program change, on one channel or on all, and a control change of 14 bits in the usual pairs. A message that is mapped is not passed on to the tracks as well, unless the mapping says so *(proposed)*. The list of mappings has a switch *Also plays* for it; a command never lets its message through.
- **MAP-3** To map, the user switches *Map controllers* on, clicks what is to be moved, and moves the control. The mapping is there at once and one undo step. Esc or the switch ends it. What was already mapped to that control stays, so one knob can move several things; the window says so.
- **MAP-4** Mappings are kept in the Project or, for commands and the transport, on the computer, where they count in every Project ([Q1](open-points.md#q1)). A port is remembered by name; while it is missing its mappings are kept and shown as missing.
- **MAP-5** A mapping to a parameter has a least and a greatest value, so that a knob covers a part of the travel, also upside down. It moves the Base Value as a hand on the control does: it takes over from a Range or a lane, is recorded into the Timeline while *Record* is on ([REC-1](../m3/02-grid-and-timeline.md)), and can be released.
- **MAP-6** For a control whose position is not that of the parameter, a mapping has a *pick-up mode* ([Q2](open-points.md#q2)): *Wait* (default) does nothing until the control passes the value; *Jump* sets the value at once; *Scale* moves the value by a part of the way that is left on each side, so that both arrive at the ends together.
- **MAP-7** A knob without ends sends steps. It has the mode *Steps* in the three usual codings (two's complement, sign and size, around 64), found from the first turns and changeable, and a size of step. No pick-up is needed.
- **MAP-8** While a control waits to be picked up, the parameter shows where the control stands, and which way it has to go.
- **MAP-9** A note or a button can trigger any command that has a key ([UI-64](../look/01-window.md)), among them Play, Stop, *Record*, *Keep what was played*, *Stop all sound*, *Tap*, and going to the next or previous Scene or place. A switch follows the button, or changes over with each press.
- **MAP-15** A note or a button can also be mapped to *Solo*, *Arm*, *Cue* and the stop of one track, where the track has it, and to the switch of one Device. They are chosen from a list, *Map a switch...*. A press does what a click on that switch does, and changes it over, or the switch is on for as long as the button is down; a stop is only a press. Such a mapping is kept in the Project and answers as MAP-13 says; a stop does not *(proposed)*.
- **MAP-16** *Tap* (Ctrl+Alt+Space) sets the tempo to the mean of up to nine taps, from the second one on. After more than 2 s without a tap, the next one is a first one again; a tap that comes more than a third sooner or later than the mean begins another tempo with the one before. One run of taps is one undo step. A tap of a controller counts when its message came. While the tempo changes along the Timeline, it holds against that as one that is typed does ([TMP-11](../m3/06-tempo.md)), and while a clock is followed it says that it cannot *(proposed)*.
- **MAP-10** A mapping acts on the frame its message arrived on plus one buffer, as live notes do ([SYNC-6](../m1/07-cv-and-sync.md)). Values between the messages of a knob go in a straight line over at most 10 ms, so that 128 steps are not heard as steps *(proposed)*.
- **MAP-11** All mappings are in a list with port, control, target, range and mode, where each can be changed and removed. Removing a target removes its mappings; duplicating a track does not copy them *(proposed)*.
- **MAP-12** Mappings are not locked out by *Lock* ([UI-111](../look/05-perform-and-lock.md)); making and changing them is.

## Pads

- **GRID-80** A pad mapped to a Slot is the Slot's own launch control: it presses and releases, so *Gate*, *Toggle* and *Repeat* ([GRID-30](../m2/01-launching.md)) work. A block of pads can be mapped to a block of Slots in one go, by the first and the last pad *(proposed)*. The block can follow the selected Scene.
- **GRID-81** Each clip has *Velocity to volume*, 0–100 %, default 0. A launch with velocity *v* turns the clip down by that share of what *v* is below 127, until it is launched again. A launch from the mouse, the keys, a Scene or a Next Action has full velocity. A MIDI clip's notes are turned down in velocity instead.
- **GRID-82** A pad mapped to a Scene launches it; its velocity goes to each of the Scene's clips.
- **MAP-13** Evenflow can answer a controller ([Q3](open-points.md#q3)): each mapping may send its value back, on the same message, and a Slot or Scene sends one of five values the user sets for *empty*, *filled*, *waiting*, *playing* and *recording*. Nothing is sent back to a port without *Remote* on for its output. No controller is known by name. An output answers for the mappings of the input that has its name, or, where no input has, for those of all *(proposed)*; a switch that a button triggers sends its end for *on* or *off* *(proposed)*. *Play / Stop* is on while the Transport plays or counts in, and *Perform* and *Build* while the window is in that layout.
- **MAP-14** What is sent back is sent when it changes, at most 50 times a second for each control, and all of it when the port appears. A knob gets no answer while it is being moved.

## Cue and crossfader

- **CUE-1** The user may choose a *cue output*, a pair of hardware outputs, in the audio settings ([Q10](open-points.md#q10)). It cannot be Main's. Without one, nothing of this is offered.
- **CUE-2** Each track, Group and Return has a *Cue* switch. While it is on, the track is heard on the cue output, after its effects and before its volume and mute. It changes nothing that Main puts out, and is not saved.
- **CUE-3** The cue output has a volume and a *Mix*, from only what is cued to only Main, in a straight line *(proposed)*. The metronome can go to it instead of Main, whatever the *Mix* *(proposed)*, and so does the browser's preview ([BRW-8](07-browser.md)).
- **CUE-4** What is cued is in time with Main within one sample where both outputs belong to one device.
- **XFD-1** Main has a *crossfader*, from A to B, a Destination, in the middle at first. Each track, Group and Return is on *A*, *B* or neither (default).
- **XFD-2** Its curve is *Even power* (default; in the middle both sides are 3 dB down), *Straight* (6 dB down), or *Cut* (both full until the last 5 % of the way) *(proposed)*. With no track on A or B it costs nothing and the sound is the same bit for bit.
- **XFD-3** It acts after the track's volume and before its post-fader Sends, so that what is faded out is not heard through a Return either *(proposed)*.
