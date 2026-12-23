# CV and clock

Evenflow can send control voltages from the outputs of an audio interface, and through JACK or PipeWire to VCV Rack. It can send MIDI clock and follow it.

**Before you use CV on an interface:**

- The outputs must be **DC-coupled**, or they cannot hold a voltage. The interface's manual says whether they are.
- **Unplug speakers and headphones from an output before you make it a CV output.** A steady voltage can damage them.

## Set up CV outputs

![The audio settings with four CV outputs](pictures/settings-audio.png)

1. Open **Settings... > Audio**.
2. Under *Outputs*, choose how many channels you need: the first two are Main, so 4 gives you two more.
3. Give each new channel a name, such as `Pitch` or `Gate`, and tick its box **CV**.
4. Set its **Span**: the voltage that the output gives at full level. 10 V suits VCV Rack and many DC-coupled interfaces. Outputs made for audio alone are often far lower; see the interface's manual, or measure as below.
5. Click **Apply**.
6. In a patchbay such as qpwgraph, connect each of these ports of `Evenflow` to the output of the interface, or to an input of the audio module in VCV Rack.

### Calibrate with a voltmeter

Pitch needs exact voltages: a tenth of a semitone is 8 millivolts. VCV Rack needs no calibration. For an interface:

![Calibration holds the output and asks for the meter's reading](pictures/cv-calibrate.png)

1. Connect a voltmeter to the output, between the tip and the sleeve of the plug.
2. Click **Calibrate...** beside the output. Evenflow holds it at 0 V.
3. Type what the meter reads, and click **Next**. Evenflow holds it at a higher voltage.
4. Type what the meter reads now, and click **Finish**. The output says *Calibrated*.

The calibration belongs to this computer and this output, not to the Project. Keep the interface's volume controls where they were, or calibrate again. [Calibrated CV on the UltraLite mk3](../hardware/ultralite-mk3.md) goes through it with one interface in detail.

## Play notes over CV

![A pitch and gate device with one voice](pictures/cv-chain.png)

1. Add a MIDI Track. In its chain, click **+ Device** and pick **Pitch and gate device (CV)**.
2. On its card, choose the outputs for **V1 pitch** and **V1 gate**, and for **V1 velocity** if you want it. With more voices there are the same for **V2** and on.
3. Connect the pitch to the oscillator's 1 V/octave input and the gate to the envelope, and play a clip.

| Setting | |
| --- | --- |
| Voices | 1 to 16. With one voice, the last key you press plays, and letting it go returns to one that you still hold |
| **Rotate**, **Reuse**, **Lowest** | Which free voice plays the next note: the next in turn, the one that last played that pitch, or the lowest number. If none is free, the note takes the voice that was held longest |
| **Ref note** | The note that sends 0 V: C4 unless you change it. Type a name or a number |
| **Transpose**, **Fine tune** | Move the pitch, in semitones and in cents |
| **Bend range** | How far the pitch wheel bends, in semitones |
| **Gate level** | The voltage of a gate: 5 V unless you change it |
| **Vel max** | The voltage of the hardest note |
| **Retrigger** | How long the gate drops between two notes that touch, so that the envelope starts again. 0 ms ties them together |

Evenflow sends a constant 0 V for the reference note, so tune the oscillator to it: no note needs to play.

## Send a steady or moving voltage

Click **+ Device** in the chain of any track, pick **CV level**, choose the output, and set the level in volts. Click **Map** on an LFO and then the frame around the **Level**, and the LFO becomes a modulation source for your rack. How far it moves the voltage is the amount of the [mapping](modulation.md): make it smaller to turn the LFO down, and negative to invert it.

The sound and the notes of the track pass through the device unchanged.

## Send a clock

![A clock device with its reset and run outputs](pictures/cv-clock.png)

Click **+ Device** in the chain of any track, pick **Clock** and choose the output.

| Setting | |
| --- | --- |
| Rate | The pulses in a quarter note (PPQ). 4 gives sixteenth notes, which most sequencers expect |
| **Pulse width** | As a share of the time between pulses, or in milliseconds: **Width in** says which |
| **Reset** | A second output: one pulse when the transport starts, and when you move in the song |
| **Run** | A third output: high while the transport runs |

Connect **Reset** to the reset input of the sequencer, and it always starts on its first step. While the transport is stopped, there are no pulses.

When Evenflow stops the audio or quits, all gates go to 0 V.

## MIDI clock

![The MIDI settings](pictures/settings-midi.png)

Open **Settings... > MIDI**. It lists the MIDI ports of Evenflow; you name them on the [audio page](settings.md#audio).

**To send clock**: tick **Sync** on the output. The device gets the clock, start, stop and the song position.

**To follow a clock**: tick **Sync** on the input that the clock comes in on. Only one input can have it. From then on:

- the transport bar says *Clock* and shows the tempo that comes in. You cannot change it there.
- starting, stopping and moving on the other device does the same in Evenflow.
- if you launch a clip while the other device is stopped, the clip waits for it. Play starts without it.
- if the clock breaks off, Evenflow plays on at the last tempo and says *Clock lost*. It follows again when the clock is back.

It takes a beat or two until a new tempo is followed exactly.

**Offset** moves a port by up to 100 ms either way, if a device sounds too early or too late. A negative offset on an output makes everything else wait for it. One on an input cannot play notes before they arrive.

## With VCV Rack

1. Start Rack under PipeWire with `pw-jack` as well, or choose JACK as the driver in its audio module.
2. Connect Evenflow's CV outputs to the audio module's inputs in a patchbay.
3. Leave the span of those outputs at 10 V, which is what Rack's audio modules expect.
