# CV modules and cables

The **CV** tab at the bottom of the window is a small modular synthesizer for control voltages. A track has its own modules, and so has the Project. You join them with cables, and what comes out moves controls, plays notes, or goes to your modular.

Click **CV**, then **+ CV module**, and choose one. Each is a strip with its inputs at the left and its outputs at the right. The two arrows fold a strip until only its name and its jacks are left, and open it again.

At the left end of the tab stands what comes in: the notes and the launches of the track, the transport, and the modules of the Project. At the right end stands what the modules drive: the track's notes and volume, its Hardware CV outs, and everything else that they move.

![Random notes: Noise, Hold and a Quantizer, patched to the track's notes](pictures/cv-tab.png)

## Cables

- Drag from one jack to another. While you drag, the jacks that take the cable have a ring and the others are dim. **Esc** puts it back.
- Any output goes to as many inputs as you like. Any input takes as many cables as you like, and adds them up; its plug then shows how many there are.
- Drag a plug out of an input to move it to another, or let go beside the jacks to remove the cable.
- To move a control anywhere in the window, drag the cable to **+ a control…** and then click the control.
- Click a jack, or press Return on it, for its menu. It patches without the mouse, and sets the strength of a cable, turns it over or removes it.

A round jack carries a voltage, a square one a gate, and one with five dots notes. Voltages and gates fit each other: a gate is on above 2 V and off again below 1 V. The notes of a track also fit a gate or a voltage, and give it what it needs: their gate, their velocity or their pitch. Where both ends can do either, the cable carries notes, unless you choose **Carry CV** in its menu. One octave is always 1 V.

You can also make notes of voltages: patch them into **Pitch in**, **Gate in** and **Velocity in** of a MIDI Track, at the right end.

## Drawing: Segments, Keyframes and gates

- **Segments**: drag the end of a segment up, down or sideways. A click on a segment picks it, and its settings stand under the curve. Drag its name to put it elsewhere, and drag along the line of the loop to say what repeats.

  ![A curve of three segments](pictures/cv-segments.png)

- **Keyframes**: turn the levels to where you want them and click **Add keyframe**, or double-click the line at the bottom. Drag a keyframe along that line, with **Ctrl** to copy it, and its levels up and down.
- **Gate Sequencer**: draw over the steps to switch them on or off. With *Ties*, *Length*, *Velocity*, *Chance* or *Repeats* chosen, a drag sets that for each step. While it plays, the step that each row is at has a frame.

  ![Two rows of gates](pictures/cv-gate-sequencer.png)

A double-click on the number of a channel or a row gives it a name. **Delete** removes what is picked. Each stroke is one step of undo.

## Seeing it: the Scope

**Scope**, beside **+ CV module**, or **View > Scope**, opens a window that draws up to four signals over time. Drag a jack into it, or choose **Show in Scope** in the menu of a jack or a cable. No cable is drawn, and nothing you hear changes. Leave it open while you work.

The signals can come from different tracks, so you can compare them: they stay when you select another track. Click a trace and choose **Show** to pick any output of any track.

Signals you look at together are a **group**. The first box names the group and switches between groups. **+** makes a new one, and the menu beside it renames, copies or removes the one you see. Groups are saved with the Project.

![The Scope with an LFO](pictures/scope.png)

- The next box sets how much time goes across, in seconds, beats or bars. The one after it shows ±10 V, or fits each signal.
- Choose a signal under **Starts**, and a shape that repeats stands still: each picture begins where that signal rises through the voltage of the mark at the left, which you can drag.
- **Hold** stops the picture. Point at it to read the time and the voltages; drag to read what lies between two places.
- Click a trace for more: it can follow whatever you select, show a Hardware CV out, read a pitch as notes, or go.

## Random notes in a scale

1. Select a MIDI Track with an Instrument, and add a **Noise**, a **Hold** and a **Quantizer**.
2. Patch *Noise* to *Input* of the Hold, and the Hold to *Input* of the Quantizer.
3. Patch a gate to *Gate* of the Hold, such as an LFO that is synced to 1/8.
4. On the Quantizer, leave only the notes of your scale lit.
5. Patch the Quantizer to **Notes in** at the right, and press play.

## Record a voltage

Turn a knob of the modular into automation, or keep what a random module did.

1. Right-click the output's jack and choose **Record Voltage...**.
2. Choose where it goes:
   - **Lane**: the automation of what the output moves. Its cables are taken out, since the lane now does the same.
   - **Clip Modulation**: a curve in each clip that the track plays.
   - **Audio**: an audio clip on a track of its own, for voltages that move too fast for a curve. A **CV level** device with **Sound as a voltage** on puts it out again.
3. Press Record. A ring marks a jack that is armed.

## One for each voice

On a MIDI Track, choose **Per Voice** in the menu of a module, and every note gets a copy of its own: its own envelope, its own random value. All that is patched to the module has to be per voice too; if something is not, the menu says what. A cable into a module that is not per voice says *mono* and carries the newest note.

## Rows, and the Project

Drag a strip by its head to another place, in its row or another, or below the last row for a new one. **•••** on the strip does the same, and removes or duplicates the module, and **Goes To** folds out a list of all that it moves, with the strength of each. **All Settings and Mappings** there shows one module by itself, as [Modulation](modulation.md) describes; **All modules** leads back.

**Expand** gives the tab the whole window under the transport, and **Shrink** gives it back.

**Project**, beside the tabs, shows the modules that belong to no track. They can move the controls of any track, and their outputs stand at the left of every track's tab.

## The modules

| | |
| --- | --- |
| **LFO**, **Envelope**, **Step sequencer**, **Follower**, **Random** | See [Modulation](modulation.md). LFO and Envelope also have a gate while they *Rise* and while they *Fall*, and a trigger, *EOC*, at the end of each cycle |
| **Segments** | A curve of as many pieces as you like |
| **Keyframes** | Goes between positions that you set for several channels |
| **Gate Sequencer** | Rows of gates, each with its own length |
| **Div / Mult** | Fewer gates, or more, than come in |
| **Bernoulli Gate** | Sends each gate to *Heads* or to *Tails*, by chance |
| **Logic** | *And*, *Or*, *Xor* and their opposites, of two gates or two voltages |
| **Compare** | A gate while A is above B |
| **Noise** | White, pink, brown or blue |
| **Hold** | *Sample* takes the input at each gate and keeps it; *Track* follows it while the gate is on |
| **Attenuverter** | Four inputs with a level each, which **±** lets go below zero, four outputs, and *Mix* |
| **VCA** | The same with levels that CV opens, straight, late or early |
| **Slew** | Goes to a new voltage no faster than you allow |
| **Rectifier** | What is above zero, what is below, and both |
| **Quantizer** | The nearest note of a scale, as notes or as a voltage |
| **Notes to CV** | The pitch, gate and velocity of notes, and a random voltage for each |
| **Hardware CV In**, **Hardware CV Out** | The channels of your [audio interface](cv-and-sync.md) |

In the Attenuverter and the VCA an arrow beside an output says that the channel is in the *Mix*. Patch that output, and the channel leaves the Mix.
