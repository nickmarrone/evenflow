# Evenflow

A digital audio workstation for composing, performing and recording, with deep modulation and first-class eurorack and MIDI integration.

## Language

### Project and views

**Project**:
One piece of work: its tracks, clips, devices and media.
_Avoid_: Set, session, song

**Timeline**:
The linear view, where clips sit at positions in time.
_Avoid_: Arrangement

**Grid**:
The performance view, where clips are launched live rather than placed in time.
_Avoid_: Session view

**Perform**:
The layout of the window for playing live, large enough to read at arm's length.

**Build**:
The layout of the window for making tracks, from which everything can be reached.

**Lock**:
A switch against accidental edits. It never holds back playing.

**Scene**:
A row of the Grid whose clips launch together.

**Slot**:
One cell of the Grid, holding at most one clip.
_Avoid_: Clip slot

**Next Action**:
A rule for what plays after a clip in the Grid.
_Avoid_: Follow action

**Run**:
The unbroken group of filled Slots on one track that a Next Action chooses from.

### Time

**Transport**:
The one play, stop and musical position that drives the whole Project, whether or not any clip plays.

**Tick**:
The unit of musical time: 80 640 to the quarter note. Positions and lengths are whole ticks; the Transport's position also carries a fraction of a tick.
_Avoid_: PPQ, pulse

**Stop all sound**:
Silences everything at once: stops the Transport and empties every Device.
_Avoid_: Panic

### Tracks and clips

**Audio Track**:
A track whose clips hold audio.

**MIDI Track**:
A track whose clips hold notes, played by an Instrument or sent to MIDI hardware.

**Group**:
A track that contains other tracks and sums their output.

**Return**:
A track fed by Sends from other tracks, typically holding shared effects.
_Avoid_: Return track, aux, FX channel

**Send**:
An adjustable copy of a track's signal routed to a Return.

**Main**:
The track every other track's output reaches last, feeding the speakers.
_Avoid_: Master

**Clip**:
A piece of audio or notes that sits in a Slot or on the Timeline.

**Clip Automation**:
An envelope inside a Grid clip that sets a parameter's Base Value while the clip plays.

**Clip Modulation**:
An envelope inside a clip that is a Modulation Source, offsetting a parameter while the clip plays.
_Avoid_: Clip envelope (ambiguous between the two kinds)

**Tap Point**:
A place in a track where its signal can be taken for use elsewhere: before its effects, after them, or after its strip.

### Devices

**Device**:
An instrument or an effect, used only when either is meant.
_Avoid_: Plugin (a plugin is a third-party device)

**Chain**:
The Devices of a track, or of Main, in the order that sound goes through them.

**Instrument**:
Something in a track's Chain that turns notes into sound.

**Effect**:
Something in a Chain that changes audio or notes already there.

**Stack**:
Parallel Layers with shared macros, used in a Chain as a single item.
_Avoid_: Rack

**Layer**:
One of the parallel Chains inside a Stack.

**Layer Selector**:
A Stack's parameter that decides, through a zone on each Layer, which Layers play.
_Avoid_: Chain selector

**Sidechain**:
A second signal that a Device or Modulator listens to, to decide what to do with its own.
_Avoid_: Key input

**Plugin**:
A third-party Device in VST3, CLAP, AU or LV2 format.

**Sandbox**:
A separate process that runs plugins, so a crashing plugin cannot take the app down.

**Clear sound**:
Empties the Devices of one Chain of what still sounds in them, while its clip plays on.

### Modulation

**Modulation Source**:
Anything whose changing value can drive a parameter: a Modulator, Macro, Clip Modulation, MIDI or CV input, or the pitch, gate or velocity of a voice sent as CV. *Source* alone means the same.

**Tag**:
A letter and a number that name a Source wherever it is mapped, such as L1.

**Patch view**:
Shows Sources and Destinations as jacks and the mappings between them as cables.

**Modulator**:
A Modulation Source that generates its own signal: LFO, envelope, follower, step sequencer or random. It belongs to a Track, a Stack or the Project.

**Macro**:
A control on a Stack that is a Modulation Source for many parameters at once.

**Voice**:
One note played by an Instrument, from its start until its sound has ended. A Modulator that is *per voice* has a copy for each.

**Destination**:
A parameter, plugin parameter, CV output, the pitch of a voice sent as CV or Modulation Amount that a Modulation Source drives.

**Touched Parameter**:
The plugin parameter whose control the user last took hold of in the plugin's own editor, ready to become a Destination.

**Modulation Amount**:
The signed strength, curve and mode (Offset or Range) of one Source's effect on one Destination. A negative amount inverts the Source.
_Avoid_: Depth

**Offset**:
The Modulation Amount mode that adds to a Destination's Base Value. Several can stack.

**Range**:
The Modulation Amount mode that sets a Destination's Base Value absolutely, between a minimum and a maximum. A Destination has at most one.
_Avoid_: Macro mapping (Range is not limited to Macros)

**Take over**:
To move by hand a control that a Range drives. The mapping waits until the control is released.

**Base Value**:
The value of a parameter before Offset modulation, as set by its control, its automation, or a Range mapping.

**CV**:
A control voltage leaving or entering the computer through an audio interface.

### Audio

**Stretch**:
Changing an audio clip's timing without changing its pitch, or its pitch without changing its timing.
_Avoid_: Warp

**Anchor**:
A point tying a moment in a clip's audio to a musical position.
_Avoid_: Warp marker
