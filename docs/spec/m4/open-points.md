# Open points of milestone 4

Settled by the user on 2026-12-23, each as recommended; [Q16](#q16) to [Q18](#q18), which came up with the answers, on 2026-12-24. Each keeps the choices there were, since they say why. What is only marked *(proposed)* in the files was not asked; it can be changed once it can be used.

### Q1

**Shall takes lie in rows under their track, while the track itself plays ordinary clips?** You record a line five times and want the best of each.

- *Rows under the track:* choosing copies a part of a take onto the track. All editing of the Timeline works on the result, and takes of different lengths and starts are no problem. The rows need height, and moving a clip does not move the takes behind it.
- *Takes inside a clip:* a clip holds its takes, and you choose inside it. They move along with it. But a take that is longer than the clip, or begins earlier, does not fit, and splitting such clips is hard to follow. About two tickets more.
- *No takes yet:* each recording just replaces what was there, and undo is the only way back. Saves about three tickets.

**Decided:** rows under the track ([TAKE-1](03-takes.md)).

### Q2

**While a track is armed, shall the loop range go round during a recording, with a take for each pass?** Today the loop does nothing while recording ([REC-8](../m3/02-grid-and-timeline.md)), and milestone 3 left this to milestone 4.

- *Yes, if a track is armed:* this is how one practises a part into takes. Recording a performance of the Grid with nothing armed stays as it is, so a loop left on by mistake cannot make it write over itself. The rule has an "if" in it.
- *Always:* one rule, but a jam over a forgotten loop keeps only its last pass.
- *Never:* no loop recording.

**Decided:** yes, if a track is armed ([REC-22](02-recording.md)).

### Q3

**Shall a recording lie where it was played, rather than where you heard it?** If you hear yourself through Evenflow you hear yourself late, by about 10 ms at 128 frames, and many players then play ahead without noticing.

- *As played:* right for everything you hear directly: a drum machine, a guitar, the interface's own monitor. If you play ahead, the recording is ahead.
- *As heard:* right for playing ahead, wrong by the round trip for all others.
- *As played, and a switch on each track for as heard.* One more setting to understand.

Sound from a modular that Evenflow itself plays is placed where it belongs in any case.

**Decided:** as played, with the switch ([REC-12](02-recording.md), [REC-13](02-recording.md)).

### Q4

**Shall a hardware input be heard through Evenflow while its track is armed, without being asked?** The UltraLite can also send an input straight to its outputs, without delay.

- *Auto:* you arm a track and hear it, with its effects. If the interface's own mixer passes the input on too, you hear it twice until you switch one of them off.
- *Off:* never twice, but a track that is armed and silent looks broken.

**Decided:** Auto ([TRK-34](01-inputs-and-monitoring.md)). Off is one click away.

### Q5

**When you record notes over notes, shall Slots add to them and the Timeline make a new take?**

- *As asked:* in a Slot you build up a pattern pass by pass, as on a drum machine; on the Timeline you play a line again until it is right. A switch *Add notes* does the other on the Timeline.
- *Always add:* one rule, but a second try piles up on the first.
- *Always replace:* one rule, but no patterns pass by pass.

**Decided:** yes, as asked ([GRID-76](02-recording.md), [REC-25](02-recording.md)).

### Q6

**May you record in a Project that was never saved, with Evenflow keeping the files until you save it?** You decided on 2026-12-13 that a Project without a folder has no recovery copy ([PRJ-20](../m1/08-project.md)). Recordings cannot be made again, so this would change that decision from the first recording on.

- *Yes:* you open Evenflow, arm and play. The first save moves the files. *Don't save* warns how many minutes go. A crash loses at most 5 s. About half a ticket more.
- *Ask to save first:* simple, but a dialog stands between you and the idea.
- *Record, but without recovery:* simple too, and a crash takes the evening with it.

**Decided:** yes ([REC-28](02-recording.md)).

### Q7

**With Lock on, may you still record into empty Slots of tracks that you armed before?** Lock is for the stage and never holds back playing. Today it holds back recording ([UI-132](../m3/09-window.md)).

- *Yes:* looping on stage works with Lock on. It only ever fills empty Slots, and arming itself is held back, so a stray key on a set without armed tracks does nothing.
- *No:* Lock means that the Project cannot change at all. To loop live you have to switch it off.

**Decided:** yes ([UI-154](09-window.md)).

### Q8

**Shall Evenflow remember the last 5 minutes on armed tracks, for when something good was played and nothing recorded?** A patch on the modular is hard to play a second time. Neither the outline nor the roadmap has this.

- *Sound and notes:* costs one ticket, and 115 MB of memory for each armed stereo input.
- *Notes only:* costs less of both, but does not help with a modular.
- *Leave it out.*

**Decided:** sound and notes ([REC-38](02-recording.md)).

### Q9

**May these come in, though neither outline nor roadmap names them?** Each is small:

- pitch bend, pedal, modulation wheel and other controllers, live and in clips. Today only notes pass, and the pitch wheel moves nothing, though the pitch and gate device has a bend range ([MID-41](01-inputs-and-monitoring.md), [MID-43](02-recording.md)). Two tickets;
- Main as the input of a track, to record a whole jam into one clip ([TRK-33](01-inputs-and-monitoring.md)). Part of a ticket;
- *Remove unused files...*, since recordings are large and undone ones stay on the disk ([PRJ-51](08-project-and-performance.md)). Part of a ticket.

**Decided:** yes, all three.

### Q10

**Shall the Stretch modes be called *Tape*, *Smooth* and *Slices*?** The roadmap wants final names in this milestone. *Repitch* is what it does, but is close to the name other programs use for theirs, which our cleanroom rule asks us to avoid. *High quality* makes the others sound bad, though Slices is the better one for drums.

- *Tape, Smooth, Slices:* each says how it sounds. *Smooth* is also a setting of the LFO.
- *Repitch, High quality, Slices:* nothing to relearn.
- *Names of your own.*

**Decided:** Tape, Smooth, Slices ([AUD-67](05-transients-and-stretch.md)).

### Q11

**Shall the whole mix wait so that the modular, heard through Evenflow, is in time?** What Evenflow plays on the modular comes back a round trip later, about 10 ms at 48 kHz and 128 frames.

- *Yes:* everything else is held back by as much, as for a plugin with latency. The modular sits in the mix, live and recorded. Launches are heard 10 ms later. Keys you play live are not delayed ([LAT-8](01-inputs-and-monitoring.md)). It counts only for gear you name in the settings as an *Outboard*, and has a switch.
- *No:* nothing waits, and you move the modular's tracks by hand after recording. Heard live, it drags.

**Decided:** yes ([LAT-10](01-inputs-and-monitoring.md), [HWD-7](06-hardware-devices.md)).

### Q12

**Shall pitch tables stay on the computer, with only their names in the Project?** A table says how one oscillator is off.

- *On the computer:* tune an oscillator once and every Project has it. As with calibrations, a Project on another computer plays without it.
- *In the Project:* each song remembers how its patch was tuned, but after a retuning old songs are out of tune until each is tuned again.

**Decided:** on the computer ([TUN-10](07-tuner.md)).

### Q13

**What shall the CV tools get, and when?** On 2026-12-23 the user asked for many of the typical tools of a eurorack: attenuverter, inverter, logic, half- and full-wave rectifier, sample and hold, track and hold, a random selector of gates, a mixer that moves between keyframes, a generator of segments that can be any number wide, a VCA with a linear, exponential or logarithmic response, and a mixer made of several. They are written in [CV tools](11-cv-tools.md), in this milestone, after recording. Then there were three questions:

- **a. Shall they be Modulators with inputs, rather than Devices in a chain that work on voltages only?** Then they drive a plugin or a fader as well as the modular, are patched with cables in Patch view, and work with nothing plugged in. As Devices they would stand in the chain beside the CV levels, but reach nothing else.
- **b. Shall *Slew*, *Quantizer*, *Compare* and *Divider* come too?** The user did not name them; they are as typical, and about one ticket together.
- **c. Shall CV inputs, and a clock from the modular that leads Evenflow, come in this milestone too?** Three tickets fewer without them. They need inputs that hold a steady voltage, or for the clock at least pulses; those of the UltraLite mk3 do not.

**Decided:** yes to all three. The user added that control signals and audio are different: control signals could run at a much lower rate and cost much less, and the window may have to be thought through again for them ([TOOL-38](11-cv-tools.md), [TOOL-32](11-cv-tools.md)). And the UltraLite mk3 passes steady voltages one way only, out ([CV-40](11-cv-tools.md)).

### Q14

**Shall all of this stay one milestone, with recording first?** It is about as large as milestone 3: 48 [tickets](tickets.md) with the CV tools, and 38 when this was asked.

- *One milestone, in stages:* sound can be recorded after T8, with takes after T13, looped in Slots after T15. Playing from the disk, the modular in time, Slices and the tuner follow. The acceptance comes once.
- *Two milestones:* recording, takes and playing from the disk first; hardware, transients and the tuner after. Two acceptances, and an earlier end to the first.

**Decided:** one milestone, in stages.

### Q15

**Shall starting a recording from a pedal or a MIDI button wait for milestone 5?** Hands are on the modular when it sounds good.

- *Wait:* MIDI mapping comes there as a whole, with buttons, knobs and takeover. Until then the count-in, a set *Record length* and *Keep what was played* help.
- *Bring a small part forward:* a MIDI note or controller for Play, *Record*, *Keep what was played* and the selected Slot. About one ticket, part of which milestone 5 would do again.

**Decided:** wait.

### Q16

**Shall the Modulators and the automation there are run at the lower rate too?** Today they are worked out on every frame ([MOD-13](../m1/09-modulation.md)).

- *Yes, all but the fastest:* LFOs, envelopes, automation and the rest are worked out every 16 frames with straight lines between, and what is sudden keeps its frame. Large songs with much automation get far cheaper, and there is one kind of control signal. An LFO above 40 Hz and the pitch and gate device stay on every frame, since a line between points would change how they sound. It is about two tickets, and every existing test of modulation has to pass.
- *No, only the new tools:* nothing there changes, and what meets a tool is taken every 16 frames.

**Decided:** yes, all but the fastest, on 2026-12-24 with the model of CV ([TOOL-38](11-cv-tools.md)).

### Q17

**Shall CV get a tab of their own beside the Chain?** ([TOOL-32](11-cv-tools.md))

- *Yes, a CV tab:* the Chain is the audio's path, and the CV tab shows the modules and what they drive as a patch, with cables, the way a rack does. There is one more tab. The *CV level* and the clock can still stand in the Chain, but a Hardware CV out can also be patched there directly.
- *In the Source tab and Patch view only:* no new place, but a patch of five modules is then never in sight as a whole.

**Decided:** yes, a CV tab, on 2026-12-24 ([TOOL-32](11-cv-tools.md)). It is drawn, and approved, before it is built.

### Q18

**What is CV under the hood?** Settled with the user on 2026-12-24:

- It is measured in volts, and an octave is always one volt. Outputs are unipolar or bipolar with a range of their own, typically 0 to 10 V for an envelope and −5 to +5 V for an LFO ([TOOL-42](11-cv-tools.md), [TOOL-43](11-cv-tools.md)).
- A gate is a CV that jumps, and what starts a module is a gate in a cable ([TOOL-3](11-cv-tools.md), [TOOL-47](11-cv-tools.md)).
- The Modulators there are become CV modules, with several inputs and outputs ([TOOL-1](11-cv-tools.md)). A gate sequencer joins them, with gates of any length ([TOOL-55](11-cv-tools.md)).
- Notes stay notes. Two modules agree on whether notes or CV go between them; this is the user's idea ([TOOL-48](11-cv-tools.md)). A CV cable carries one voice, a notes cable chords ([TOOL-6](11-cv-tools.md)).
- The window says *CV* for all of it, and *Hardware CV out* and *Hardware CV in* for the channels of the interface ([TOOL-46](11-cv-tools.md)).

What was only proposed there was not asked: the ranges other than those two, the thresholds of a gate, what each module can do.
