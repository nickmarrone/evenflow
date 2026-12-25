# CV

The small helpers of a modular, in Evenflow: turning a voltage down or over, joining gates, holding, choosing by chance, moving between keyframes, sequencing gates, and curves of any number of segments. The user asked for them on 2026-12-23, and settled the model on 2026-12-24: everything here is *CV*, measured in volts, an octave is always one volt, triggers are gates in cables, and two modules agree on whether notes or CV go between them. The rest of how they work here is *(proposed)*.

They are not only for a modular. What comes out of a module goes to a hardware output, a filter, a fader or the next module. So a patch of them works the same whether the modular is plugged in or not.

## CV

- **TOOL-42** A *CV* signal is a voltage: the number it carries is in volts. **One octave is always 1 V**, wherever pitch is carried, and 0 V is the C at MIDI note 60. Between modules nothing rescales it. Every input and output stops at a *limit*, so that a loop cannot grow for ever: ±10 V, unless the Project sets another, from ±5 to ±100 V. What is beyond it is cut off, as in a modular.
- **TOOL-43** Every output says whether it is *unipolar* or *bipolar*, and what its usual range is:

  | Output | Range |
  |---|---|
  | Envelope, follower, velocity, Macro | 0 to 10 V |
  | LFO, step sequencer, random, noise, Clip Modulation | −5 to +5 V |
  | Gate | 0 or 10 V |
  | Pitch | 1 V per octave, bipolar; for TOOL-44 it counts as −5 to +5 V |

  Where it is not fixed by its meaning, as it is for pitch, the user can choose another: 0 to 5, 0 to 8, 0 to 10, −5 to +5 or −10 to +10 V. Level and Bias ([MOD-20](../m2/04-modulators.md)) work within that range. A module that only changes what arrives, such as an Attenuverter, is bipolar unless the user says otherwise.
