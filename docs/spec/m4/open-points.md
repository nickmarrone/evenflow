# Open points of milestone 4

For the user to decide, the ones that decide most first. "Yes" to a question accepts its recommendation. The files are written as if each were answered so, except [Q13](#q13), whose contents are in no file yet. What is only marked *(proposed)* in the files needs no answer; it can be changed once it can be used.

### Q1

**Shall takes lie in rows under their track, while the track itself plays ordinary clips?** You record a line five times and want the best of each.

- *Rows under the track:* choosing copies a part of a take onto the track. All editing of the Timeline works on the result, and takes of different lengths and starts are no problem. The rows need height, and moving a clip does not move the takes behind it.
- *Takes inside a clip:* a clip holds its takes, and you choose inside it. They move along with it. But a take that is longer than the clip, or begins earlier, does not fit, and splitting such clips is hard to follow. About two tickets more.
- *No takes yet:* each recording just replaces what was there, and undo is the only way back. Saves about three tickets.

**Recommendation:** rows under the track ([TAKE-1](03-takes.md)).

### Q2

**While a track is armed, shall the loop range go round during a recording, with a take for each pass?** Today the loop does nothing while recording ([REC-8](../m3/02-grid-and-timeline.md)), and milestone 3 left this to milestone 4.

- *Yes, if a track is armed:* this is how one practises a part into takes. Recording a performance of the Grid with nothing armed stays as it is, so a loop left on by mistake cannot make it write over itself. The rule has an "if" in it.
- *Always:* one rule, but a jam over a forgotten loop keeps only its last pass.
- *Never:* no loop recording.

**Recommendation:** yes, if a track is armed ([REC-22](02-recording.md)).

### Q3

**Shall a recording lie where it was played, rather than where you heard it?** If you hear yourself through Evenflow you hear yourself late, by about 10 ms at 128 frames, and many players then play ahead without noticing.

- *As played:* right for everything you hear directly: a drum machine, a guitar, the interface's own monitor. If you play ahead, the recording is ahead.
- *As heard:* right for playing ahead, wrong by the round trip for all others.
- *As played, and a switch on each track for as heard.* One more setting to understand.

Sound from a modular that Evenflow itself plays is placed where it belongs in any case.

**Recommendation:** as played, with the switch ([REC-12](02-recording.md), [REC-13](02-recording.md)).

### Q4

**Shall a hardware input be heard through Evenflow while its track is armed, without being asked?** The UltraLite can also send an input straight to its outputs, without delay.

- *Auto:* you arm a track and hear it, with its effects. If the interface's own mixer passes the input on too, you hear it twice until you switch one of them off.
- *Off:* never twice, but a track that is armed and silent looks broken.

**Recommendation:** Auto ([TRK-34](01-inputs-and-monitoring.md)). Off is one click away.

### Q5

**When you record notes over notes, shall Slots add to them and the Timeline make a new take?**

- *As asked:* in a Slot you build up a pattern pass by pass, as on a drum machine; on the Timeline you play a line again until it is right. A switch *Add notes* does the other on the Timeline.
- *Always add:* one rule, but a second try piles up on the first.
- *Always replace:* one rule, but no patterns pass by pass.

**Recommendation:** yes, as asked ([GRID-76](02-recording.md), [REC-25](02-recording.md)).

### Q6

**May you record in a Project that was never saved, with Evenflow keeping the files until you save it?** You decided on 2026-12-13 that a Project without a folder has no recovery copy ([PRJ-20](../m1/08-project.md)). Recordings cannot be made again, so this would change that decision from the first recording on.

- *Yes:* you open Evenflow, arm and play. The first save moves the files. *Don't save* warns how many minutes go. A crash loses at most 5 s. About half a ticket more.
- *Ask to save first:* simple, but a dialog stands between you and the idea.
- *Record, but without recovery:* simple too, and a crash takes the evening with it.

**Recommendation:** yes ([REC-28](02-recording.md)).

### Q7

**With Lock on, may you still record into empty Slots of tracks that you armed before?** Lock is for the stage and never holds back playing. Today it holds back recording ([UI-132](../m3/09-window.md)).

- *Yes:* looping on stage works with Lock on. It only ever fills empty Slots, and arming itself is held back, so a stray key on a set without armed tracks does nothing.
- *No:* Lock means that the Project cannot change at all. To loop live you have to switch it off.

**Recommendation:** yes ([UI-154](09-window.md)).

### Q8

**Shall Evenflow remember the last 5 minutes on armed tracks, for when something good was played and nothing recorded?** A patch on the modular is hard to play a second time. Neither the outline nor the roadmap has this.

- *Sound and notes:* costs one ticket, and 115 MB of memory for each armed stereo input.
- *Notes only:* costs less of both, but does not help with a modular.
- *Leave it out.*

**Recommendation:** sound and notes ([REC-38](02-recording.md)).

### Q9

**May these come in, though neither outline nor roadmap names them?** Each is small:

- pitch bend, pedal, modulation wheel and other controllers, live and in clips. Today only notes pass, and the pitch wheel moves nothing, though the pitch and gate device has a bend range ([MID-41](01-inputs-and-monitoring.md), [MID-43](02-recording.md)). Two tickets;
- Main as the input of a track, to record a whole jam into one clip ([TRK-33](01-inputs-and-monitoring.md)). Part of a ticket;
- *Remove unused files...*, since recordings are large and undone ones stay on the disk ([PRJ-51](08-project-and-performance.md)). Part of a ticket.

**Recommendation:** yes, all three.

### Q10

**Shall the Stretch modes be called *Tape*, *Smooth* and *Slices*?** The roadmap wants final names in this milestone. *Repitch* is what it does, but is close to the name other programs use for theirs, which our cleanroom rule asks us to avoid. *High quality* makes the others sound bad, though Slices is the better one for drums.

- *Tape, Smooth, Slices:* each says how it sounds. *Smooth* is also a setting of the LFO.
- *Repitch, High quality, Slices:* nothing to relearn.
- *Names of your own.*

**Recommendation:** Tape, Smooth, Slices ([AUD-67](05-transients-and-stretch.md)).

### Q11

**Shall the whole mix wait so that the modular, heard through Evenflow, is in time?** What Evenflow plays on the modular comes back a round trip later, about 10 ms at 48 kHz and 128 frames.

- *Yes:* everything else is held back by as much, as for a plugin with latency. The modular sits in the mix, live and recorded. Launches are heard 10 ms later. Keys you play live are not delayed ([LAT-8](01-inputs-and-monitoring.md)). It counts only for gear you name in the settings as an *Outboard*, and has a switch.
- *No:* nothing waits, and you move the modular's tracks by hand after recording. Heard live, it drags.

**Recommendation:** yes ([LAT-10](01-inputs-and-monitoring.md), [HWD-7](06-hardware-devices.md)).

### Q12

**Shall pitch tables stay on the computer, with only their names in the Project?** A table says how one oscillator is off.

- *On the computer:* tune an oscillator once and every Project has it. As with calibrations, a Project on another computer plays without it.
- *In the Project:* each song remembers how its patch was tuned, but after a retuning old songs are out of tune until each is tuned again.

**Recommendation:** on the computer ([TUN-10](07-tuner.md)).

### Q13

**What shall the CV tools get, and when?** You asked to be reminded of this after milestone 3. None of it is agreed, and none is in the files. You expected the CV level card to turn an LFO down and invert it; today the mapping does that, in the Source's list.

What it could contain:

1. *The amount on the card.* The CV level card shows each mapping on it with strength and sign, to turn down and invert there. Half a ticket.
2. *CV inputs as Sources.* An input marked as CV, with its span, scale, offset, invert and smoothing, drives anything in Evenflow. The roadmap has it in milestone 5. With the inputs of this milestone it is about two tickets.
3. *A clock from the modular.* A clock and a reset on inputs lead Evenflow as a MIDI clock does. About two tickets.
4. *Recording voltages.* What comes in on a CV input becomes automation or a Clip Modulation curve. About one ticket after 2.
5. *Gates from the modular* trigger envelopes, sequencers and clips. About one ticket after 2.
6. *Small Devices for voltages:* quantize to a scale, sample and hold, slew, add and scale, gate patterns. About one ticket each.
7. *Dragging the end of the hatching* on a control to change an amount. You were not sure about it, so it is only named here.

The choices:

- *1, 2 and 3 in this milestone, the rest in milestone 5:* about five tickets more. They share the new inputs, and with them the modular is heard, seen and followed as well as played.
- *Only 1 now:* what you missed is there, and milestone 5 has the rest, as planned.
- *All of it now:* about twelve tickets more, and recording waits longer for its end.

2 to 5 need inputs that pass a steady voltage. The UltraLite mk3's outputs do; whether its inputs do is not known here and has to be measured. If they do not, those work with VCV Rack or another interface only.

**Recommendation:** 1, 2 and 3 in this milestone, after recording is done; and measure the inputs first, since 2 and 3 are worth less now if they do not hold a voltage.

### Q14

**Shall all of this stay one milestone, with recording first?** It is about as large as milestone 3: 38 [tickets](tickets.md).

- *One milestone, in stages:* sound can be recorded after T8, with takes after T13, looped in Slots after T15. Playing from the disk, the modular in time, Slices and the tuner follow. The acceptance comes once.
- *Two milestones:* recording, takes and playing from the disk first; hardware, transients and the tuner after. Two acceptances, and an earlier end to the first.

**Recommendation:** one milestone, in stages.

### Q15

**Shall starting a recording from a pedal or a MIDI button wait for milestone 5?** Hands are on the modular when it sounds good.

- *Wait:* MIDI mapping comes there as a whole, with buttons, knobs and takeover. Until then the count-in, a set *Record length* and *Keep what was played* help.
- *Bring a small part forward:* a MIDI note or controller for Play, *Record*, *Keep what was played* and the selected Slot. About one ticket, part of which milestone 5 would do again.

**Recommendation:** wait.
