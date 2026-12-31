# Milestone 5 acceptance

Milestone 5 is done when every *must* in its files holds, each is covered by an automated test where the behaviour can be observed without a person, the acceptance of the milestones before still passes, and the scenarios below do. [coverage.md](coverage.md) says what checks each.

## Tests

The layers of the milestones before go on. New ones:

- **TEST-26** *Controller tests* use a virtual controller that sends notes, knobs with and without ends, 14-bit pairs and MPE, and records what is sent back to it.
- **TEST-27** *Effect tests* measure each new effect as those before were ([TEST-6](../m2/08-acceptance.md)): levels, times, aliasing, latency and neutral settings, at 44.1, 48 and 96 kHz.
- **TEST-28** *Expression tests* extend the recorder plugins so that they write down note expressions, tunings and voices, for CLAP and VST3.
- **TEST-29** *Sync tests* run two Evenflows, and one with the library's own test program, in a network of their own on one computer.
- **TEST-30** *Window tests* go through every control this milestone adds, with the mouse and without it, in both layouts ([TEST-16](../m3/10-acceptance.md)).
- **TEST-31** *Hardware and listening checks*, by a person: a controller with knobs and pads, an MPE controller on a plugin and on the modular, tempo sync with another program, and the seven effects by a list of what to play.

## Scenarios

Numbered on from milestone 4's.

64. **Knobs.** A knob is mapped to a filter with half its travel, turned from the wrong end and picked up without a jump, recorded into a lane, and plays back the same. One without ends moves a Send. Unplugged and plugged in again, both still work.
65. **Sixteen pads.** A block of pads launches a block of Slots with *Gate* and *Toggle*, soft hits play softer, the pads light up as clips wait, play and record, and a pedal starts a recording.
66. **On headphones.** With a cue output, a track with its fader down is heard only there, in time with Main, while the crossfader goes from A to B under an LFO. Main is the same bit for bit with *Cue* on and off.
67. **From stiff to loose.** A recorded beat is quantized, gets the groove of a drum recording, and is written: its notes lie where they were heard, within a tick.
68. **By chance.** A clip with chances, repeats and a chance group plays 100 passes: the shares are right, and played from the start again it is the same.
69. **Nineteen to the octave.** A scale file with a mapping tunes a CLAP plugin, a VST3 plugin, one by pitch bend, and a simulated oscillator through the pitch and gate device: all play the same frequencies within 1 cent.
70. **One finger at a time.** A chord of MPE is recorded, one note of it bent afterwards in the editor, and played by both kinds of plugin and by four voices of the modular through the loopback: each note has its own curve.
71. **Out of three notes.** A chord goes through Chord, Scale, Arpeggiator and Note length while the transport is located, looped and stopped: nothing hangs, every step is on its sample, and *Notes to clip* gives what was heard.
72. **Loud.** A mix goes through gate, saturator, distortion, chorus, phaser, flanger and limiter, all modulated: no sample is above the ceiling, and switching each off and on makes no click.
73. **Frozen.** A song with 20 plugin tracks is frozen, plays the same within −90 dB in the Grid and on the Timeline without a plugin running, survives a reopen, and is unfrozen as it was.
74. **Bounced.** A looped Slot is bounced in place and to a new track: its loop has no seam, and it equals the export of the track.
75. **Finding a sound.** Among 100 000 files a loop is found by a part of its name and a tag, heard in time on the cue output, tried in the place of another, and dropped on the Timeline, while a song plays without a dropout.
76. **Together.** Two Evenflows share a tempo: each changes it, one leaves and comes back, and their beats as heard stay within 1 ms.
77. **Verse, chorus.** Places are set while playing, renamed, and jumped to on the bar from a pad; time is removed before them, and each part is exported to its own file.
78. **A voltage kept.** The CV of a chain of modules, per voice, is recorded into a lane and into a clip, the modules are deleted, and the lane moves the filter as they did.
79. **Save, quit, reopen.** A Project that uses everything in this milestone saves, reopens identically, moves to another folder with *Save As*, and opens on a computer without its controllers, where they are named as missing and nothing is lost.
80. **A set for the stage** *(hardware)*. With a controller, and the modular beside it, from a 13-inch laptop with *Lock* on: clips launched from pads, filters on knobs, the next song cued on headphones. The user would use it.
