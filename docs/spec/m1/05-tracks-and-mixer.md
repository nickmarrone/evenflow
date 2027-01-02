# Tracks and mixer

Milestone 1 has Audio Tracks and MIDI Tracks feeding Main. Groups, Returns and Sends come in milestone 2.

## Chains

- **TRK-1** A MIDI Track's chain is: MIDI effects (none built in yet), then at most one Instrument, then audio effects. An Audio Track's chain holds audio effects only. CV devices ([07](07-cv-and-sync.md)) can sit in either.
- **TRK-2** Signal flows through the chain in order. Inserting, removing, reordering or switching off a device never interrupts audio ([RT-2](01-engine-and-audio-io.md)).
- **TRK-40** A Device can go to the chain of another track, a Group, a Return or Main, or of a Layer of a Stack, where a new one of its kind could stand: dragged by its head onto the track, or with *Move to* in its menu. It stays the same Device, so what is mapped to it or from it stays too, and its automation; what heard the notes of the track it was on hears those of the new one. Clip Automation for it in the clips of the track it was on goes ([CLA-1](../m3/05-clip-envelopes.md)). An Instrument takes the place of the one there. It is one undo step *(proposed)*.
- **TRK-3** A switched-off device passes its input through unchanged and uses no CPU, but keeps reporting its latency so timing does not jump when it is switched back on. A built-in effect that holds sound (a chorus, a phaser, a flanger, or one with a latency) then begins anew, and is heard once it is full of the present sound, after a tenth of a second at the most *(proposed)*.
  - *Detail (proposed).* A switched-off plugin is given no audio to process, and its instance stays loaded, so switching it on again does not load it again. An Instrument that is switched off plays nothing, since it has no audio input to pass through; the effects after it still run, so their tails finish. Notes that come while it is off are dropped; the ends of notes it was still playing are sent when it is switched on. The switch is saved with the device only when it is off; a Project saved before it existed has every device on. A switched-off plugin keeps its reported latency in its chain's total ([LAT-1](01-engine-and-audio-io.md)): the sound that passes it by is held back for as long as the plugin would have taken.
- **TRK-4** Chains are stereo. A mono source plays equally on both sides.

## Inputs and outputs

- **TRK-10** A MIDI Track's input is one MIDI port or all Track-enabled ports, and one channel or all channels ([MID-40](04-midi-clips.md)).
- **TRK-11** A MIDI Track's monitor is *Auto* (heard while the track is selected; recording adds arming in milestone 4), *On* or *Off*. Default Auto *(proposed)*. *From milestone 4: *Auto* counts armed tracks too ([TRK-35](../m4/01-inputs-and-monitoring.md)).*
- **TRK-12** A MIDI Track with no Instrument may send its notes to a MIDI output port and channel, to drive hardware.
- **TRK-13** Every track's audio goes to Main. Main goes to a chosen stereo output pair. Audio Track inputs and other output routings come later.
  - *Detail (proposed).* Main goes to the device's first two outputs, or to any stereo pair the user made of its outputs ([IO-4](01-engine-and-audio-io.md)). The choice belongs to the computer and its interface, so it is in the user's settings and not in the Project ([PRJ-5](08-project.md)). While the chosen pair does not exist, Main goes to the first two. Main's outputs cannot be CV outputs ([CV-1](07-cv-and-sync.md)); the first two can be once Main goes elsewhere.

## Mixer strip

- **MIX-1** *Volume*: −inf to +6 dB, default 0 dB *(proposed)*.
- **MIX-8** As a Destination ([MOD-2](09-modulation.md)), volume's range is a travel from 0 (−inf) to 1 (+6 dB), with the gain the cube of the travel scaled to +6 dB, so 0 dB sits at about 0.79 *(proposed)*. Offsets add on the travel and the sum is clamped to it ([MOD-1](09-modulation.md)). The fader itself moves as before.
- **MIX-2** *Pan*: constant power: a hard-panned side passes at unity (0 dB) and the centre is −3 dB on each side *(proposed)*; reset returns to centre.
- **MIX-3** *Mute*: silences the track's output.
- **MIX-4** *Solo*: exclusive by default (soloing a track un-solos others); with a modifier, several tracks can be soloed. While any track is soloed, every unsoloed track is silent.
- **MIX-5** *Meters* show peak and RMS of each track and of Main, and stay accurate above 0 dBFS ([SIG-2](01-engine-and-audio-io.md)). A track's meter reads what the track adds to Main, after its volume, pan, mute and solo; Main's reads after Main's volume. Peak is the highest sample, held by the bar and falling at 20 dB/s, with a marker held for 2 s; RMS is over 300 ms; a level above 0 dBFS lights a clip indicator until the user clears it *(proposed)*.
- **MIX-6** Volume, pan, mute and solo are parameters: each can be a Destination, except solo *(proposed)*.
  - *Detail (proposed).* Pan's range runs from hard left to hard right, and the balance between the sides follows it sample by sample. Mute is a switch ([MOD-8](09-modulation.md)): the track is silent while the modulated value is in the upper half, and goes and comes back in a few milliseconds, without a click. A track that modulation mutes counts as any muted track, and one that modulation unmutes is still silent while another is soloed.
- **MIX-7** Main has volume and meters, and an effects chain.
  - *Detail (proposed).* The chain holds plugin effects only: no Instrument, no CV output device. They are added, moved, switched off, removed and edited as a track's are, and process the sum of the tracks before Main's volume. What they report as latency comes on top of the tracks' ([LAT-1](01-engine-and-audio-io.md)). The metronome does not go through them ([TR-7](02-transport-and-grid.md)), but is as late as they are. While an effect of Main cannot play, because it is missing or its Sandbox crashed ([PLG-12](06-plugins.md), [PLG-50](06-plugins.md)), Main is silent, as a track would be: without it, Main could suddenly be much louder. The tracks play on, as their meters show, and switching the effect off brings the sound back.
