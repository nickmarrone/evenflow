# Roadmap

Each milestone ends with something usable and a set of acceptance tests. Linux is the daily platform; Windows and macOS build and run the test suite in CI from the first commit, and ship as releases from milestone 6. The order after milestone 1 is a proposal for review.

## Milestone 1: first sound from the Grid

A plain UI on Linux, Grid only. Detailed in [m1/](m1/README.md).

- Audio Tracks and MIDI Tracks into Main; volume, pan, mute, solo.
- Audio clips stretched to tempo (Tape and one high-quality mode) and launched from Slots and Scenes.
- MIDI clips from `.mid` import and a minimal note editor, driving a VST3 or CLAP instrument in a Sandbox.
- An LFO Modulator reaching any parameter, plugin parameter or CV output, in Offset or Range mode.
- Polyphonic pitch/gate CV, CV modulation, clock and reset out, with two-point calibration per output.
- MIDI clock in and out, with a timing offset per MIDI port.
- Projects saved as folders, with crash-safe autosave and undo.
- Tested against VCV Rack (locally) and the UltraLite mk3.

## Milestone 2: mixing and devices

Detailed in [m2/](m2/README.md).

- Groups, Returns, Sends, sidechain inputs, track output routing to hardware outputs.
- Stacks with Layers and Macros.
- The remaining Modulators: envelope, follower, step sequencer; per-voice modulation.
- First built-in effects: utility, EQ, parametric EQ, compressor, filter, delay, reverb.
- Next Actions.

## After milestone 2: Evenflow's own look

Detailed in [look/](look/README.md).

The main window is rebuilt to the [approved design](../design/README.md): two layouts, Perform and Build, a view that shows modulation as patch cables, and a lock against accidental edits.

## Milestone 3: Timeline and automation

Detailed in [m3/](m3/README.md).

- The Timeline view, and how tracks switch between Grid clips and the Timeline.
- Recording a performance in the Grid into the Timeline.
- Track automation; Clip Automation and Clip Modulation.
- Tempo and time-signature changes over time.
- Export of the Main mix and of individual tracks.

## Milestone 4: recording

Detailed in [m4/](m4/README.md).

- Audio and MIDI recording into Slots and the Timeline, with monitoring, count-in and punching, placed by the measured latency.
- Takes, and choosing from them.
- Playing long files from the disk.
- Automatic transient and tempo detection; a slice Stretch mode for drums; final names for the Stretch modes.
- Hardware Instruments and Hardware Effects, in time with the mix; export in real time through them.
- The oscillator tuner, calibrating a whole CV chain per voice.
- CV in volts, with modules that have inputs and outputs, notes and CV made from each other, Hardware CV in, and following a clock from the modular.

## Milestone 5: performance and the rest of the toolbox

Detailed in [m5/](m5/README.md).

- MIDI mapping with takeover modes.
- Grooves, tunings, MPE, tempo sync over the network (Link, shown as tempo sync).
- The remaining audio effects (limiter, gate, saturator, distortion, chorus, phaser, flanger), all MIDI effects, and recording voltages.
- Freeze and bounce; the browser.
- The [Classic Filter](m5/12-classic-filter.md): ten filters after well-known analogue circuits.
- The [Multiband Compressor](m5/13-multiband-compressor.md).
- The [Classic Compressor](m5/14-classic-compressor.md): seven compressors after well-known ones.

## Milestone 6: release 1.0

- Releases for Linux, Windows and macOS; AU plugins.
- User documentation, installers, update checks.

## After 1.0

LV2 plugins; our own Stretch engine, made default only if it wins blind listening tests; audio to MIDI; video; stem separation; built-in instruments (sampler, drum sampler, two-oscillator synth); a scripting API for controllers; docking plugin editors on Linux.
