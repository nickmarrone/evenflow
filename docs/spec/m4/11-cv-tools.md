# CV tools

The small helpers of a modular, in Evenflow: turning a voltage down or over, joining gates, holding, choosing by chance, moving between keyframes, and curves of any number of segments. The user asked for them on 2026-12-23; how they work here is *(proposed)*, all of it.

They are not only for voltages. A CV tool is a Modulator with *inputs*: Sources go in, and what comes out is a Source again, for a CV output, a filter, a fader or the next tool. So a patch of them works the same whether the modular is plugged in or not.

## What all of them share

- **TOOL-1** A *CV tool* is a Modulator that works out its output from inputs. It belongs to a track, a Stack or the Project, and everything that every Modulator does goes for it too ([MOD-17](../m2/04-modulators.md) to [MOD-20](../m2/04-modulators.md)). It runs sample by sample, and what it sends to a CV output is on the sample ([MOD-13](../m1/09-modulation.md), [CV-5](../m1/07-cv-and-sync.md)).
- **TOOL-2** Each input is a Destination from −1 to +1. Any number of Sources can be mapped to it and add up; it stops at the ends. An Amount of 100 % lets a Source through as it is, one of −100 % turns it over. The input's own control is a steady value under them, so an input with no Source is a constant.
- **TOOL-3** A *gate input* is on or off. It goes on when what arrives rises above +50 %, and off when it falls below +40 %, so that a slow or noisy curve does not make it chatter. Instead of a Source it can take any trigger of [MOD-21](../m2/04-modulators.md): notes, launches, the transport, or a button. A gate that a tool puts out is 0 or +1.
- **TOOL-4** A tool can have several outputs. Each is a Source with a name and a tag of its own, and is mapped, shown and found by itself.
- **TOOL-5** Tools can feed each other in any order, loops included. Without a loop, a chain of them adds no delay; a loop is one block late where it closes ([MOD-15](../m1/09-modulation.md)).
- **TOOL-6** A tool has one value for all notes. A per-voice Source is heard in it through the most recent note ([VOX-4](../m2/04-modulators.md)).
- **TOOL-7** Whatever is random in a tool is the same each time the Project is played from the start, and can be reseeded ([RND-5](../m2/04-modulators.md), [RND-8](../m2/04-modulators.md)).

## Level and shape

- **TOOL-8** *Attenuverter*: 1 to 8 channels, each with an input, a *level* from −100 to +100 % and an *offset* from −100 to +100 %. Each channel has an output, and *Mix* is the sum of all channels. All outputs stop at −1 and +1.
- **TOOL-9** An *Invert* button on a channel turns its level over. A new Attenuverter has one channel, at 100 %; the list of tools also offers an *Inverter*, which is one at −100 %.
- **TOOL-37** *VCA*: one input, one output and a *level* that says how much gets through, from 0 to 100 %. The level has an input of its own, and *Amount*, from −100 to +100 %, says how far that opens the VCA, or closes it. *Response* is one of:
  - *Linear* (default): at half the level, half gets through;
  - *Exponential*: the level goes evenly in decibels over 60 dB, and to nothing at 0, so that it opens late and closes fast;
  - *Logarithmic*: Exponential the other way round, so that it opens fast and closes late.

  The level stops at 0 and 100 %, so it never turns the input over.
- **TOOL-36** *Mixer*: 1 to 8 channels, 4 to begin with. Each is a VCA (TOOL-37) with a level, an Amount, a Response and an output of its own. With *Add to next* on, a channel goes into the channel after it instead of standing alone, so four channels are four VCAs, a mixer of four, or two of two. *Add to next* is on in a new Mixer, whose last output is then the mix of all.
- **TOOL-10** *Rectifier*: one input and three outputs at once: *Positive* (what is below 0 becomes 0), *Negative* (what is above 0 becomes 0, and the rest is turned over) and *Full* (what is below 0 is turned over). The zero line can be moved, from −100 to +100 %.
- **TOOL-11** *Slew*: the output follows the input no faster than *rise* and *fall* allow, each 0 to 60 s for the whole way, or synced, with one curve for each as in the envelope ([ENV-3](../m2/04-modulators.md)).
- **TOOL-12** *Quantizer*: the output is the nearest step of a scale. The scale is a choice of the 12 semitones, or 2 to 64 equal steps. With a gate input in use it changes only when the gate goes on. A second output sends a short gate at each new step. Its semitones count ±1 as five octaves up and down, as the pitch of a note does ([VOX-2](../m2/04-modulators.md)), so a CV input at 1 V per octave is in tune with it.

## Gates

- **TOOL-13** *Logic*: 2 to 4 gate inputs, and outputs for *And*, *Or* and *Xor* and for the opposite of each. *Xor* is on while an odd number of inputs is on.
- **TOOL-14** Logic also has *Higher* and *Lower*: the highest and the lowest of the inputs as they arrive, not as gates.
- **TOOL-15** *Compare*: a gate that is on while its first input is above its second, with a margin from 0 to 50 % that keeps it from chattering, and the opposite gate.
- **TOOL-16** *Divider*: counts the gates that come in and lets every 2nd to 64th through, with a *shift*, and a reset input. It has 1 to 8 outputs, each with a number of its own.
- **TOOL-17** *Chance*: a gate comes in and goes out by one of 2 to 8 outputs, chosen at random. Each has a *weight*; with two, one *Balance* from 0 to 100 % sets both. Weights and Balance are Destinations.
- **TOOL-18** Chance has two switches. *Change sides*: the draw decides whether to stay with the output of last time or go on to another. *Stay on*: the chosen output is on until another is chosen, instead of only as long as the gate.

