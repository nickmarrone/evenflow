# Milestone 3 acceptance

Milestone 3 is done when every *must* in its files holds, each is covered by an automated test where the behaviour can be observed without a person, the acceptance of [milestone 1](../m1/11-acceptance.md), [milestone 2](../m2/08-acceptance.md) and [the new look](../look/06-acceptance.md) still passes, and the scenarios below do. [coverage.md](coverage.md) says what checks each.

## Tests

The layers of the milestones before go on. New ones:

- **TEST-13** *Position tests* play the Timeline at buffer sizes of 16, 128, 441 and 4096 frames, with ramps, time signatures, locates and loops, and compare the sample of every event with one worked out by a plain, slow reference in the test.
- **TEST-14** *Edit tests* make random edits on a Timeline, undo and redo them, and check after each that clips of a track do not overlap, points are in order, and the saved document opens as the same Project.
- **TEST-15** *Export tests* read the exported files back with Evenflow's own readers and compare them with the engine's output, and measure dither, tails and the join of a loop. One checks that other programs' readers accept the files, locally.
- **TEST-16** *Window tests* go through every control this milestone adds, with the mouse and without it, in both layouts ([TEST-7](../m2/08-acceptance.md), [TEST-11](../look/06-acceptance.md)).
- **TEST-17** The test plugins write down the transport they are told ([PLG-73](01-timeline.md)) and whether they run in real time ([EXP-14](07-export.md)).

## Scenarios

Numbered on from the new look's.

29. **A song on the Timeline.** Audio clips in Repitch, in High quality and not stretched, and MIDI clips, on eight tracks over 64 bars play from the start: every clip and note starts and ends on the sample its tick asks for, at every buffer size of TEST-13.
30. **To the Grid and back.** While that song plays, one track's Slot is launched and later sent back. The change is on the bar both times, the other tracks are the same to the sample as without it, and after the second change the track's notes and clips are where the song has them.
31. **A Scene in the middle of a song.** A Scene with two clips, an empty Slot with a stop mark and one without is launched while the Timeline plays: two tracks play its clips, the third is silent, the fourth plays on. *All back to Timeline* brings the song back on one downbeat.
32. **A performance becomes a song.** Scenes, single launches, nudges, Next Actions, a Scene's tempo and a filter moved by hand are recorded for two minutes. Back with the Timeline, the same clips and notes start on the same samples and the filter moves the same within 0.5 % of its travel. One undo takes it all away.
33. **Round the loop.** Four bars with a chord held across their start go round a hundred times: no gap, no drift, no hanging note, the chord sounding from the start of each pass, a CV sequencer reset at each, and a MIDI receiver in step.
34. **Cut and joined.** A clip is split in ten places: the output is the same bit for bit. Consolidated, it is the same within the rounding of 32 bits. Reversed twice, it is as it was.
35. **Automation under modulation.** A volume has a lane and an LFO as Offset. A compressor's threshold is driven by an automated Macro. A CLAP and a VST3 parameter each have a lane with a jump. Each value is what AUT-7 gives, on its sample, with a plugin of 512 samples of latency ahead of it.
36. **Against the automation.** During a fade by automation the user takes the volume over, launches a clip on another track, stops, plays on and releases: no jump at any point, the Offset goes on throughout, and the document is unchanged.
37. **Envelopes in clips.** Two clips in the Grid with Clip Automation of one parameter and curves for one Clip Modulation Source, mapped to a CV output, are launched in turn. Measured through the loopback, the voltage follows each clip's curve within 0.1 % of the span. Copied to the Timeline, they sound the same.
38. **Slowing down.** The tempo ramps from 140 to 90 BPM over eight bars and the time signature changes from 4/4 to 7/8. Stretched clips, a synced LFO, the metronome, launch boundaries, MIDI clock and CV clock agree on every downbeat. Playing from the middle gives the same as playing through.
39. **Following a clock.** A second Evenflow follows the MIDI clock of the first through scenario 38 and through a loop, and is on the first's beat again within two beats of each jump.
40. **Automated voltage.** A lane of a CV level draws steps and ramps. Through the loopback the steps are on their samples and the ramps are within 0.1 % of the span.
41. **Out of the box.** The Project of scenario 35 is exported as Main and as tracks, in 24-bit WAV, FLAC and 32-bit float. The float file equals live playing, two exports are the same, the tracks add up to Main, and the loop export plays round without a click.
42. **An older Project.** A Project of milestone 2 opens, sounds as before, asks before it is saved over, and opens again with nothing lost. A document that uses this milestone's parts carries version 2.
43. **Save, quit, reopen, crash.** A Project that uses everything in this milestone saves, reopens identically, and comes back after a forced kill during a recording with all but the last autosave interval.
44. **A crash in the song.** The crash-on-command plugin crashes while the Timeline plays with automation on one of its parameters: the other tracks play on, and once it is reloaded its parameter is at the value the lane has there.
