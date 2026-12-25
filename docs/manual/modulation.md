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

What moves a control is **CV**, a voltage, as in a modular synthesizer. It comes from a **CV module**, such as an LFO. The panel at the left of the window lists them in groups: those of the selected track, those that each of its notes has, and those of the whole Project. Each has a **tag**, a letter for its kind and a number, such as L1 for the first LFO, and you see that tag wherever the module moves something. Fold the panel with the arrows, and the tags stay.

Click a module in the left panel, and the **CV** tab at the bottom of the window shows its settings on the left and what it moves on the right. **All modules** there shows every module with [its cables](cv-modules.md).

## Make an LFO move something

1. Click a track's name, then **+ Add** beside *This track* in the left panel, and choose **LFO**.
2. Click **Map**. Every control that the LFO can move now has a frame in its colour, with a plus. Should you change your mind, press Esc or click **Cancel mapping**.

   ![While the LFO waits, what it can move has a frame](pictures/mapping.png)

3. Click a control with a frame, such as a track's volume. The LFO starts to move it.
4. On the right of the CV tab, the line with the control's name shows how far the LFO moves it. Change the strength.

Do the same again to let the LFO move another control as well.

An LFO can move:

- volume, pan and mute in the mixer
- a track's [Sends](routing.md#returns-and-sends)
- the controls of Evenflow's [effects](effects.md), the strips of a [Stack's](stacks.md) Layers, its Layer Selector and its Macros
- any parameter of a plugin: open its [parameter list](plugins.md#the-parameter-list), or move the control in the plugin's own window, and then click **Touched parameter** in the CV tab
- the [level of a Hardware CV out, and the pitch of a CV voice](cv-and-sync.md)
- the strength of another mapping, so that one LFO fades another in and out
- the settings of another Modulator, such as an LFO's rate

It is listed for the track that it belongs to, but it can move the controls of any track. One added to the *Project* is listed whichever track you select. To find one on another track, press Ctrl+F and type its tag, such as `L1`. The numbers of the tags go through the whole Project, so the first LFO of a track can be L2. The cross in the CV tab removes an LFO and everything it does. A right-click on a module in the left panel has **Map** and **Remove** too.

The CV tab also has its name, its colour, and a switch that lets go of all it moves. **Duplicate** copies it with its mappings or without, **Move to** gives it to another track, and **Presets** keeps its settings for later. The moving picture shows what it puts out.

## How a mapping works

Each line on the right is a **mapping** from the LFO to one control.

| | **Offset** | **Range** |
| --- | --- | --- |
| What it does | Adds to the control, which you can still move | Sets the control between two values, until you [take it over](#taking-a-control-over) |
| What you set | The strength, from −100 to +100 % of the control's way | The minimum and the maximum. Swap them to turn the movement round |
| How many on a control | As many as you like | One, and Offsets on top of it |

Click **Offset** or **Range** to change from one to the other. The sound stays the same until you change something.

### Taking a control over

Move a control that a **Range** sets, with the mouse, the wheel, the keyboard or a typed value, and it is yours: it starts from where it is at that moment, and the mapping waits. The Range is drawn dashed until you click **Release** on the control, which gives it back to the mapping without a click in the sound. In the mixer, where there is less room, **Release** is in the place of the module's tag, and on **M** the tag itself is on a light field. **Release all**, at the right of the tabs, gives back everything you hold.

Offsets on the control go on while you hold it. Stopping does not release it. What you hold is not saved with the Project, and Undo does not touch it.

- The small slider is the **curve**: above 0, the LFO gets to its ends sooner; below 0, later.
- **Bipolar** moves the control both ways from where it is. Click it for **Unipolar**, which moves it one way only.
- **1 V/oct**, on a pitch or a frequency, moves it exactly one octave for each volt.
- **+** lets another module move this strength.
- The cross removes the mapping.

A control that is moved shows the tag of the module beside it. Hatching shows how far an Offset takes it, and a band where a Range takes it. Click the tag to see all that moves the control, and choose one to go to it.

A mapping that says how late it is moves something that is heard before the sound the Modulator listens to.

## Patch view

![Patch view: a cable from the LFO to the volume that it moves](pictures/patch-view.png)

Click **Patch view**, at the right of the top bar, to see the mappings as cables. Every module and every control that can be moved then has a jack.

- Drag from a module's jack to a control's jack, or the other way round, to map it. While you drag, the jacks it can go to have a ring. **Esc** puts the cable back.
- Drag a plug to another jack to move the mapping there with its settings, or let go of it where there is no jack to remove the mapping. **Undo** brings it back. Where several modules move one control, there is one plug with their number, and Evenflow asks which one you mean.
- Click a module's jack to select the module, and a plug to see all that moves the control.

The switch beside the button shows the cables of the selected module or of **All**, and the slider sets how strongly the cables cover what is under them. The plugs always stay clear. A cable to a control that is not in sight ends in a label beside the tabs; click it to go there.

Patch view stays on when you start Evenflow again. Everything it does can also be done with **Map**.

## The settings of an LFO

| Setting | |
| --- | --- |
| **Rate** | With **Sync** on, the length of a cycle in notes or bars. With Sync off, the speed in cycles per second (Hz), from 0.01 to 40 |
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

Add an **Envelope**. On a MIDI Track each note starts it, and on another track each launch of a clip.

It waits for **Delay**, rises in **Attack**, stays at the top for **Hold**, falls in **Decay** to **Sustain**, and stays there until the note ends. Then it falls to nothing in **Release**.

- **Mode**: *Held* is what the last lines say. *Once* goes through without waiting for the note to end. *Loop* goes round while the note is held.
- **Velocity** makes softer notes give less.
- **Trigger** chooses another start: the notes or launches of a track, the transport, another module such as an LFO or a step sequencer, or only the button **Retrigger**. A module starts it each time it rises above 2 V, and holds it until it falls below 1 V. An LFO swings from −5 to +5 V.
- **Legato** lets notes that overlap start it once. **From zero** makes it begin at 0 each time.

## Follower

![A follower](pictures/modulation-follower.png)

Add a **Follower**. It measures the sound of its own track before the effects, or of the track you choose under **Follows**. Map it to a volume with a negative strength, and that track makes room; map it to a filter's frequency, and louder playing opens it.

- **Gain** brings a quiet sound up, so that the follower uses its whole range.
- **Rise** and **Fall** are how fast it follows.
- **Cut lows** and **Cut highs** let it listen to part of the sound, such as only the kick of a drum loop.
- **Scale**: *Decibels* spreads the range from **Floor** to **Ceiling** evenly for the ear.
- **Delay** makes it come later, in milliseconds or with **Sync** in notes.

## Step sequencer

![A step sequencer](pictures/modulation-sequencer.png)

Add a **Step sequencer**, and draw across the steps. For one step, click it and type its value.

- **Count** is the number of steps, up to 64, and **Length** the time each lasts. Without **Sync** it is a rate.
- **<** and **>** move all steps by one place.
- **Direction**: forward, backward, there and back, or in random order.
- **Glide** slides from step to step, and **Randomness** mixes in chance.

## Random

![A random Modulator](pictures/modulation-random.png)

Add a **Random** Modulator, and choose under **Character** how it moves:

- **Drift** goes slowly and smoothly to one random value after another.
- **Wander** is smooth too, but stays near where it was for a while. **Step Size** is how far it may go at a time.
- **Turbulence** is Drift with small, fast motion on top.
- **Hold** jumps to a new value and stays there. **Glide** makes it slide.

**Length** is the time to each new value. Without **Sync** it is a rate.

A song sounds the same each time you play it from the start. If you don't like what chance has given you, click **Reseed** until you do; undo brings the one before back.

## One for each note

On a MIDI Track, an envelope, an LFO, a step sequencer or a random Modulator can have a copy for each note: click **Per voice**. In a chord, each note then has its own movement from its own start. A new envelope on a MIDI Track is per voice from the beginning.

This needs a control that can differ from note to note:

- parameters of CLAP Instruments that allow it
- the pitch of a [CV voice](cv-and-sync.md#play-notes-over-cv)
- the settings of another per-voice Modulator on the track

Everything else has one value for all notes. The mapping then says *Mono*, and the control follows the most recent note.

A MIDI Track has more CV, under *Notes and voices*, to map like the rest: **Note velocity** (N1), **Note pitch** (N2), and **Note random** (N3), a new random value for each note.

## Clip Modulation

**Clip Modulation**, under **+ Add** too, is a module whose curve is drawn in each clip of its track. See [Automation in a clip](timeline.md#automation-in-a-clip).

## CV voices that move something

The pitch, the gate and the velocity of each voice of a [pitch and gate device](cv-and-sync.md#play-notes-over-cv) are in the left panel as well. Map them in the same way, for example the velocity of a note to the volume of another track.