## Holding

- **TOOL-19** *Hold* has an input and a gate input. In the mode *Sample* it takes the input's value on the sample at which the gate goes on, and keeps it until the next time. In the mode *Track* it follows the input while the gate is on, and keeps the last value while it is off.
- **TOOL-20** With no Source at its input, Hold in the mode *Sample* takes a random value. *Glide*, 0 to 10 s, is the time to move over to a new value.

## Keyframes

- **TOOL-21** *Keyframes*: 1 to 16 channels, each with an input, a level and an output, and *Mix*, the sum of all. The output is the input times the level; a channel with no Source puts out the level itself. A new one has 4 channels.
- **TOOL-22** A *keyframe* keeps the levels of all channels at one place between 0 and 100 %. *Position*, a control and a Destination, says where between them it is, and the levels move from keyframe to keyframe as Position does. There are 0 to 64.
- **TOOL-23** Each channel has the way it moves between keyframes: *step*, *straight*, *smooth*, or a bend from −100 to +100 %.
- **TOOL-24** With Position on a keyframe, turning a level changes that keyframe; elsewhere, it is a try until *Add* makes a keyframe of it. Keyframes are dragged, copied and removed on a line under the channels.
- **TOOL-25** A gate output is on for 5 ms whenever Position passes a keyframe.

## Segments

- **TOOL-26** *Segments*: a curve of 1 to 64 segments in a row, as many as the user likes, added, removed and moved at any time. A new one has 3.
- **TOOL-27** Each segment is one of:
  - *Ramp*: moves to its *level* in its *time*, with a bend;
  - *Hold*: goes to its *level*, with a *glide*, and stays for its *time*;
  - *Wait*: like Hold, but stays until the gate goes on, or until it goes off, as chosen.

  A time is 0 to 60 s, or synced from 1/64 note to 8 bars. Level, time, bend and glide are Destinations. A segment's level can also be an input, so that what arrives is let through while the segment runs.
- **TOOL-28** The gate input starts it at the first segment. A *loop* can be set over any run of segments, one alone included: it goes round while the gate is held, or for ever if the user says so. When the gate goes off it goes on with the first segment after the loop. With no gate in use and a loop over all, it is an LFO of the user's own shape.
- **TOOL-29** *Steps*: instead of running by itself, each gate moves it on by one segment, forward, backward, there and back, or at random. So it is a step sequencer whose steps can be ramps.
- **TOOL-30** Beside the curve there is a gate output for each segment, on while that segment runs, and one that sends a short gate at the end of the last.
- **TOOL-31** Started again before its end it goes on from the value it has, so that it never jumps, unless *From zero* is on ([ENV-5](../m2/04-modulators.md)).

## In the window

- **TOOL-32** The tools stand under *CV tools* in the list from which Modulators are added. Each has a card with its inputs at the left, its outputs at the right and a moving picture of what it does: the curve and the place in it, the output that was chosen, the gates that are on.
- **TOOL-33** In Patch view each input and output is a jack, so tools are patched by dragging cables ([UI-94](../look/04-modulation.md)).
- **TOOL-34** The card of a CV level shows each mapping on it with its Source, a strength from −100 to +100 % and *Invert*, so a voltage is turned down or over where it leaves. It is the same Amount as in the Source's list.
- **TOOL-35** Keyframes and Segments are drawn and changed with the mouse and from the keyboard, and scroll sideways when they do not fit. One stroke is one undo step.

## From the modular

- **CV-36** The user marks an input channel of the audio device as a *CV input* in the settings. It has a *span*, the voltage that the interface reads as digital full scale, and a calibration of two points as an output has ([CV-2](../m1/07-cv-and-sync.md), [CV-3](../m1/07-cv-and-sync.md)); both stay on the computer.
- **CV-37** Each CV input is a Source of the Project, sample by sample. +5 V gives +1 and −5 V gives −1 unless another range is set, and beyond it stops there. It has *Smooth*, 0 to 1 s, off by default. As a gate it goes by TOOL-3, so 0 and 5 V are off and on.
- **CV-38** *Test* shows whether an input holds a steady voltage: the user plugs in a constant one, and Evenflow says how much of it is left after 10 s. An input that loses it can still be used for gates and clocks, and Evenflow says so.
- **CV-39** A missing CV input reads 0 V, is named as missing, and is found again by its name.
- **SYNC-17** The clock that Evenflow follows ([SYNC-10](../m1/07-cv-and-sync.md)) may be a CV input: a pulse each 1, 2, 4, 8, 12, 24 or 48 to the quarter note. The tempo is smoothed, lost and found as with MIDI clock ([SYNC-11](../m1/07-cv-and-sync.md), [SYNC-13](../m1/07-cv-and-sync.md)).
- **SYNC-18** A second CV input can be its *reset*: the next pulse is then the start of the song, or of the loop range if that is on. A third can be *run*, which starts and stops the transport. Without one, the first pulse starts it if the user allows that.

## Performance

- **PERF-20** 64 CV tools of four channels or segments each, all mapped, use at most 10 % of one core at 48 kHz and 128 frames.

## Not in milestone 4

Recording voltages as automation or as a curve of a clip, tools with a copy for each voice, and dragging the end of the hatching on a control to change an Amount, on which the user was not sure.
