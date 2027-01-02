# Evenflow

A digital audio workstation for composing, performing and recording, with deep modulation and first-class eurorack and MIDI integration.

## Language

### Project and views

**Project**:
One piece of work: its tracks, clips, devices and media.
_Avoid_: Set, session, song

**Template**:
A copy of a Project that every new Project starts as. There is one, or none.
_Avoid_: Default set, starter

**Timeline**:
The linear view, where clips sit at positions in time.
_Avoid_: Arrangement

**With the Timeline**, **with the Grid**:
What a track plays from. It is with one or the other, never both.

**Back to Timeline**:
Brings a track that is with the Grid back to its clips on the Timeline.
_Avoid_: Return to Timeline (a Return is a track)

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

**Locate**:
To move the Transport to a place on the Timeline.

**Loop range**:
The part of the Timeline that plays round and round while its switch is on.
_Avoid_: Loop alone, which is a clip's

**Time selection**:
A span of time over one or more rows of the Timeline.

**Tempo change**, **time signature change**:
A place on the Timeline from which another tempo or time signature counts. A *ramp* goes evenly from one tempo change to the next.

**Record**:
To write what is played into the Timeline or a Slot: a performance in the Grid, and what comes in on armed tracks.

**Count-in**:
Bars of the metronome before a recording starts, while the position stands still.
_Avoid_: Pre-roll

**Punch**:
To record only what lies inside the loop range.

**Take**:
One recording of a place on a track, kept in a row under it beside the others.
_Avoid_: Comp, version

**Use**:
Puts a take, or a part of it, on its track.

**Keep what was played**:
Makes clips of what came in on armed tracks while nothing was recorded.
_Avoid_: Capture, which copies playing clips into a Scene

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
A Modulation Source of a track whose curve comes from the clip that plays. The mapping is the track's, the envelope each clip's.
_Avoid_: Clip envelope (ambiguous between the two kinds)

**Crossfade**:
The span in which one audio clip fades out while the next fades in.

**Consolidate**:
To replace several clips of a track by one that sounds the same.

**Export**:
To render the Timeline into audio files.
_Avoid_: Bounce, which is meant for single tracks

**Tap Point**:
A place in a track where its signal can be taken for use elsewhere: before its effects, after them, or after its strip.

**Arm**:
To choose a track whose input is recorded.

**Monitor**:
Whether a track's input is heard: *Auto*, *On* or *Off*.

**Round trip**:
The time from Evenflow through the outputs and back in through the inputs.

**Outboard**:
Gear that Evenflow plays and hears: the outputs and inputs that belong to it, as set on this computer.
_Avoid_: Insert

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

**Hardware Instrument**, **Hardware Effect**:
A Device that sends notes or sound to gear outside the computer and brings its sound back.
_Avoid_: External instrument, external effect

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
A Modulation Source that generates its own signal: LFO, envelope, follower, step sequencer or random; or that makes one from its inputs. It belongs to a Track, a Stack or the Project.

**CV**:
A voltage inside Evenflow that moves something over time, as in a modular: 1 V is always an octave. It is not audio, and is worked out less often. In milestone 4 the window says *CV* where it says *Source* today.
_Avoid_: Control signal

**CV module**:
Something with inputs and outputs for CV, such as an LFO, an Attenuverter or a Gate sequencer. From milestone 4 on every Modulator is one.
_Avoid_: CV tool

**Scope**:
The window that shows CV over time, in volts.
_Avoid_: Oscilloscope, analyser

**Scope group**:
Up to four signals that the user looks at together in the Scope, under a name.
_Avoid_: Preset, scene

**Gate**:
A CV that is either on or off, such as that of a note while it is held. It starts what it is patched to.

**Point**:
A frame at which CV is worked out: every 16th of the song. Between points it goes in a straight line, but for its jumps.

**Notes cable**:
A cable that carries notes instead of CV: starts and ends with pitch and velocity, chords too.

**Hardware CV out**, **Hardware CV in**:
A channel of the audio interface that sends or takes CV.

**Macro**:
A control on a Stack that is a Modulation Source for many parameters at once.

**Voice**:
One note played by an Instrument, from its start until its sound has ended. A Modulator that is *per voice* has a copy for each.

**Destination**:
A parameter, plugin parameter, Hardware CV out, the pitch of a voice sent as CV or Modulation Amount that a Modulation Source drives.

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

**Automation**:
The change of a parameter's Base Value over the time of the Timeline, written as Points.
_Avoid_: Automation envelope

**Lane**:
The row under a track that holds the Automation of one Destination.

**Point**:
A place in a Lane or in an envelope of a clip, with a time and a value.

**Controller curve**:
What a MIDI clip holds of a pitch wheel, a pedal or another controller, over its time.
_Avoid_: CC lane (a Lane holds Automation)

**Take over**:
To move by hand a control that a Range, Automation or Clip Automation drives. What drives it waits until the control is released.

**Release**:
Gives a control that was taken over back to what drives it.

**Base Value**:
The value of a parameter before Offset modulation, as set by its control, its automation, or a Range mapping.

**CV**:
A control voltage leaving or entering the computer through an audio interface.

**Pitch table**:
The corrections that put one voice's output, cable and oscillator in tune.
_Avoid_: Tuning, which is meant for scales

### Audio

**Stretch**:
Changing an audio clip's timing without changing its pitch, or its pitch without changing its timing. Its modes are *Tape*, *Smooth* and *Slices*.
_Avoid_: Warp; Repitch and High quality, which the first two modes were called

**Anchor**:
A point tying a moment in a clip's audio to a musical position.
_Avoid_: Warp marker

**Transient**:
A moment in a file where a sound begins sharply, such as the hit of a drum.
_Avoid_: Onset

**Slice**:
The part of a clip from one cut to the next, which the Stretch mode *Slices* plays at its own speed.

### Playing and finding (milestone 5, proposed)

**Controller mapping**:
Joins a knob, button or pad of a MIDI controller to something in Evenflow.
_Avoid_: MIDI learn

**Pick-up**:
What a knob does while it does not stand where the value is: *Wait*, *Jump* or *Scale*.

**Cue**:
To hear a track on an output of its own, whatever its fader and mute do.
_Avoid_: PFL, preview, which is the browser's

**Crossfader**:
A control on Main that goes from the tracks on side A to those on side B.

**Place**:
A named point of the Timeline to jump to.
_Avoid_: Locator, marker

**Groove**:
A pattern that says how far the notes of a clip are moved and how much louder or softer they get.

**Tuning**:
The frequency that each note has, read from a scale file.
_Avoid_: Pitch table, which puts one oscillator right

**Expression**:
The bend, pressure and slide of a single note over its time.

**MIDI effect**:
A Device that changes notes before they reach the Instrument.

**Freeze**:
To play a track's rendered sound in place of its Devices, until it is unfrozen.

**Bounce**:
To make audio clips of clips.
_Avoid_: Export, which is meant for the Timeline

**Browser**:
The panel in which sounds, Devices, plugins and presets are found and heard.

**Tempo sync**:
Sharing tempo and beat with other programs on the network.