- **TOOL-44** On a control of Evenflow, such as a volume or a cutoff, the range of the output counts as its full swing: at 100 % an envelope of 0 to 10 V and an LFO of −5 to +5 V both move the control over all of its way ([MOD-2](../m1/09-modulation.md)). A voltage beyond the range moves it further, up to its end.
- **TOOL-45** On a control that is a pitch or a frequency, a mapping can be switched to *1 V/oct*. It then moves the control by exactly one octave for each volt, whatever its range, and has no strength.
- **TOOL-3** A *gate* is a CV that jumps between 0 and 10 V. An input that wants a gate goes on when what arrives rises above 2 V, and off when it falls below 1 V, so that a slow or noisy curve does not make it chatter, and a gate of 5 V from outside works too. Struck again while it is on, a gate falls and rises on the same frame, and the input starts anew.
- **TOOL-38** CV is not audio. It is worked out once every 16 frames, 3000 times a second at 48 kHz, and goes in a straight line in between. Where the audio or a hardware output takes it over, the line is followed on every frame, so that nothing steps. This goes for the LFOs, envelopes and automation there are too ([Q16](open-points.md#q16)); an LFO faster than 40 Hz and the pitch and gate device stay on every frame.
- **TOOL-39** What is sudden keeps its own frame: a gate that goes on or off, a value that Hold takes, a step, a jump. So a gate reaches a hardware output on the sample, though the module is worked out only every 16 frames. The points lie on the same frames of the song whatever the buffer size.
- **TOOL-40** Audio does not go through a module, and CV is not heard as sound. To move from one to the other there are the Follower, which makes CV of audio, and every control that CV moves.
- **TOOL-46** The window says *CV* for all of this: the list of what moves things is headed *CV*, and what is in it is a *CV module* or one of its outputs. The channels of the audio interface are *Hardware CV out* and *Hardware CV in*, in place of *CV output* and *CV input*.

## Modules

- **TOOL-1** A *CV module* has any number of inputs and outputs. The LFO, envelope, follower, step sequencer and random there are become such modules, and all that every Modulator does goes for each of them ([MOD-17](../m2/04-modulators.md) to [MOD-20](../m2/04-modulators.md)). A module belongs to a track, a Stack or the Project.
- **TOOL-2** Any number of cables can go into an input, and add up. Each is a Modulation Amount, with a strength from −100 to +100 %; a new one between two modules has 100 %, which lets the voltage through as it is, and −100 % turns it over. The input's own control is a steady voltage under them, from −10 to +10 V.
- **TOOL-4** Each output has a name and a tag of its own, and is mapped, shown and found by itself. The letters of the new modules' tags ([MOD-23](../m2/04-modulators.md)): A an Attenuverter, K Notes to CV, V a VCA, W a Rectifier, G Logic, P Compare, D a Div / Mult, B a Bernoulli Gate, Z Noise, H Hold, S a Slew, U a Quantizer, Y Keyframes, I Segments, T a Gate sequencer, after its triggers, and J a Hardware CV in, after its jack *(proposed)*.
- **TOOL-5** Modules can feed each other in any order, loops included. Without a loop, a chain of them adds no delay; a loop is 16 frames late where it closes, a third of a millisecond, whatever the buffer size. So it sounds the same live and in an export. Only a loop that goes through audio is one block late ([MOD-15](../m1/09-modulation.md)).
- **TOOL-6** A CV cable carries one voice, a notes cable any number (TOOL-49). The LFOs, envelopes, step sequencers and randoms that are per voice stay so ([VOX-1](../m2/04-modulators.md)); in any other module such a one is heard through the most recent note ([VOX-4](../m2/04-modulators.md)). The pitch, velocity and random value of a note are at an input of a module, or where notes are made of them, on the note's own frame, and are not moved over to in a few milliseconds as a control is *(proposed)*.
- **TOOL-7** Whatever is random in a module is the same each time the Project is played from the start, and can be reseeded ([RND-5](../m2/04-modulators.md), [RND-8](../m2/04-modulators.md)).
- **TOOL-47** What starts a module is a gate that comes to it by cable. The notes of a track, the launches on a track and the transport are gates that can be patched anywhere, beside those of modules and of a Hardware CV in. This takes the place of the trigger setting ([MOD-21](../m2/04-modulators.md)). A new module is patched to what is usual for it: an envelope on a MIDI Track to the notes, on another track to the launches, and everything else to the transport. So an LFO, a sequencer or the modular can start an envelope. The gate of notes brings their velocity along, unless something else is patched to the module's *Velocity*.

## Notes and CV

Notes stay notes in Evenflow: in clips, in the piano roll and on their way to an Instrument they have a start, a length, a pitch and a velocity. CV and notes meet in the cables.

- **TOOL-48** There are two kinds of cable: *CV* and *notes*. Each output has a list of what it can send, and each input of what it can take. When the two are joined, the cable carries notes if both can, and CV if not. Joining what has nothing in common is refused, with the reason.
- **TOOL-49** A *notes* cable carries the starts and ends of notes with pitch and velocity, any number at once. So a chord goes through a Quantizer as a chord.
- **TOOL-50** The cable shows which of the two it carries, by its look and in words. The user can switch it where both work. It is saved with the Project, and never changes by itself, whatever is changed at either end; a cable that no longer fits says so and carries nothing.
- **TOOL-51** What takes notes is the input of a MIDI Track, of a Stack's Layer and of each module that says so. It takes CV as well, and then has three jacks, *Pitch*, *Gate* and *Velocity*:
  - a note starts when the gate goes on, at the pitch of that moment, and ends when it goes off;
  - when the pitch gets to another semitone while the gate is on, the note ends there and the next one starts;
  - with nothing in *Gate*, each new semitone starts a note, held until the next;
  - with nothing in *Velocity*, the velocity is 100.
- **TOOL-52** Notes made this way are as if they had been played: they sound beside those of the clip, on their frame, and are recorded on an armed track ([REC-23](02-recording.md)).
- **TOOL-53** A pitch between two semitones is kept in CV. In notes it is kept where the Instrument can tune single notes, and else goes to the nearest semitone, which the cable says.
- **TOOL-54** *Notes to CV*: takes notes, and puts out *Pitch*, *Gate*, *Velocity* and *Random* of one of them: the most recent (default), the lowest or the highest. The notes of a MIDI Track have the same four outputs without a module ([VOX-2](../m2/04-modulators.md)). For several voices on several hardware outputs there is the pitch and gate device ([CV-10](../m1/07-cv-and-sync.md)).

For example, random notes in a scale: *Noise* goes to *Hold*, that to the *Quantizer*, and that to a synth. A *Gate sequencer* goes to the gate of Hold and to that of the Quantizer. The same Quantizer can go to an oscillator of the modular as CV, beside it.

## Level and shape

- **TOOL-8** *Attenuverter*: a mixer that can turn over what goes into it, of 1 to 8 channels, 4 to begin with *(proposed)*. Each channel has an input, a *level* with an input for CV, an output, and a switch: *+* only mixes, with a level from 0 to 100 %, and *±* also turns over, from −100 to +100 %. A new channel is at *+* and 100 % *(proposed)*. The mix has an *offset* from −10 to +10 V *(proposed)*.
- **TOOL-9** Beside the outputs of its channels, the Attenuverter has an output *Mix*, as the VCA does: the sum of the channels. One whose own output is patched is not in it, so that it can be used by itself *(proposed)*. The list of modules also offers an *Inverter*, which is an Attenuverter of one channel at −100 %.
- **TOOL-37** *VCA*: 1 to 8 channels, 4 to begin with *(proposed)*, and *Mix* (TOOL-9). Each channel has an input, an output and a *level* that says how much gets through, from 0 to 100 %, with an input for CV. How far that opens the channel, or closes it, is the strength of its cable. *Response*, of each channel, is one of:
  - *Linear* (default): at half the level, half gets through;
  - *Exponential*: the level goes evenly in decibels over 60 dB, and to nothing at 0, so that it opens late and closes fast;
  - *Logarithmic*: Exponential the other way round, so that it opens fast and closes late.

  The level stops at 0 and 100 %, so it never turns the input over. 10 V at the level's input open it all the way at a strength of 100 %; a new channel's level is 0 %, so that it stays closed until something opens it *(proposed)*.
- **TOOL-36** There is no mixer beside these two: the Attenuverter mixes at a level, the VCA at one that CV shapes *(proposed)*.
- **TOOL-10** *Rectifier*: one input and three outputs at once: *Positive* (what is below 0 becomes 0), *Negative* (what is above 0 becomes 0, and the rest is turned over) and *Full* (what is below 0 is turned over). The zero line can be moved, from −10 to +10 V.
- **TOOL-11** *Slew*: the output follows the input no faster than *rise* and *fall* allow, each 0 to 60 s for 10 V, or synced, with one curve for each as in the envelope ([ENV-3](../m2/04-modulators.md)). The curve bends the way to a new value, and not how long it takes *(proposed)*.
- **TOOL-12** *Quantizer*: what comes out is the nearest step of a scale. The scale is a choice of the 12 semitones, 1/12 V each, or 2 to 64 equal steps to the octave, and has a root. With a gate patched in, it takes a new step only when that goes on. Without one, it stays at its step until the input is a little beyond the middle to the next, so that one that wavers there does not chatter; and with no semitone chosen it is as if all were *(proposed)*. It takes notes or CV, and sends either (TOOL-48):
  - as notes, one for each new step, or for each gate if there is one, as long as that is on;
  - as CV, *Pitch*, and *Gate*, which is that of its input, or 5 ms at each new step without one.

  Each note that comes in goes on to the step that is nearest to it, at once and with its velocity; two on one step are one note, which ends with the last of them. As CV that is the most recent note, unless something is patched to its input or its gate, which then goes before it. Its input and its gate are where CV comes in, so it has no jacks for notes beside them, and a new one on a MIDI Track takes that track's notes only by a cable. A notes cable that would lead the notes round is refused *(proposed)*.

## Gates

- **TOOL-13** *Logic*: two inputs, *A* and *B*, which take gates and CV, and outputs for *And*, *Or* and *Xor* and for the opposite of each. A switch says what they put out. With *Gates* (default), A and B are read as gates (TOOL-3), and *Xor* is on while one of the two is on and the other off.
- **TOOL-14** With *CV*, the outputs of Logic are voltages: *And* is the lower of A and B, *Or* the higher, *Xor* how far they are apart, and the opposite of each is the same turned over *(proposed)*.
- **TOOL-15** *Compare*: a gate that is on while its input *A* is above its input *B*, with a margin from 0 to 5 V that keeps it from chattering, and the opposite gate. *B* also has a control, so that A can be compared with a steady voltage.
- **TOOL-16** *Div / Mult*: makes slower or faster gates of those that come in. It has one input, a reset and one output, and a switch says which it does:
  - *÷* counts the gates and lets every 2nd to 64th through, with a *shift*. The first gate after a reset goes through, or with a shift one so many later *(proposed)*;
  - *×* puts out 2 to 64 gates for each that comes in, evenly spread over the time between the last two, with a *length* in percent. Each gate that comes in starts them anew, so that it stays in time; until there have been two since the start or a reset, one goes out for each *(proposed)*.

  By how much, shift and length have inputs for CV. A new one is reset by the start of the transport (TOOL-47).
- **TOOL-17** *Bernoulli Gate*: a gate comes in and goes out by one of two outputs, *Heads* and *Tails*, chosen at random. *Balance*, from 0 to 100 %, with an input for CV, says how often it is Tails *(proposed)*.
- **TOOL-18** The Bernoulli Gate has two switches. *Change sides*: the draw decides whether to stay with the output of last time or go on to the other. *Stay on*: the chosen output is on until the other is chosen, instead of only as long as the gate.

## Sequencing gates

- **TOOL-55** *Gate sequencer*: 1 to 8 rows of 1 to 64 steps, each row with a number of steps of its own. A new one has one row of 16. Each step is on or off, and has:
  - a *length*, from 1 to 100 % of the step, or *tied* to the next one, so that the gate stays on over both;
  - a *chance* from 0 to 100 %;
  - *repeats*, 1 to 8 gates evenly spread over the step;
  - a velocity, 1 to 127.
- **TOOL-56** *Length* for the whole sequencer, from 0 to 200 %, makes all gates shorter or longer, and is an input for CV. At 0 % each gate is a trigger, 5 ms long; the user can set 1 to 100 ms. A gate that would reach into the next step that is on ends just before it, unless it is tied. A step that is tied to one that is off ends with it *(proposed)*.
- **TOOL-57** It runs in time with the transport, at a note value from 1/64 to 1 bar for each step, or goes on by one step with each gate at its *Clock*. The length of a step is then the time between the last two, and until there have been two the note value it is set to *(proposed)*. *Reset* takes it back to the first step: the next one is that *(proposed)*. *Direction* is as in the step sequencer.
- **TOOL-58** Each row has a gate and a velocity output. A row can also send notes (TOOL-48): it then has a pitch of its own, so that the rows play a drum kit.
- **TOOL-59** The step sequencer there is gets a *Gate* output too, with a length for each step and *Length* as here, and its values can be set in semitones. A step whose length is 0 % has no gate, and a new one has 50 %; in semitones, the random values are whole ones too *(proposed)*. So one module plays a melody by itself.

## Holding

- **TOOL-19** *Hold* has an input and a gate input. In the mode *Sample* it takes the input's value on the sample at which the gate goes on, and keeps it until the next time. In the mode *Track* it follows the input while the gate is on, and keeps the last value while it is off.
- **TOOL-20** With nothing at its input, Hold in the mode *Sample* takes a random value from −5 to +5 V. *Glide*, 0 to 10 s, is the time to move over to a new value.
- **TOOL-60** *Noise*: noise as CV, from −5 to +5 V, with a *Color*: *White* (default), where each value has the same chance and what Hold takes is a new value each time, however fast it is sampled; *Pink* and *Brown*, which move more slowly; and *Blue*, which moves faster *(proposed)*.
- **TOOL-71** Random has an *Algorithm*, in place of the *Character* of [RND-1](../m2/04-modulators.md). Its settings are those that the algorithm uses. Beside the four there are, *Drift*, *Wander*, *Turbulence* and *Hold*, there are *(proposed)*:
  - *Bell*: like Hold, but values near the middle come more often than those at the ends;
  - *Shuffle*: goes through 2 to 64 values, evenly spread over the range, in a random order, each once before any comes again;
  - *Loop*: repeats a pattern of 1 to 64 random values. *Change*, 0 to 100 %, is the chance that a value is drawn anew as it comes round: at 0 % the pattern stays as it has become, at 100 % it never repeats. A gate at its reset starts the pattern from its first value and does not bring back the old one;
  - *Bursts*: stands still, and at random moments jumps about for a short while, 8 values in one step. *Density* says how many of the steps are such a burst;
  - *Chaos*: circles round one side and goes over to the other at moments that cannot be foreseen, without a jump, about one circle in each step.

## Keyframes

- **TOOL-21** *Keyframes*: 1 to 16 channels, each with an input, a level and an output, and *Mix*, the sum of all. The output is the input times the level; a channel with nothing at its input puts out the level itself, from 0 to 10 V. A new one has 4 channels.
- **TOOL-22** A *keyframe* keeps the levels of all channels at one place between 0 and 100 %. *Position*, a control with an input for CV, says where between them it is, and the levels move from keyframe to keyframe as Position does. There are 0 to 64.
- **TOOL-23** Each channel has the way it moves between keyframes: *step*, *straight*, *smooth*, or a bend from −100 to +100 %.
- **TOOL-24** With Position on a keyframe, turning a level changes that keyframe; elsewhere, it is a try until *Add* makes a keyframe of it, or until Position is moved by its control *(proposed)*. CV at a level moves it from where the keyframes have it *(proposed)*. Keyframes are dragged, copied and removed on a line under the channels.
- **TOOL-25** A gate output is on for 5 ms whenever Position passes a keyframe, or comes to one *(proposed)*.

## Segments

- **TOOL-26** *Segments*: a curve of 1 to 64 segments in a row, as many as the user likes, added, removed and moved at any time. A new one has 3, up to 10 V, a wait at 5 V until the gate goes off, and down to 0 V; the range of its output is then 0 to 10 V, not −5 to +5 V *(proposed)*. What is patched to a segment goes with it when it is moved *(proposed)*.
- **TOOL-27** Each segment is one of:
  - *Ramp*: moves to its *level* in its *time*, with a bend;
  - *Hold*: goes to its *level*, with a *glide*, and stays for its *time*;
  - *Wait*: like Hold, but stays until the gate goes on, or until it goes off, as chosen.

  A time is 0 to 60 s, or synced from 1/64 note to 8 bars. A level is from −10 to +10 V. Level, time, bend and glide have inputs for CV. A segment's level can also be an input, so that what arrives is let through while the segment runs.
- **TOOL-28** The gate input starts it at the first segment. A *loop* can be set over any run of segments, one alone included: it goes round while the gate is held, or for ever if the user says so. When the gate goes off it goes on with the first segment after the loop, at once, from wherever it is before that *(proposed)*. A gate that comes while it waits for one moves it on, and does not start it again *(proposed)*. With no gate in use and a loop over all, it is an LFO of the user's own shape.
- **TOOL-29** *Steps*: instead of running by itself, each gate moves it on by one segment, forward, backward, there and back, or at random, round all segments, or only those of the loop if there is one *(proposed)*. So it is a step sequencer whose steps can be ramps.
- **TOOL-30** Beside the curve there is a gate output for each segment, on while that segment runs, and the three of TOOL-66. By steps a segment runs until the next one, and *EOC* comes after each round *(proposed)*.
- **TOOL-31** Started again before its end it goes on from the value it has, so that it never jumps, unless *From zero* is on ([ENV-5](../m2/04-modulators.md)).
- **TOOL-66** An LFO, an envelope and Segments each have three gate outputs beside the voltage: *Rise*, on while it goes up, *Fall*, on while it goes down, and *EOC*, a trigger of 5 ms at the end of each cycle. While the voltage stands still, as in the sustain of an envelope, neither Rise nor Fall is on, and a jump switches from one to the other without a gap *(proposed)*. The cycle of an envelope ends with its release, or with its last stage where it has none; one that is started again before that has no end *(proposed)*. That of Segments ends with the last segment, and with each round of a loop over all of them *(proposed)*.
- **TOOL-67** The envelope has the modes *AD*, *AR*, *ASR*, *ADSR* (default) and *DAHDSR*, which has every stage of [ENV-1](../m2/04-modulators.md). They take the place of those of [ENV-4](../m2/04-modulators.md). Only the stages of the mode are shown *(proposed)*:
  - *AD* rises and falls to 0 at once, however long the gate is on;
  - *AR* rises while the gate is on, falls from the top even if it still is, and falls sooner if it goes off before *(proposed)*;
  - *ASR* rises, stays at the top while the gate is on, and falls after;
  - *ADSR* rises, falls to the sustain level, stays there while the gate is on, and falls after.

  *Loop* works in each mode: while the gate is on, it starts again as soon as it would stand still or end *(proposed)*.

## In the window

- **TOOL-32** The lower area has one more tab, *CV*, beside *Chain*. The Chain is the path of the audio; the CV tab is that of the CV of the selected track, or of the Project: what comes in at the left, the modules in the middle, and at the right what they drive, the Hardware CV outs among them. So the Chain stays free of them. A module is added there with *+ CV module*, and stands in the list at the left of the window too ([Q17](open-points.md#q17)).
- **TOOL-41** A module is a strip as high as the tab, like an effect in the Chain, with its inputs at the left and its outputs at the right. Open, it shows all its settings; folded, only its tag, its name, all its inputs and outputs, and the jacks of those settings that something is patched to. The strips stand side by side in the order the user gives them, and cables join them. Any jack of any module takes any number of cables: out of an output they all carry the same, and into an input they add up. So two outputs can go into one input of a VCA without a mixer between. What a module has to tell apart, as the two sides of Logic or the channels of a VCA, has a jack each. A module has a picture only where that helps to understand what it does, as the notes of a Quantizer or the frequencies of Noise. What is driven outside the tab ends in a label with its name.
- **TOOL-68** The strips stand in one or more rows, one above the other, as in a rack. A module is dragged to its place in any row, or below the last one for a new row, and cables go from row to row. The tab shows as many rows as its height has room for and scrolls to the others; a plug whose other end is out of sight stays, with its tag *(proposed)*.
- **TOOL-69** A button, *Expand*, gives the tab all of the window below the transport while the user works in it, and *Shrink* gives it its former height back. The transport and *Stop all sound* stay in sight.
- **TOOL-70** The Project has CV of its own, which belongs to no track: *Project* beside the tabs shows it, whichever track is selected. Its modules can move any control of any track, Return or Main, play the notes of any MIDI Track, and go to any Hardware CV out. In the CV tab of each track the outputs of the Project's modules stand at the left, to be patched into the track's own *(proposed)*.
- **TOOL-33** Jacks and cables show what kind of signal they carry: a round jack for CV, a square one for a gate, and one with five dots for notes. CV and gates fit each other (TOOL-3); a notes cable is thicker than a CV cable (TOOL-50). Outputs say their range, such as *0–10 V*. In Patch view ([UI-94](../look/04-modulation.md)) the inputs and outputs of the modules have the same jacks.
- **TOOL-34** The card of a CV level shows each mapping on it with where it comes from, a strength from −100 to +100 % and *Invert*, so a voltage is turned down or over where it leaves. It is the same Amount as in the list of the output. An output can also be patched straight to a Hardware CV out, which then has its voltage exactly, as far as the interface goes ([CV-4](../m1/07-cv-and-sync.md)). That is a module of its own, *Hardware CV Out* (O1), which names the channel and adds to what else goes there ([CV-20](../m1/07-cv-and-sync.md)) *(proposed)*.
- **TOOL-35** Keyframes and Segments are drawn and changed with the mouse and from the keyboard, and scroll sideways when they do not fit. One stroke is one undo step.

## Scope

- **TOOL-61** The *Scope* is a window of its own that shows up to 4 CV signals over time, one colour each, on a grid in volts. A gate is shown as one, and a pitch can be read as a note. It opens with *Scope* in the CV tab, or from the menu *View* (Ctrl+Shift+O) *(proposed)*. It can be moved and resized, and stays open while the user works anywhere in the app.
- **TOOL-62** Any output, any cable and any Hardware CV in or out can be shown: by dragging its jack or its plug into the Scope, which leaves what is patched as it is and draws no cable, or with *Show in Scope* in its menu. A cable shows what arrives, after its strength. The signals can be of different tracks, so that these can be compared: each says which track it is of, and stays when another track is selected. The menu of a trace has the outputs of every track too *(proposed)*. One trace can follow whatever is selected.
- **TOOL-63** Time across goes from 5 ms to 30 s, or a number of beats or bars, in line with the transport. Volts are ±10 V, or fitted to each signal.
- **TOOL-64** It runs freely, or starts each sweep when a chosen signal rises through a chosen voltage, so that a repeating shape stands still. *Hold* stops the picture, and the pointer then reads the time and the volts at a place, and between two places.
- **TOOL-65** Watching changes nothing: it is not part of the sound, is not in undo, and costs nothing while the Scope is closed. Which signals it shows is saved with the Project.
- **TOOL-72** Signals that are looked at together are a *group*, with a name the user gives it. The Scope shows one group at a time, and switches between them. Each has its own signals, time, volts and start. A group can be made, renamed, copied and removed; the last one stays.

## From the modular

- **CV-36** The user marks an input channel of the audio device as a *Hardware CV in* in the settings. It has a *span*, the voltage that the interface reads as digital full scale, and a calibration of two points as an output has ([CV-2](../m1/07-cv-and-sync.md), [CV-3](../m1/07-cv-and-sync.md)); both stay on the computer.
- **CV-37** Each Hardware CV in is CV of the Project, sample by sample, in the volts that arrive. Its range for TOOL-44 is −5 to +5 V unless another is chosen. It has *Smooth*, 0 to 1 s, off by default. As a gate it goes by TOOL-3. It is a module like the others, which names the input, and has an output *Gate* beside the voltage *(proposed)*. Pitch and gate of the modular can go straight to a synth (TOOL-51).
- **CV-38** An input has a choice *Passes*: *Steady voltages* (default) or *Changes only*, for one that does not hold a voltage. *Test* finds out which: the user plugs in a constant one, and Evenflow says how much of it is left after 5 s, and sets it.
- **CV-40** With *Changes only*, a gate goes on at a sudden rise and off at a sudden fall, instead of by its level, so that a long gate holds although its voltage has leaked away. Clocks, resets and triggers work the same way. Sudden is a change by more than 2 V within about 2 ms, and it is the output *Gate* that goes by it *(proposed)*. As a curve, such an input says that it only follows what moves faster than about 10 Hz.
- **CV-39** A missing Hardware CV in reads 0 V, is named as missing, and is found again by its name.
- **SYNC-17** The clock that Evenflow follows ([SYNC-10](../m1/07-cv-and-sync.md)) may be a Hardware CV in: a pulse each 1, 2, 4, 8, 12, 24 or 48 to the quarter note. The tempo is smoothed, lost and found as with MIDI clock ([SYNC-11](../m1/07-cv-and-sync.md), [SYNC-13](../m1/07-cv-and-sync.md)). It has an offset as a MIDI port has, and is followed whatever the MIDI ports say. With fewer than 12 pulses, a change of tempo is known two pulses late: what the song is then off by more than 100 ms it makes up with a jump. A silence is as long as two pulses, if that is more than a second *(proposed)*.
- **SYNC-18** A second Hardware CV in can be its *reset*: the next pulse is then the start of the song, or of the loop range if that is on. A third can be *run*, which starts and stops the transport. Without one, the first pulse after a silence starts it if the user allows that. The modular does not know where the song is, so playing starts where Evenflow stands, on a pulse: *Play* and launches wait for the next one, and so does the transport as *run* goes on. A reset up to 2 ms after a pulse counts with that pulse. While the transport is stopped, a reset takes it to the start at once *(proposed)*.

The line inputs of the UltraLite mk3 are of the second kind: a step falls to a third in 65 ms and is gone after about a second, while its line outputs and S/PDIF hold a voltage (measured in the user's own driver for it). So with it, clocks, gates and triggers from the modular work, and steady voltages and slow LFOs do not. Those need another interface, or come from VCV Rack.

## Performance

- **PERF-20** 64 CV modules of four channels or segments each, all mapped, use at most 2 % of one core at 48 kHz and 128 frames.

## Not in milestone 4

Recording voltages as automation or as a curve of a clip, a copy of the new modules for each voice, and dragging the end of the hatching on a control to change an Amount, on which the user was not sure.
