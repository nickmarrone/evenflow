# Controllers, cue and crossfader

Knobs, faders, pads and pedals can work Evenflow. Any controller that sends MIDI will do. None is known by name, so if yours has a mode for a certain program, use the one in which it sends plain MIDI.

## Map a knob

1. Connect the controller to an input of Evenflow, as you do with a [keyboard](midi-clips.md#play-from-a-keyboard).
2. Open **Settings... > MIDI** and tick **Remote** for that input.
3. Press Ctrl+Shift+M, or choose **View > Map Controllers**. What can be mapped is tinted, and the lower area shows the list of mappings.
4. Click what you want to move, such as a fader or a filter's **Frequency**, and turn the knob.
5. Map the next one the same way. **Done** or Escape ends it.

![The window while controllers are mapped](pictures/mappings.png)

One knob can move several things: map it to each. Something that is mapped no longer reaches the tracks as MIDI.

A mapping belongs to the Project. If the controller is missing, its mappings are kept, and work again once it is there.

## Every mapping

**Mappings**, in the lower area, lists them all.

| Setting | |
| --- | --- |
| **From**, **To** | The part of the way that the knob covers. Put the larger value first to turn it upside down |
| **Mode** | What happens when the knob stands elsewhere than the control. *Wait* does nothing until the knob passes the value. *Jump* sets it at once. *Scale* moves it a little on each side, so that both reach the ends together |
| **Steps** | For a knob without ends. Evenflow finds out from the first turns which of the three usual kinds it is. Choose another if the control moves the wrong way |
| **Also plays** | Lets what the control sends reach the tracks as well, so that a pad can switch something and play a note |
| **Kept in** | *Project*, or *Computer* for commands, which then count in every Project |

While a control waits for its knob, a thin mark shows where the knob stands.

Moving a control by a knob is the same as moving it with the mouse: it takes over from automation or a Range, and is [recorded](timeline.md#record-a-performance) with the rest.

**Map a command...** gives a button a command, such as Play, *Stop all sound* or *Tap Tempo*.

**Map a switch...** gives a button **Solo**, **Arm**, **Cue** or the stop of a track, or the switch of a device. Choose *While down* as its **Mode** if it is to be on only while you hold the button.

## Play clips from pads

Map a pad to a Slot or a Scene as you map a knob. The pad then works as the clip's own triangle does, held or not.

To map many at once, click **Map a block of pads**, press the pad for the first Slot, and then the pad for the last.

**Velocity to volume**, among the clip's settings, says how much softer a clip gets from a soft hit. It is 0 % at first, so that all hits are alike.

## Lights on the controller

If the controller has an input that Evenflow can reach, tick **Remote** for that output as well. Each mapping then sends its value back. For pads you choose five numbers, for a Slot that is **Empty**, **Filled**, **Waiting**, **Playing** or **Recording**. Which number makes which colour is in the controller's own manual.

## Cue: listen before the others do

1. In **Settings... > Audio**, choose a **Cue output**: a pair of outputs that Main does not use, with your headphones on it.
2. Click **Cue** in the strip of a track. You hear it on the headphones, before its fader and even while it is muted. Main does not change.

**Cue volume** and **Cue Mix** are at Main. **Mix** goes from only what is cued to only Main. The metronome can go to the cue output too, and the [browser](browser.md) plays there what you choose.

## The crossfader

Click **A** or **B** in a strip to put a track on one side. Tracks with neither are always heard. The crossfader at Main goes from one side to the other, and can be mapped and [modulated](modulation.md) like any other control.

Right-click it for its curve: *Even power* keeps the loudness, *Straight* dips a little in the middle, and *Cut* keeps both sides full nearly to the end.

If you do not see Cue and the crossfader, switch them on with **Hidden rows** at the left of the strips.
