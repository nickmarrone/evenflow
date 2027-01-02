# Effects

Evenflow has fifteen effects of its own. Click a track's name, then **+ Device** in its chain, and choose one from the top of the menu. They work on every kind of track, on Main, and in [Stacks](stacks.md).

Every control can be [modulated](modulation.md), but for the few that change how long an effect takes: *Look Ahead*, *Quality*, the flanger's *Through Zero* and the *Time* of hardware. Double-click a control for its default. All of them have [presets](plugins.md#presets), among them some that come with Evenflow.

**Mix** blends the effect with the sound as it came in. A delay or reverb on a Return starts at 100 %, since the track itself is heard beside it, and at 30 % anywhere else. When you switch off a delay or a reverb, it rings out. A delay whose **Feedback** is very high dies away within a few seconds once it is off, and has its **Feedback** back when you switch it on again.

To end a delay or a tail at once, right-click the name of its track in the Grid, or **Main** there, and choose **Clear sound**. It empties the effects and plugins of that track alone, and its clip plays on. For one Device alone, use **Clear** in the tab **Devices** of [Perform](getting-started.md#perform-and-build). If **Freeze** is on, it stays on. To silence everything, use [Stop all sound](grid.md#stop-all-sound).

## Hardware Effect

Sends the sound to gear outside the computer, such as a pedal or a compressor, and brings back what it makes of it. It can stand on any track, Group, Return, on Main and in Layers.

1. Measure the round trip of your interface once: **Settings... > Audio > Measure round trip...**.
2. In the chain, click **+ Device** and pick **Hardware Effect**.
3. Click **No audio out** and choose the output that goes to the gear. Outputs that something else uses are listed with its name and cannot be chosen, since the gear would hear both.
4. Click **No audio in** and choose the input that it comes back on.
5. While the transport is stopped, click **Measure time**. Evenflow sends one click, which you may hear, and sets **Time** to how long the gear took. Most analogue gear takes next to nothing; digital gear takes a few milliseconds.

**Send** and **Return** are the levels to the gear and back, and the two meters show them. **Mix** blends the sound with what went in, which is delayed so that both are in time.

Switched off, or while an output or input is missing, it passes the sound by and sends nothing. The delay stays, so nothing jumps. If you copy it, both use the same cables, and the card says so: choose others for one of them.

## Utility

Gain, **Width** from mono to twice as wide, and a **Phase** switch for each side. **Sides** plays one side on both, swaps them, or makes the sound mono.

## EQ

Three bands, as on a DJ mixer. Each has a level and a **Kill** switch that takes the band out. **Low Split** and **High Split** say where one band ends and the next begins, and **Slope** how sharply.

## Parametric EQ

![The parametric EQ](pictures/effect-eq.png)

Eight bands, all off in a new one. Switch a band on under the picture, then drag its handle: sideways for the frequency, up and down for the gain. The wheel over a handle changes its **Q**, which is how narrow the band is.

- The **type** of a band is a bell, a shelf, a cut or a notch. Cuts take away all that lies below or above.
- **Sides** lets a band work on the left, the right, the middle, or only on what differs between the sides.
- **Listen** plays, while you hold it, just the part of the sound that the chosen band works on.
- **Spectrum** shows the sound before or after the EQ.

## Compressor

![The compressor](pictures/effect-compressor.png)

Turns down what is louder than the **Threshold**. With a **Ratio** of 4:1, a sound 4 dB over it comes out 1 dB over. **Ratio inf:1** lets nothing over it, apart from the first moment.

- **Attack** and **Release** say how fast it turns down and up again. **Auto Release** takes longer after a long loud part.
- **Knee** makes the start of its work gradual.
- **Make-up** brings the level back up; **Auto Make-up** guesses how much.
- **Look Ahead** lets it act before a loud sound comes. Everything else is delayed to fit.
- **Detect** follows the peaks, or the average power (*RMS*).

The graph shows the curve, the level now, and how much was turned down over the last seconds. To let another track drive it, see [Sidechains](routing.md#sidechains).

## Filter

![The filter](pictures/effect-filter.png)

A low pass, high pass, band pass or notch. A new one is a low pass that is fully open: turn down the **Frequency**. **Resonance** stresses what lies at that frequency, up to a long ring. Above 90 % a low or high pass begins to whistle by itself, at the **Frequency**, for as long as something plays into it. **Drive** distorts the sound ahead of the filter.

It can move by itself. **Envelope** opens or, below 0, closes it by how loud the sound is. **LFO** moves it up and down; with **Stereo Phase** the two sides move apart.

## Classic Filter

![The Classic Filter](pictures/effect-classic-filter.png)

Filters after well-known analogue circuits. Where the [filter](#filter) is clean and does everything, each of these has a sound of its own. **Character** chooses one, and the card shows the settings that it has. What you set for one comes back when you return to it.

| Character | What it does | After |
| --- | --- | --- |
| **Ladder** | A low pass that is round and fat, and loses bass as the **Resonance** rises | The Moog transistor ladder |
| **Twin** | A high pass (**Low Cut**) and a low pass, each with its own resonance, which screams when driven | The Korg MS-20 |
| **Sweep** | **Shape** goes from low pass over notch to high pass without a step; **Band Pass** takes what is between. Never whistles | The Oberheim SEM |
| **Smooth Ladder** | A clean ladder that keeps its bass | The ARP 2600 |
| **Four Stage** | A low pass that is smooth and a little nasal, and loses bass as the **Resonance** rises | Filters with transconductance amplifiers, as in Roland's synthesizers |
| **Low Pass Gate** | Closes the highs and the level together, and dies away as wood does | The Buchla 292 |
| **Diode Ladder** | A low pass with a soft corner that squelches, and loses more bass than *Ladder*. Its peak moves up as the **Resonance** rises | The Roland TB-303 |
| **Howl** | Low, band or high pass whose resonance is wild; loud sounds open it further | The Steiner-Parker Synthacon |
| **Raw** | Low or band pass that cannot follow loud highs, with a resonance that clips hard | The Formanta Polivoks |
| **Grit** | Low, band or high pass that is always a little dirty | The EDP Wasp |

- **Resonance** makes *Ladder*, *Twin*, *Smooth Ladder*, *Four Stage*, *Howl* and *Raw* whistle by themselves from 90 %, in tune with the **Frequency**, for as long as something plays into them.
- **Type** chooses what *Howl* and *Grit* let through: the lows, a band or the highs. *Raw* has the lows and a band.
- **Peak** says where the resonance of *Diode Ladder* comes to lie: **At Frequency**, in tune like the others, or as in the **Original**, where it stays lower and the sound is darker.
- **Bass Compensation** brings back the bass that *Ladder*, *Four Stage* and *Diode Ladder* lose. The originals had no such control.
- **Drive** pushes the sound into the circuit, and is taken off again after it.
- The *Low Pass Gate* is played by mapping something to **Open**, such as a gate, an envelope or a [CV module](cv-modules.md): set **Open** to 0 and a short gate gives a plucked sound. **Decay** is how long it takes to close, fast at first and then ever slower. With **Mode** it takes only the highs, or only the level.
- **Quality** says how clean the highs stay, as in the [saturator](#saturator).

## Delay

![The delay](pictures/effect-delay.png)

- **Sync** gives the time in notes, and off in milliseconds. **Link** keeps both sides the same; without it each has its own.
- **Offset** moves the right side a little against the left.
- **Feedback** is how much of each echo comes round again. Above 100 % it builds up, and a limit keeps it from getting out of hand.
- **Low Cut** and **High Cut** make each echo thinner or duller than the one before.
- **Ping-pong** throws the echoes from side to side.
- **Change** says what happens when you change the time: *Glide* bends the pitch, as a tape does, and *Fade* does not.
- **Freeze** keeps what is in the delay going round, and lets nothing new in.

## Reverb

![The reverb](pictures/effect-reverb.png)

**Decay** is how long it takes to die away, and **Size** how large the space is. **Pre-delay** puts a gap before it, which keeps a voice clear. **Early** is the level of the first reflections, and **Density** how close together they are.

**Damping High** and **Damping Low** let the highs and lows die away faster than the rest: twice as fast in the highs is how a new one starts. **Low Cut** and **High Cut** thin out what goes in. **Freeze** holds the sound for as long as it is on.

## Limiter

![The limiter](pictures/effect-limiter.png)

Keeps the sound below **Ceiling**, whatever comes. Turn **Gain** up to make a mix louder, and watch in the graph how much is taken off. Put it last on **Main**.

**Auto Release** finds its own speed. **Between Samples** also catches peaks that only appear once the sound is analogue. **Link** turns both sides down together, so that the picture does not move.

## Gate

Lets sound through only while it is louder than **Threshold**, for example to keep the hi-hat out of a snare's microphone.

- **Hysteresis** makes it close later than it opens, which stops it from fluttering.
- **Range** is how far it turns down, **Hold** how long it stays open after the sound falls.
- **Turn Over** lets through only what is quieter.
- It can listen to another track, as the [compressor](#compressor) can. Whether it is open is also a gate for [CV](cv-modules.md).

## Saturator

![The saturator](pictures/effect-saturator.png)

Adds warmth, and with more **Drive** dirt. **Curve** chooses the kind, and **Bias** adds even harmonics. **Colour** drives the lows or the highs harder. With **Same Loudness** on, more drive does not mean louder, so you can compare fairly.

**Quality** says how clean the highs stay. Higher ones need more power and delay the track a little; **Live** does not delay it.

## Distortion

Two stages one after the other, each with a **Gain** and a **Curve**, a **Low Cut** before them and **Low**, **Middle** and **High** after them. **Tightness** takes lows away between the stages. **Crush** reduces the sound to few **Bits** and a low **Rate**. **Speaker** makes it sound as if through a guitar cabinet.

## Chorus, Phaser and Flanger

Each has an LFO of its own, free or in time with the song. **Stereo Phase** lets it run apart on both sides.

- **Chorus** adds up to four delayed **Voices** a side. Below **Low Dry** the sound stays as it was, so that a bass keeps its place.
- **Phaser** sweeps notches through the sound. More **Stages** make more notches. **Follow Input** lets loud notes move them.
- **Flanger** mixes in a very short delay that moves. With **Through Zero** the delayed sound passes the dry one, as with two tape machines. That delays the track by 5 ms.
