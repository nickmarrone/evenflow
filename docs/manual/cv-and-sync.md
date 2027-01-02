# CV and clock

Evenflow can send control voltages from the outputs of an audio interface, and through JACK or PipeWire to VCV Rack. It can send MIDI clock and follow it.

**Before you use CV on an interface:**

- The outputs must be **DC-coupled**, or they cannot hold a voltage. The interface's manual says whether they are.
- **Unplug speakers and headphones from an output before you make it a Hardware CV out.** A steady voltage can damage them.

## Set up Hardware CV outs

![The audio settings with four Hardware CV outs](pictures/settings-audio.png)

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

### Tune the oscillators

Few oscillators follow 1 V per octave exactly. Evenflow can listen to yours, find out how far off each note is, and put that right.

1. Connect the oscillator's sound to an input of the interface. Any input will do.
2. On the card of the pitch and gate device, click **Tune voices...**.
3. Choose the voices, the input under **Heard on**, and the lowest and highest note. If a voice has no gate output, mute the others at the mixer: it sounds all the time.
4. The voice is held at 0 V, and the large number says how many cents it is too high or too low. Turn the oscillator until it is within 20, and press **Go on**.
5. Evenflow plays the notes, listens, and changes the voltage until each is right. When it cannot go on, it says why.
6. At the end it says the largest error left. Give the table a name and press **Keep**. **Cancel** and Esc leave everything as it was.

![The tuner, holding a voice at 0 V](pictures/tuner.png)

Space and Return always press the bright button, so your hands can stay on the oscillator. While you tune, the track is not played.

The *pitch table* that comes out of this is kept with the output on this computer, and the voice uses it: **V1 table** on the card shows which. An output can have several, one for each oscillator that you connect to it. The same menu has **Your Pitch Tables**, where you rename or remove one. If you calibrate the output afterwards, tune again.

**Check** in the same window plays three notes and says whether the table still fits. Oscillators drift as they get warm, all notes by the same amount: then **Move the table** puts it right without tuning again.

## Send a steady or moving voltage

Click **+ Device** in the chain of any track, pick **CV level**, choose the output, and set the level in volts. Click **Map** on an LFO and then the frame around the **Level**, and the LFO moves your rack as well. The device then lists what moves it. The slider there says how much of the voltage gets through, from −100 to +100 %, and **Invert** turns it over.

Inside a Project every voltage stops at ±10 V. **File ▸ CV of This Project Stops At** sets another limit, from ±5 to ±100 V.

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

## Share the tempo over the network

Programs and gear that speak Link can share a tempo and the beat over the local network.

1. Choose **File > Tempo sync...**, or click **Tempo sync** in the transport bar.
2. Switch it **On**, here and in the other programs. The button says how many others there are.

Whoever changes the tempo changes it for all. Playing starts on the shared bar, whose length you set at **Starts on every**. With **Start and stop together** on, Play and Stop go to the others too.

A tempo that comes from the others holds against the tempo changes of the Timeline until you click **Release**. Evenflow cannot share its tempo and follow a clock at the same time: switching one on switches the other off.

## Follow the clock of a modular

Evenflow can follow a clock that comes in as a voltage, from the modular or from VCV Rack.

1. Open **Settings... > Audio**. Under *Inputs*, tick **CV** beside the input that the clock comes to, and beside others for a reset and a run gate if you have them.
2. Set **Span**: the voltage that the input reads as full level. 10 V suits VCV Rack.
3. Many inputs are made for sound and lose a steady voltage within a second. Set **Passes** to **Changes only** for those: clocks and gates then work all the same. If you do not know, click **Apply**, then **Test...**, and plug in a steady voltage of a few volts. Evenflow finds out in 5 seconds.
4. In the row **CV clock**, choose the input, and how many **pulses** the clock has to the beat.
5. Click **Apply**.

| Setting | |
| --- | --- |
| **Offset** | The pulses count as this many milliseconds later than they come, or with a minus earlier |
| **Reset** | After a gate at this input, the next pulse is the start of the song, or of the loop |
| **Run** | Playing starts with the next pulse when this gate goes on, and stops when it goes off |
| **Starts with the first pulse** | Without *Run*: the first pulse after a silence starts playing |

Evenflow starts from where it stands. Play, and launches from standing, wait for the next pulse. While Evenflow follows the modular, the *Sync* switches of the MIDI inputs do nothing.

**Calibrate...** makes an input exact: plug in two voltages, one after the other, and type what a meter reads of each. A clock does not need it.

## Play your gear in time

A synthesizer that Evenflow plays, and hears on an input, comes late by the way out and in again. Tell Evenflow what belongs to it, and it sends to it earlier by just that much.

1. Open **Settings... > Audio** and measure the round trip once with **Measure round trip...**.
2. At the bottom, click **+ Outboard** and give it a name.
3. Click **Outputs**, **MIDI** and **Inputs**, and tick what the gear is cabled to: the CV or sound outputs and MIDI ports that go to it, and the inputs it comes back on. Each belongs to one Outboard.
4. If the gear itself takes time, as a synthesizer with a slow MIDI input does, enter it under **Takes itself**.
5. Click **Apply**.

This is so while an Audio Track takes in one of its inputs and is monitored or armed. Turn off **In time** for gear that you hear through a mixer of its own and not through Evenflow. What you play live is always sent at once.

## Use a synthesizer as an Instrument

A Hardware Instrument plays a synthesizer from a MIDI Track and brings its sound back into that track's chain, so effects, volume and Sends work on it as on a plugin.

1. Measure the round trip once, as above.
2. Add a MIDI Track. In its chain, click **+ Device** and pick **Hardware Instrument**.
3. On its card, choose the MIDI port and the channel that the synthesizer listens to.
4. Click **No audio in** and choose the input that it is cabled to.
5. While the transport is stopped, click **Measure time**. Evenflow plays one note and sets **Time** to how long the synthesizer took to answer. Use a sound that starts at once.

You can also type **Time** yourself, in milliseconds or as `96 samples`.

What clips play is now in time with every other track. What you play live is sent at once.

For a voice of a modular, pick **Pitch and gate device (CV)** instead, and choose its input with **Audio in** on the card. **Measure time** works there too.

If the synthesizer belongs to an Outboard, the time of that Outboard is used, and the card says so in place of **Measure time**. If a port or an input is not there, the card and the list of problems tell you which, and it is used again when it is back.

## With VCV Rack

1. Start Rack under PipeWire with `pw-jack` as well, or choose JACK as the driver in its audio module.
2. Connect Evenflow's Hardware CV outs to the audio module's inputs in a patchbay.
3. Leave the span of those outputs at 10 V, which is what Rack's audio modules expect.
