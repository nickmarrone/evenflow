# Milestone 4 acceptance

Milestone 4 is done when every *must* in its files holds, each is covered by an automated test where the behaviour can be observed without a person, the acceptance of the milestones before still passes, and the scenarios below do. [coverage.md](coverage.md) says what checks each.

## Tests

The layers of the milestones before go on. New ones:

- **TEST-18** *Round-trip tests* use the loopback device ([TEST-2](../m1/11-acceptance.md)), which gets a latency for its inputs and outputs that it reports, and one that it hides. They play a click out and back in, record it, and compare the sample it lies on, at buffer sizes of 16, 128, 441 and 4096 frames, with latent plugins, ramps, loops and locates.
- **TEST-19** *Disk tests* put a disk under the recorder and the player that is slow, stands still, fills up, fails, or loses a file, when the test says so. They check that not a sample is lost that the spec promises, and with RealtimeSanitizer that the audio thread does not wait.
- **TEST-20** *Kill tests* kill the app at random moments of a recording, open the Project again, and compare what came back with what was sent in ([REC-34](02-recording.md)).
- **TEST-21** *Transient and tempo tests* run over drums and music made by the tests themselves, whose hits and tempo are known, and over a few freely licensed recordings marked by hand.
- **TEST-22** *Tuner tests* use a simulated oscillator in the loopback, with a scale that is off, bent, noisy, drifting, or dead. The [VCV Rack tests](../m1/11-acceptance.md) do the same with Rack's own oscillator and its audio coming back.
- **TEST-23** *Window tests* go through every control this milestone adds, with the mouse and without it, in both layouts ([TEST-16](../m3/10-acceptance.md)).
- **TEST-24** *Hardware checks* on the UltraLite mk3 and a modular are a written procedure like [the one before](../../hardware/timeline-with-a-modular.md), run by a person: the scenarios marked *hardware*, and the monitor's latency as it feels to play.
- **TEST-25** *Listening checks*, by a person, with a list of what to play: Slices with drums from half to double tempo, *Quantize* on drums and on a full mix, the joins between takes, and the *Fill* of slices.

## Scenarios

Numbered on from milestone 3's.

44. **On the beat.** A click goes out of the loopback and comes back while three tracks record it: with a round trip that is reported, with one that is measured, and beside a plugin of 2000 samples of latency. In all, at every buffer size of TEST-18, the recorded click lies on its tick within one sample.
45. **A band into the Timeline.** Eight mono inputs and a MIDI Track with bend and pedal are recorded for 32 bars after a count-in of two, while clips play, a Scene is launched on another track and a filter is moved. Played back, the inputs are the samples that came in, the notes are on their ticks, and Scene and filter are as in milestone 3. One undo takes it all away, and redo brings it back.
46. **Five passes.** Four bars go round five times while a track is recorded, and the fifth is broken off. There are five takes, the fourth is on the track, and each lies where it was played. The first half of the second and the rest of the fourth are chosen: the join is without a click, and undo restores each step.
47. **Punched in.** Over a finished track, bars 9 to 12 are recorded with *Punch*. All before and after is the same, bit for bit, and the recorded clip can be pulled two bars to the left to what was played there.
48. **A loop on stage.** With *Record* on, a MIDI clip in a Slot gets notes added in three passes. Then Lock is switched on, and a track armed before records four bars into an empty Slot, which go round without a gap from the next sample on. A second one records two bars, and a Scene launch ends a recording that still runs. Adding notes and arming another track are held back meanwhile, and at the end the Timeline has it all.
49. **It was not recording.** A track is armed, and something is played for a minute with the transport running and for another with it stopped. *Keep what was played* makes a clip of each: the first where it was played, the second in a Slot, both sample for sample what came in.
50. **The disk stands still.** During a recording of 16 inputs the disk stops for 8 s, and later fills up until some files are deleted. Nothing is missing. Left full, the recording ends by itself, keeps all up to then, and says so.
51. **Pulled out.** During a recording the audio device goes away: the clips are there up to that moment. Another time the app is killed: on the next start all but the last 5 s come back, in a Project that was saved and in one that never was.
52. **A long song.** A Project of 40 tracks of 10 minutes plays from the disk with loops, locates and a ramp, in less than 1 GB, and its export is the same bit for bit as with all sound in memory.
53. **Straightened drums.** A drum recording made by the test, up to 30 ms off the beat and at a tempo that wanders, is imported: its tempo is found, *Follow the beats* sets its bars, *Quantize* puts the hits on the grid within 5 ms, and in Slices at 1.5 times the tempo every hit is as sharp as in the file.
54. **The modular in the mix.** Through the loopback, a clock and a pitch and gate device on an Outboard play a simulated voice whose sound comes back on an Audio Track. It is in time with a drum clip within one sample, live and recorded, and a keyboard played meanwhile is not later than without it.
55. **Hardware as a Device.** A Hardware Instrument and a Hardware Effect on a Return, each with a time of its own that is measured, line up with the rest within one sample. One of their inputs goes missing and comes back while everything plays.
56. **Exported with hardware.** The Project of scenarios 54 and 55 is exported in real time as Main and as tracks. The tracks without hardware equal a fast export, all tracks are in time, and a dropout made on purpose is reported with its bar.
57. **In tune.** Four simulated oscillators, each off in its own way, are tuned one after another through one input: every semitone of the range is within 2 cents. In VCV Rack the same goes for its oscillator. One that is dead and one that wobbles say so.
58. **A bent note.** The pitch wheel bends a voice of the modular by the set range, live and from a recorded clip, within 1 cent through the loopback. Started in the middle of the bend, the clip has it from its first note.
59. **Save, quit, reopen.** A Project that uses everything in this milestone saves, reopens identically, moves to another folder with *Save As*, and opens on a computer without its inputs, ports and pitch tables, where all of them are named as missing and nothing is lost.
60. **An evening with the modular** *(hardware)*. With the UltraLite mk3: the round trip is measured and a recorded click is within 2 samples of its beat; a voice is tuned within 3 cents over the octaves the output reaches; the modular is recorded in several takes against drums, and looped on stage from a 13-inch laptop. The user would use it.
61. **A patch of modules.** An LFO goes through an Attenuverter that turns it over, a Rectifier and a Quantizer to a Hardware CV out, while Hold takes its value at each note of a clip and a Bernoulli Gate sends the gates to two envelopes. Through the loopback every voltage and gate is on its sample, and the patch plays the same after a reopen and in VCV Rack.
62. **Sixteen faders and a curve.** Keyframes of sixteen channels move sixteen volumes between five keyframes, with Position driven by a Segments of twelve segments that loops from the third to the ninth while a note is held. Segments are added while it plays, without a jump, and undo takes each away.
63. **The modular leads.** A clock and a reset from the loopback lead Evenflow through a change of tempo and a pause, while a voltage on another input opens a filter and its gates start an envelope. Pulled out and put back, the clock is lost and found as with MIDI clock.
