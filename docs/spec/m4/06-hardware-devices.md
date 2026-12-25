# Hardware Instruments and Hardware Effects

Gear outside the computer, used in a chain like any Device: notes or sound go out, sound comes back in, and it is in time.

## Hardware Instrument

- **HWD-1** A *Hardware Instrument* stands where an Instrument does, on a MIDI Track or in a Layer. It sends the track's notes and controllers ([MID-41](01-inputs-and-monitoring.md)) to a MIDI output port and channel, and brings a hardware input, mono or stereo, into the chain, with a *Gain* from −inf to +24 dB. Without an input its notes leave with Main's sound, as those of a track that sends to the port do *(proposed)*. The track's effects, strip and Sends then work on that sound.
- **HWD-2** The [pitch and gate device](../m1/07-cv-and-sync.md) gets the same *Audio in* and *Gain*, with none by default, so a voice of the modular is an Instrument with a sound of its own. Without an input it does what it did.
- **HWD-3** The input is heard for as long as the Device is on, whatever the track's monitor, since it is the sound of the track's clips. Switched off, it sends no notes and is silent; notes that sound are ended.

## Hardware Effect

- **HWD-4** A *Hardware Effect* stands where an audio effect does, on any track, Group, Return or Main and in Layers. It sends the sound that reaches it to a hardware output, mono or stereo, and what comes in on a hardware input takes its place. It has *Send* and *Return* gains from −inf to +24 dB, default 0 dB, and *Mix*, 0–100 %, default 100 %, whose dry side is as late as the wet one ([FX-4](../m2/06-effects.md)).
- **HWD-5** Its output may be shared with nothing else: an output that Main, the metronome, a track or another Hardware Effect uses is listed with that name and cannot be chosen, since the gear would hear both. CV outputs are not offered.
- **HWD-6** Switched off, it passes its input through and sends nothing. Its latency stays, as with any Device ([TRK-3](../m1/05-tracks-and-mixer.md)).

## Time

- **HWD-7** A Hardware Device reports its round trip ([LAT-6](01-inputs-and-monitoring.md)) plus its own *Time* as latency, and it is compensated as a plugin's is ([LAT-1](../m1/01-engine-and-audio-io.md)). What it sends leaves as early as is needed for its sound to be back in time. So a clip that plays gear through one is in time with every other track, within one sample where the round trip is known exactly ([Q11](open-points.md#q11)). The offset of the MIDI port is not added to it, since *Time* has what there is to make up for *(proposed)*.
- **HWD-8** *Time*, −20 to +100 ms, default 0, in 0.1 ms steps or in samples, is what the gear itself takes. *Measure* finds it: an effect gets a click, an Instrument one short note at pitch 60, and what is heard after how long sets it. If nothing comes back within 1 s, or it is too soft to tell from the noise, it says so and changes nothing. It is done while the transport is stopped, and is one undo step.
- **HWD-9** Notes that are played live through a Hardware Instrument leave at once ([LAT-8](01-inputs-and-monitoring.md)).
- **HWD-10** Where a Hardware Device uses an output that is in an Outboard ([LAT-9](01-inputs-and-monitoring.md)), the time of that Outboard counts and the Device's own is not used, so that nothing is made up for twice. The card says so. It counts whether or not that Outboard is *In time* *(proposed)*.

## When it is not there

- **HWD-11** Ports, outputs and inputs are remembered by name. If one is missing, a Hardware Instrument is silent and a Hardware Effect passes its input through as late as before; the card says what is missing, and it is a problem in the list ([UI-58](../look/01-window.md)). When it is back it is used again, without a click.
- **HWD-12** The gains and *Mix* of a Hardware Device are Destinations; *Time* is not, since it is latency, as with the compressor's *Look Ahead* ([FX-2](../m2/06-effects.md)). The Device has a name, states A and B and presets as other Devices have ([DEV-1](../m2/05-devices-and-presets.md)). A copy uses the same ports and says so. Gear cannot be emptied, so *Clear sound* and *Stop all sound* close the return for 20 ms and send All Notes Off; what the gear still plays is heard again after that.

## Exporting it

This settles [EXP-15](../m3/07-export.md), which left the sound of hardware out of a file.

- **EXP-17** When something in the export comes from hardware, the export window offers *In real time*, on by default. Hardware is: Hardware Devices, and Audio Tracks whose monitored input belongs to an Outboard ([LAT-9](01-inputs-and-monitoring.md)). With it off, the export is as fast as before and the window names what will be missing. Other live inputs are never in it ([EXP-2](../m3/07-export.md)).
- **EXP-18** In real time, the device plays the range once and it can be heard. Clocks, notes and voltages go out as when playing, which takes the place of EXP-15 for this case. The range is preceded by 1 s of standing still, in which gates are at 0 V and pitches have their first value *(proposed)*. The files have the length, start and content that [EXP-3](../m3/07-export.md) to [EXP-8](../m3/07-export.md) ask for.
- **EXP-19** The tail after the range ([EXP-9](../m3/07-export.md)) is a fixed time in real time, default 5 s, since the noise of gear never falls below −90 dBFS. *As a loop* ([EXP-10](../m3/07-export.md)) plays the range twice.
- **EXP-20** A dropout, sound that came too late from the disk, or a device that goes away spoils such an export. The export goes on if it can, says at which bars it happened, and offers to do it again; a device that is gone ends it, and nothing is left ([EXP-11](../m3/07-export.md)).
- **EXP-21** Two exports in real time do not give the same bytes ([EXP-13](../m3/07-export.md) does not hold), but every track without hardware is the same in both, and all are in time with each other within one sample.
