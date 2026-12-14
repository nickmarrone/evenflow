# Modulation

An LFO moves a control by itself, over and over: a tremolo, a filter that opens every four bars, a voltage that sways. In Evenflow an LFO can move nearly everything.

![An LFO on the Pad track that moves its volume](pictures/modulation.png)

The panel at the bottom of the window has the LFOs on the left, and on the right the settings of the selected one and what it moves.

## Make an LFO move something

1. Click a track's name, then **+ Track LFO**.
2. Click **Map** beside the new LFO. Every control that it can move now shows a button, and **Map** turns into **Cancel**, should you change your mind.
3. Click the button on the control, such as a track's volume. The LFO starts to move it.
4. On the right, the line with the control's name shows how far the LFO moves it. Change the strength.

Do the same again to let the LFO move another control as well.

An LFO can move:

- volume, pan and mute in the mixer
- any parameter of a plugin: open its [parameter list](plugins.md#the-parameter-list), or move the control in the plugin's own window, and after **Map** click the button **Touched**, which names it, in the modulation panel
- the [level of a CV output, and the pitch of a CV voice](cv-and-sync.md)
- the strength of another mapping, so that one LFO fades another in and out

It is shown for the track that it belongs to, but it can move the controls of any track. A **Project LFO** (**+ Project LFO**) is shown whichever track you select. **x** removes an LFO and everything it does.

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

## CV voices as Sources

The pitch, the gate and the velocity of each voice of a [pitch and gate device](cv-and-sync.md#play-notes-over-cv) are in the list on the left as well. Map them in the same way, for example the velocity of a note to the volume of another track.
