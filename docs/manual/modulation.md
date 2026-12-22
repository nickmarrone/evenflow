# Modulation

A **Modulator** moves a control by itself. There are five:

| | |
| --- | --- |
| **LFO** | Goes up and down over and over: a tremolo, a filter that opens every four bars, a voltage that sways |
| [**Envelope**](#envelope) | Rises and falls once for each note or launch |
| [**Follower**](#follower) | Goes by how loud a track is |
| [**Step sequencer**](#step-sequencer) | Plays a row of values, one after another |
| [**Random**](#random) | Moves by chance and never repeats, but plays the same each time |

In Evenflow they can move nearly everything. This chapter shows it with an LFO; the others are mapped in the same way.

![An LFO on the Pad track that moves its volume](pictures/modulation.png)

The panel at the bottom of the window has the Modulators on the left, and on the right the settings of the selected one and what it moves.

## Make an LFO move something

1. Click a track's name, then **+ Track LFO**.
2. Click **Map** beside the new LFO. Every control that it can move now shows a button, and **Map** turns into **Cancel**, should you change your mind.
3. Click the button on the control, such as a track's volume. The LFO starts to move it.
4. On the right, the line with the control's name shows how far the LFO moves it. Change the strength.

Do the same again to let the LFO move another control as well.

An LFO can move:

- volume, pan and mute in the mixer
- a track's [Sends](routing.md#returns-and-sends)
- the controls of Evenflow's [effects](effects.md), the strips of a [Stack's](stacks.md) Layers, its Layer Selector and its Macros
- any parameter of a plugin: open its [parameter list](plugins.md#the-parameter-list), or move the control in the plugin's own window, and after **Map** click the button **Touched**, which names it, in the modulation panel
- the [level of a CV output, and the pitch of a CV voice](cv-and-sync.md)
- the strength of another mapping, so that one LFO fades another in and out
- the settings of another Modulator, such as an LFO's rate

It is shown for the track that it belongs to, but it can move the controls of any track. A **Project LFO** (**+ Project LFO**) is shown whichever track you select. **x** removes an LFO and everything it does.

A Modulator's panel also has its name, its colour, and a switch **On** that lets go of all it moves. **Duplicate** copies it with its mappings or without, **Move to** gives it to another track, and **Presets** keeps its settings for later. The picture **Output** shows what it puts out.

## How a mapping works

Each line on the right is a **mapping** from the LFO to one control.

| | **Offset** | **Range** |
| --- | --- | --- |
| What it does | Adds to the control, which you can still move | Sets the control between two values. The control then cannot be moved by hand |
| What you set | The strength, from −100 to +100 % of the control's way | The minimum and the maximum. Swap them to turn the movement round |
| How many on a control | As many as you like | One, and Offsets on top of it |

Click **Offset** or **Range** to change from one to the other. The sound stays the same until you change something.

- The small slider is the **curve**: above 0, the LFO gets to its ends sooner; below 0, later.
- **Bipolar** moves the control both ways from where it is. Click it for **Unipolar**, which moves it one way only.
- **Map** on the line lets another LFO move this strength.
- **x** removes the mapping.

A control that is moved shows its value of the moment in a second colour.

A mapping that says how late it is moves something that is heard before the sound the Modulator listens to.

## The settings of an LFO

| Setting | |
| --- | --- |
| Rate, beside its name | With **Sync** on, the length of a cycle in notes or bars. With Sync off, the speed in cycles per second (Hz), from 0.01 to 40 |
| Waveform | Sine, triangle, ramp up, ramp down, square, or random |
| **Shape** | Leans the waveform to one side, such as a square with short pulses. Not for random |
| **Steps** | Makes a staircase of 2 to 24 steps. Not for square and random, which have steps already |
| **Jitter** | Mixes in chance |
| **Smooth** | Rounds off sudden changes |
| **Level** | The strength of the LFO as a whole, for all its mappings |
| **Bias** | Moves the whole LFO up or down |
| **Phase** | Where in the waveform a cycle starts. Two LFOs of the same rate and different phase move one after the other |
| **Hold** | Freezes the LFO where it is until you click it again |
| **Retrigger** | Starts the cycle again. Only without Sync |
| **Sync** | Keeps the LFO in step with the transport. It stands still when the transport does |
| **x10** | Makes an LFO without Sync ten times as fast, up to 400 Hz, where you hear it as a tone |

## Envelope

![An envelope](pictures/modulation-envelope.png)

Click **+ Track Envelope**. On a MIDI Track each note starts it, and on another track each launch of a clip.

It waits for **Delay**, rises in **Attack**, stays at the top for **Hold**, falls in **Decay** to **Sustain**, and stays there until the note ends. Then it falls to nothing in **Release**.

- **Mode**: *Held* is what the last lines say. *Once* goes through without waiting for the note to end. *Loop* goes round while the note is held.
- **Velocity** makes softer notes give less.
- **Trigger** chooses another start: the notes or launches of a track, the transport, or only the button **Retrigger**.
- **Legato** lets notes that overlap start it once. **From zero** makes it begin at 0 each time.

## Follower

![A follower](pictures/modulation-follower.png)

Click **+ Track Follower**. It measures the sound of its own track before the effects, or of the track you choose under **Follows**. Map it to a volume with a negative strength, and that track makes room; map it to a filter's frequency, and louder playing opens it.

- **Gain** brings a quiet sound up, so that the follower uses its whole range.
- **Rise** and **Fall** are how fast it follows.
- **Cut lows** and **Cut highs** let it listen to part of the sound, such as only the kick of a drum loop.
- **Scale**: *Decibels* spreads the range from **Floor** to **Ceiling** evenly for the ear.
- **Delay** makes it come later, in milliseconds or with **Sync** in notes.

## Step sequencer

![A step sequencer](pictures/modulation-sequencer.png)

Click **+ Track Sequencer**, and draw across the steps. For one step, click it and type its value.

- **Count** is the number of steps, up to 64, and **Length** the time each lasts. Without **Sync** it is a rate.
- **<** and **>** move all steps by one place.
- **Direction**: forward, backward, there and back, or in random order.
- **Glide** slides from step to step, and **Randomness** mixes in chance.

## Random

![A random Modulator](pictures/modulation-random.png)

Click **+ Track Random**, and choose under **Character** how it moves:

- **Drift** goes slowly and smoothly to one random value after another.
- **Wander** is smooth too, but stays near where it was for a while. **Step Size** is how far it may go at a time.
- **Turbulence** is Drift with small, fast motion on top.
- **Hold** jumps to a new value and stays there. **Glide** makes it slide.

**Length** is the time to each new value. Without **Sync** it is a rate.

A song sounds the same each time you play it from the start. If you don't like what chance has given you, click **Reseed** until you do; undo brings the one before back.

## One for each note

On a MIDI Track, an envelope, an LFO, a step sequencer or a random Modulator can have a copy for each note: tick **Per voice**. In a chord, each note then has its own movement from its own start. A new envelope on a MIDI Track is per voice from the beginning.

This needs a control that can differ from note to note:

- parameters of CLAP Instruments that allow it
- the pitch of a [CV voice](cv-and-sync.md#play-notes-over-cv)
- the settings of another per-voice Modulator on the track

Everything else has one value for all notes. The mapping then says *Mono*, and the control follows the most recent note.

A MIDI Track has three more entries in the list, to map like the rest: **Note velocity**, **Note pitch**, and **Note random**, a new random value for each note.

## CV voices as Sources

The pitch, the gate and the velocity of each voice of a [pitch and gate device](cv-and-sync.md#play-notes-over-cv) are in the list on the left as well. Map them in the same way, for example the velocity of a note to the volume of another track.
