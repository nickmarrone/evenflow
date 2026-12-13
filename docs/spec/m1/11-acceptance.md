# Milestone 1 acceptance

Milestone 1 is done when every *must* in the milestone 1 files holds, each is covered by an automated test where the behaviour can be observed without a person, and the scenarios below pass. [Coverage](coverage.md) lists what checks each.

## Test layers

- **TEST-1** *Engine tests* run without a window or an audio device: the engine renders blocks offline into buffers, and tests compare them with expected audio, notes and CV. They run on all three platforms in CI.
- **TEST-2** *Loopback tests* run in CI with a fake audio device that feeds outputs back to inputs inside the process, so CV and clock timing can be measured sample by sample.
- **TEST-3** *VCV Rack tests* run locally on Linux only. Evenflow and a headless VCV Rack run a fixed patch, with VCV Rack's own user folder and its JACK library supplied by PipeWire, so they never touch the user's Rack settings. Rack's audio module maps its full scale to ±10 V, so with Evenflow's default span the voltages compare directly.
- **TEST-4** *Hardware checks* with the UltraLite mk3 are a [written procedure](../../hardware/ultralite-mk3.md) run by a person before the milestone closes.
- **TEST-5** *Plugin tests* use a small set of freely redistributable VST3 and CLAP plugins built in CI, including a test plugin that reports every parameter event and note it receives, and one that crashes on command.

## Scenarios

1. **Stretched loop on the Grid.** Import a 4-bar drum loop recorded at 95 BPM, set the Project to 120 BPM, launch it: it plays in time with the metronome for 64 bars with drift under one sample, in both Repitch and the high-quality mode.
2. **Scene launch.** A Scene with four clips of different lengths launches on the next bar; all four start on the same sample.
3. **MIDI to plugin.** A MIDI clip imported from `.mid` plays a CLAP instrument and a VST3 instrument; the test plugin receives every note at the right sample offset.
4. **LFO everywhere.** One LFO drives, at once, a track's volume (Offset), a CLAP plugin parameter (Range), a VST3 plugin parameter and a CV output. The CV output measured through the loopback matches the LFO shape within 0.1 % of the span.
5. **Poly CV in VCV Rack.** A 4-voice pitch/gate device plays a chord into VCV Rack; Rack's oscillators measure the expected frequencies within 1 cent after calibration, and gates line up with the audio click within one sample.
   - *Detail (proposed).* Rack's voltages are exact, so the patch puts each pitch output off by a gain and an offset of its own, and the test calibrates them from what comes back, as a user with a meter would ([CV-3](07-cv-and-sync.md)).
6. **Clock out.** Clock and reset out drive VCV Rack's clocked sequencer for 10 minutes at 120 BPM without losing or gaining a step.
   - *Detail (proposed).* Evenflow and Rack render the ten minutes together as fast as they can, frame for frame as in real time, so that the test takes seconds and no busy moment of the computer can spoil it.
7. **MIDI clock round trip.** Evenflow sends MIDI clock through a loopback MIDI port to a second Evenflow instance following it; after a tempo change from 120 to 90 BPM, the follower settles within two beats.
8. **Crashing plugin.** The crash-on-command plugin crashes during playback: audio continues on every other track, the plugin shows as crashed, and reloading it restores its state.
9. **Save, quit, reopen.** A Project using all of the above saves, reopens identically (the document compares equal), and a forced kill during playback loses at most the last autosave interval.
10. **UltraLite.** With an external gain stage or within its 1 V range, a pitch output calibrated with a meter is within 5 mV of the requested voltage across its range (hardware procedure).
