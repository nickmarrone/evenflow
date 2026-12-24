# Inputs, monitoring and latency

What comes into Evenflow from outside, how it is heard, and how late it is. How it is recorded is in [Recording](02-recording.md).

The input channels have had names and stereo pairs since milestone 1 ([IO-4](../m1/01-engine-and-audio-io.md)), and an Audio Track has been able to take in another track since milestone 2 ([TRK-23](../m2/02-routing.md)). New is that a track takes in a hardware input, is armed, and knows how late its input is.

## Inputs of an Audio Track

- **TRK-31** An Audio Track's input may be a hardware input of the audio device, mono or stereo, by the name the user gave it, beside the choices of [TRK-23](../m2/02-routing.md). Several tracks may take the same one. A new Audio Track has no input, so that a microphone is never heard by surprise *(proposed)*.
- **TRK-32** The Project remembers a hardware input by its name. If the device has none of that name, the input is silent and shown as missing, and the choice is kept for when it is back, as with an output ([TRK-22](../m2/02-routing.md)). A track whose input is missing cannot be armed, and one that was armed says that it will not be recorded.
- **TRK-33** An Audio Track may take *Main* as its input, to record a whole performance into one clip. Taken this way Main is only recorded and never heard through the track, so it closes no loop ([TRK-27](../m2/02-routing.md)). It is taken after Main's volume, without the metronome, previews and *Listen* ([Q9](open-points.md#q9)).
- **IO-7** What comes in reaches a track's input as the device delivers it: no gain, filter or dither, and a steady voltage stays one. A sample that is not a number is read as silence ([SIG-5](../m2/02-routing.md)).
- **IO-8** The level of a hardware input is metered before the chain, on every track that takes it and in the audio settings, also while the track is not armed. Three samples in a row at full scale light a clip indicator until the user clears it: there the interface has cut the peaks off, and no fader brings them back *(proposed)*.

## Monitoring

