# Tracks and mixer

Milestone 1 has Audio Tracks and MIDI Tracks feeding Main. Groups, Returns and Sends come in milestone 2.

## Chains

- **TRK-1** A MIDI Track's chain is: MIDI effects (none built in yet), then at most one Instrument, then audio effects. An Audio Track's chain holds audio effects only. CV devices ([07](07-cv-and-sync.md)) can sit in either.
- **TRK-2** Signal flows through the chain in order. Inserting, removing, reordering or switching off a device never interrupts audio ([RT-2](01-engine-and-audio-io.md)).
- **TRK-3** A switched-off device passes its input through unchanged and uses no CPU, but keeps reporting its latency so timing does not jump when it is switched back on.
- **TRK-4** Chains are stereo. A mono source plays equally on both sides.

## Inputs and outputs

- **TRK-10** A MIDI Track's input is one MIDI port or all Track-enabled ports, and one channel or all channels ([MID-40](04-midi-clips.md)).
- **TRK-11** A MIDI Track's monitor is *Auto* (heard while the track is selected; recording adds arming in milestone 4), *On* or *Off*. Default Auto *(proposed)*.
- **TRK-12** A MIDI Track with no Instrument may send its notes to a MIDI output port and channel, to drive hardware.
- **TRK-13** Every track's audio goes to Main. Main goes to a chosen stereo output pair. Audio Track inputs and other output routings come later.

## Mixer strip

- **MIX-1** *Volume*: −inf to +6 dB, default 0 dB *(proposed)*.
- **MIX-2** *Pan*: constant power: a hard-panned side passes at unity (0 dB) and the centre is −3 dB on each side *(proposed)*; reset returns to centre.
- **MIX-3** *Mute*: silences the track's output.
- **MIX-4** *Solo*: exclusive by default (soloing a track un-solos others); with a modifier, several tracks can be soloed. While any track is soloed, every unsoloed track is silent.
- **MIX-5** *Meters* show peak and RMS of each track and of Main, and stay accurate above 0 dBFS ([SIG-2](01-engine-and-audio-io.md)). A track's meter reads what the track adds to Main, after its volume, pan, mute and solo; Main's reads after Main's volume. Peak is the highest sample, held by the bar and falling at 20 dB/s, with a marker held for 2 s; RMS is over 300 ms; a level above 0 dBFS lights a clip indicator until the user clears it *(proposed)*.
- **MIX-6** Volume, pan, mute and solo are parameters: each can be a Destination, except solo *(proposed)*.
- **MIX-7** Main has volume and meters, and an effects chain.
