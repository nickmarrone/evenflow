# Engine and audio I/O

## Audio device

- **IO-1** On Linux, Evenflow talks to the JACK API, which PipeWire provides; plain ALSA is the fallback when no JACK server is reachable.
- **IO-2** Evenflow uses one audio device at a time. Several interfaces are combined by the operating system (PipeWire's graph, a macOS aggregate device), not by Evenflow.
- **IO-3** Supported sample rates: 44.1, 48, 88.2, 96, 176.4 and 192 kHz. Supported buffer sizes: whatever the device offers from 16 to 4096 frames.
- **IO-4** The user names input and output channels and pairs them into stereo channels; tracks choose from these names. CV outputs are marked here ([CV-1](07-cv-and-sync.md)).
- **IO-5** Changing the device, sample rate or buffer size while playing stops the transport, reconfigures, and keeps the Project intact; plugins are told the new rate and size.
- **IO-6** Under JACK, Evenflow appears as one client whose ports carry the channel names, so other applications such as VCV Rack can be linked to it.

## Real-time rules

- **RT-1** The audio thread never allocates or frees memory, takes a lock, waits on another thread, performs I/O, or calls into code that might. Debug and CI builds check this with RealtimeSanitizer.
- **RT-2** Edits reach the audio thread as a newly compiled render graph swapped in atomically ([ADR 0007](../../adr/0007-one-process-immutable-render-graph.md)). An edit never causes a click: removed parts fade out over a few milliseconds, added parts fade in.
- **RT-3** The render graph runs on a worker pool, by default one thread per core less one left for the UI *(proposed)*; the user can lower it. Tracks with no dependency on each other process in parallel.
  - *Detail (proposed).* While a device plays, the pool's threads ask the system for real-time priority, below the device's own audio thread, so that other programs do not make a block late. On Linux, where the user may not raise priorities, they ask RealtimeKit. Without it they run at ordinary priority. A system may grant it to only some of them: if that is at least half of those wanted, the rest do not render, as a block would have to wait for one that another program holds up.
  - *Detail (proposed).* The threads that run the plugins of a Sandbox ([PLG-11](06-plugins.md)) ask for real-time priority too, as a block waits for them. RealtimeKit grants a user only some 25 such threads, so they ask after those that render; the plugins of a Sandbox that gets none run at ordinary priority. A plugin that runs on for a tenth of a second loses the priority, and is only late.
  - *Detail (proposed).* Between two blocks the pool's threads already do the heavy steps of stretching that the next block needs ([ADR 0016](../../adr/0016-stretch-ahead-between-blocks.md)). It adds no latency, and the sound is the same whether they get to it or not.
- **RT-4** A buffer that misses its deadline is counted and shown to the user (dropout counter); the engine never stops itself because of one.
  - *Detail (proposed).* The CPU load ([UI-2](10-ui.md)) is the share of each block's time that was used, counting the work done ahead between blocks.
- **RT-5** Every parameter accepts a new value at any sample within a block; internal devices apply modulation at audio rate.

## Signal

- **SIG-1** Audio is 32-bit floating point between devices. Internal processing may use 64-bit where precision matters (filter state, time keeping).
- **SIG-4** Every mix point (each track's sum into Main, and later Groups and Returns) adds its inputs in 64-bit accumulators, so a mix of many tracks is exact.
- **SIG-2** The signal is not clipped inside Evenflow. Levels above 0 dBFS are shown as clipping on meters and are clipped only by the audio device.
- **SIG-3** A track or device with no input and nothing playing produces exact digital silence, and may skip processing when its output is provably silent.

## Latency compensation

- **LAT-1** Every path is delayed so that signals produced for the same musical time arrive at Main, and at every hardware output including CV, together. This covers audio, notes, CV, and (from milestone 2) Sends and sidechains. *From milestone 4: what is played live is not held back ([LAT-8](../m4/01-inputs-and-monitoring.md)).*
- **LAT-2** A plugin that changes its latency while running is compensated again without stopping the transport, accepting a short glitch on that path. *From milestone 4: what is played live is not held back ([LAT-8](../m4/01-inputs-and-monitoring.md)).*
  - *Detail (proposed).* Every track arrives at Main as late as the track whose plugins report the most latency together; the metronome's click is as late as the tracks, at Main or at an output of its own. A track is held back before its volume, pan, mute and solo, so those still act at once. A plugin that is loading or missing counts for nothing until it plays. When a track's delay changes, its sound fades from the old to the new one within a few milliseconds; a longer delay can leave a gap as long as the difference. Messages to hardware MIDI ports and the voltages of CV outputs are as late as the tracks, clocks and gates included ([CV-6](07-cv-and-sync.md)).
  - *Detail (proposed).* Neither notes nor voltages fade when the delay changes. On a longer delay a CV output holds its last voltage and MIDI messages wait until the rest is due; on a shorter one a CV output jumps to the voltage that is due and the messages that are overdue leave at once, in order. No message is lost or sent twice.
- **LAT-3** The total output latency (device plus compensation) is shown in the I/O settings.
  - *Detail (proposed).* It is shown in milliseconds, with the device's and the plugins' share when a plugin adds any, and follows changes while the page is open. The device's share is what the device or the JACK server reports for the audio outputs, the longest of them; under JACK it depends on what the outputs are connected to and is 0 while nothing is.

## Performance targets *(proposed)*

- **PERF-1** On the development machine (16 cores) at 48 kHz and 128-frame buffers, 64 stereo Audio Tracks each playing a Rubber Band–stretched clip play without dropouts.
  - *Detail (proposed).* Measured as no dropout ([RT-4](#real-time-rules)) in 60 seconds of 64 loops, each at a tempo of its own and half of them at 44.1 kHz, all launched together on the next bar.
  - *Detail (proposed).* A stretched clip must hear a tenth of a second of its audio before it can sound. A clip that waits for its launch quantization ([TR-10](02-transport-and-grid.md#launch-quantization)) does that little by little in the half second before it starts. One launched without quantization, or with the Transport stopped, does it all in the block it starts in, so many of those at once can still cost a dropout at their start.
- **PERF-2** An LFO driving 256 Destinations at audio rate costs less than 5 % of one core.
  - *Detail (proposed).* Measured as the time a block of a 256-track Project takes with an LFO on every track's volume, less the time it takes without the LFO, on one thread.
- **PERF-3** Opening a Project with 64 tracks takes under 3 seconds, excluding plugin loading.
  - *Detail (proposed).* Measured from asking for the Project until it can play, its 256 loops (four a track, half at 44.1 kHz) read from the disk. Waveform overviews may follow.

## Platforms

- **PLAT-1** Milestone 1 must run on Linux under PipeWire and under X11 or XWayland.
- **PLAT-2** Every commit builds and runs the automated tests on Linux, Windows and macOS in CI, including sanitizer builds (address, undefined behaviour, thread, realtime) on Linux.