- **TRK-34** An Audio Track's input has a monitor of *Auto*, *On* or *Off*, in place of the switch of [TRK-25](../m2/02-routing.md).
  - *Auto:* the input is heard while the track is armed, except while a clip of the track sounds and the track is not being recorded. So one hears what one is about to play, plays, and hears it back.
  - *On:* always heard, as for a modular that plays all the time. *Off:* never, as when the interface's own mixer lets it be heard.

  The default is *Auto* for a hardware input and *On* for the sound of another track, as before ([Q4](open-points.md#q4)). Choosing Main has no monitor.
- **TRK-35** *Auto* on a MIDI Track ([TRK-11](../m1/05-tracks-and-mixer.md)) means: heard while the track is selected or armed. Its clips are heard with it, as before ([MID-40](../m1/04-midi-clips.md)).
- **TRK-36** The monitored input goes through the track's chain and strip together with its clips. Switching between the two is declicked. The monitor never changes what is recorded.

## Arming

- **TRK-37** An Audio Track with an input, and every MIDI Track, can be *armed*: *Record* then takes what comes in on it. Several can be armed; a click arms or disarms one and leaves the others, since a track recorded for nothing is worth less than one that was forgotten. Ctrl+click (Cmd on macOS) arms only this one, and *Disarm all* disarms all *(proposed)*. Groups, Returns and Main cannot be armed.
- **TRK-38** Arming is not saved and not an undo step, so that no Project opens with a live microphone *(proposed)*. While nothing is recorded it starts and stops nothing, and selecting a track does not arm it.
- **TRK-39** An armed track records its input before the chain. For an Audio Track that is its input with the tracks whose output it is, without its clips; for a MIDI Track, the notes it takes ([TRK-10](../m1/05-tracks-and-mixer.md), [TRK-26](../m2/02-routing.md)). The track's volume, pan, Mute, Solo, delay and Devices do not change it, nor does a plugin on it that crashes. To record a track with its effects, another Audio Track takes it at a tap point.

## Latency

- **LAT-6** Evenflow knows how late each input is: what the device or the JACK server reports for it, plus a *correction* the user measured (LAT-7) or typed, from −100 to +100 ms. The output's latency is known already ([LAT-3](../m1/01-engine-and-audio-io.md)). Both are taken anew when the connections, the rate or the buffer size change. The *round trip* is the two together, and is shown beside the output latency in the audio settings.
- **LAT-7** *Measure round trip* in the audio settings sends a short test sound at −12 dBFS from an output the user chooses to an input joined to it by a cable, and shows what was reported, what was measured and the difference, which *Use this* makes the correction. It repeats the measurement three times; if they differ by more than one sample, or nothing comes back within 2 s, it says so and changes nothing *(proposed)*. It asks before it sends, plays only on that output, and is there only while the transport is stopped. The output cannot be a CV output.
  - *Detail (proposed).* A correction belongs to the computer: it is kept by device, sample rate and buffer size, as calibrations are kept by device ([PRJ-5](../m1/08-project.md)). For a rate or size that was never measured, the correction of the nearest one is used and the page says so.
- **LAT-8** What is played live is not held back for the other tracks. A monitored input, and notes played live, are heard after the device's latency and that of the Devices they go through on the way to the speakers, whatever latency other tracks have. The clips of the same track stay in time with the other tracks.
  - *Detail (proposed).* Until now a track waits behind its chain for the latest one ([LAT-2](../m1/01-engine-and-audio-io.md)), so one plugin with 50 ms on any track makes every keyboard 50 ms late. On a track that is monitored, the clips wait ahead of the chain instead. A change between the two is a change of latency as in LAT-2. Followers and sidechains that hear a live track hear it as it is.
  - *Detail.* A track is played live while its hardware input is heard ([TRK-34](#monitoring)), or while notes from a MIDI port are heard on it ([TRK-11](../m1/05-tracks-and-mixer.md)): selecting a MIDI Track is enough. What a live track goes into on the way to the speakers does the same, so a Group's other tracks wait ahead of it. Automation and Modulators on it follow the mix, for what is played too. Going live leaves no gap. The track goes back once nothing plays on it any more, or the transport stops. Notes to a MIDI port and to CV leave at once as well. If the track sends to a Return that is late itself, or Main has Devices that are, the track waits for those, and its strip shows by how much, *+20 ms*. The tip and the menu of the monitor name what it waits for: *+20 ms by Reverb*. On a MIDI Track the card *Notes in* says it.

## Outboards

An *Outboard* is gear that Evenflow plays and hears: a modular that gets clock and voltages and whose sound comes back, or a synthesizer on a MIDI port and an input. What it plays comes back a round trip late, so in the mix it drags, by about 10 ms at 48 kHz and 128 frames.

- **LAT-9** In the audio settings the user makes an Outboard by giving it a name and choosing its outputs (CV outputs, audio outputs, MIDI output ports) and its inputs. An output or input is in at most one. It says how things are cabled, so it belongs to the computer and not to the Project ([PRJ-5](../m1/08-project.md)).
- **LAT-10** While *In time* is on for an Outboard (default), what leaves by its outputs, clock, gates, voltages, notes and audio alike, leaves a round trip earlier than Main's sound for the same musical time. The sound that comes back on its inputs is then in time with the mix, within one sample where the round trip is known exactly. Everything else waits for as long, which is part of the latency that is shown ([LAT-3](../m1/01-engine-and-audio-io.md)). What latent plugins add already is used first, and live playing is not delayed (LAT-8) ([Q11](open-points.md#q11)).
  - *Detail (proposed).* An Outboard has a time of its own from −20 to +100 ms, typed or measured as in [HWD-8](06-hardware-devices.md), for gear that answers late. Latent Devices on the track its sound comes in on make it late by what they add; the track says by how much.
- **LAT-11** With *In time* off, or for outputs in no Outboard, everything leaves together with Main's sound, as before ([CV-6](../m1/07-cv-and-sync.md)): right for a modular that is heard through a mixer of its own. An Outboard costs nothing while no track takes one of its inputs with a monitor of *On* or *Auto*, or records it: nothing then waits for it *(proposed)*.
- **SYNC-16** The clock of a port or CV output in an Outboard leaves early with everything else on it. The port's own offset ([SYNC-3](../m1/07-cv-and-sync.md)) is added to that.

## Notes and controllers played live

- **MID-41** Beside notes, a MIDI Track passes on live what a controller sends on the channel it listens to: pitch bend, control changes, channel pressure and program changes. They go where its notes go: to the Instrument, to a MIDI output port and channel, or to the Instrument of another track, on the frame they arrived plus one buffer ([SYNC-6](../m1/07-cv-and-sync.md)). They reach a plugin in the way of its format; a plugin that offers no way for one does not get it. Pressure on single keys and MPE come in milestone 5.
- **MID-42** The sustain pedal (control change 64) holds the notes of the pitch and gate device: a gate stays high until both the key and the pedal are up. Plugins and MIDI gear get the pedal itself *(proposed)*.
- **CV-34** Pitch bend from the track's input and from its clips ([MID-43](02-recording.md)) bends the pitch and gate device, by the range of [CV-12](../m1/07-cv-and-sync.md). With both at once, the one that moved last counts.
  - *Detail.* CV-12 has been in the engine since milestone 1, but no wheel was connected to it.
