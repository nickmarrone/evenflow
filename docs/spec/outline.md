# Outline: after milestone 1

Behaviour beyond milestone 1, one level of detail lower than the [milestone 1 spec](m1/README.md). Milestone 2 has its [own spec](m2/README.md) now, which counts where the two differ. Each section becomes a detailed spec before its milestone starts. The milestone for each is in the [roadmap](roadmap.md).

## Grid and launching (milestone 2)

- Launch modes: *gate* (plays while held), *toggle* (press to start, press to stop), *repeat* (retriggers every quantization step while held).
- *Legato*: a newly launched clip takes over the replaced clip's position, keeping sync.
- Empty Slots that do not stop their track when their Scene launches; cancelling a pending Scene; selecting the next Scene on launch; capturing the playing clips into a new Scene.
- Scene tempo and time signature, applied when the Scene launches.
- Nudging and scrubbing a playing clip by quantization steps.
- **Next Actions**, per clip and per Scene: two actions with relative chances; timing linked to the clip's end or loop count, or a fixed time after launch; actions stop, play again, previous, next, first, last, any, other and jump; scope is the *run* of adjacent filled Slots; a Project-wide switch; Scene actions take over from clip actions. To settle: how chances are expressed, quantization of Next Actions, *previous* at the top of a run, jumps to empty Slots.

## Mixing and routing (milestone 2)

- **Groups**: sum their tracks, have their own chain and strip, hold no clips, nest; a Group's Slot in a Scene launches or stops its tracks' clips in that row.
- **Returns and Sends**: each track has one Send per Return; pre- or post-fader per Send *(to settle: per Send or per Return)*; Returns sending to Returns, cycles resolved with a one-block delay.
- Solo rules with Groups and Returns: soloing keeps audible every track on the path from the soloed track to Main, and Sends into a soloed Return.
- Track outputs to hardware outputs, to other tracks, or to Sends only; track inputs from other tracks at chosen tap points; multi-output and multi-timbral plugins.
- Sidechain inputs for effects and plugins: source, gain, mix and listen.
- Track delay in milliseconds or samples.

## Devices and modulation (milestone 2)

- **Stacks** of parallel Layers with Macros; Layer selection by key, velocity or a chain selector; Stacks inside Stacks.
- Modulators: envelope (triggered by notes or launches), follower (amplitude of a chosen signal, with rise, fall, delay and sidechain source), step sequencer (steps, length, rate, glide, randomness).
- **Per-voice modulation**: per-voice Modulators on Instruments and Stacks; per-note modulation to CLAP plugins, *mono* fallback elsewhere.
- A/B states for built-in devices; presets; default parameter sets.
- Plugin parameter configuration: a chosen subset and order shown in the panel.

## Built-in effects

- Milestone 2: utility (gain, width, phase, mono), EQ (three bands with kills), parametric EQ (eight bands), compressor (with sidechain), filter (with envelope and LFO), delay (synced or free, ping-pong, feedback filter), reverb.
- Milestone 5: limiter, gate, saturator, distortion, chorus, phaser, flanger.
- MIDI effects (milestone 5): arpeggiator, chord, scale, note length, random.
- CV tools (milestone 5): CV input as a Modulation Source, the remaining CV utilities.

## Timeline and automation (milestone 3)

- The Timeline: clips placed in time on tracks; each track plays either its Grid clip or its Timeline clips, until told to return to the Timeline; recording a Grid performance into the Timeline.
- Track automation lanes on the Timeline; Clip Automation and Clip Modulation inside clips.
- Override: moving an automated parameter takes it off automation until re-enabled; Offsets keep working; Range-driven parameters cannot be overridden.
- Deleting automation leaves the parameter at its default *(to settle: or at its current value)*.
- Breakpoint editing: insert, move, curve, draw, shapes, stretch and skew, simplify; stepped envelopes for discrete parameters.
- Tempo and time-signature changes over time; tempo automation; a clip as tempo leader.
- Timeline fades, crop, reverse, split and consolidate.
- Export: Main, all tracks, or chosen tracks; WAV, AIFF, FLAC at 16, 24 or 32 bits, dither once at the end; render as loop; real-time rendering when hardware is in the path.

## Recording (milestone 4)

- Arming, monitoring modes, count-in, punch in and out, recording into Slots and the Timeline, MIDI overdub.
- Takes and comping: lanes of takes, choosing regions from each.
- Compensation of monitoring latency in what is recorded.
- External instrument and external effect devices: MIDI or audio out, audio back in, with measured round-trip latency.
- Automatic transient and tempo detection; Anchors from transients; quantizing audio to the grid.
- A slice Stretch mode for drums; final names for all Stretch modes.
- The oscillator tuner: sends voltages, hears the oscillator through any audio input, and builds a per-voice tuning table for the whole CV chain.

## Performance and control (milestone 5)

- MIDI mapping of any parameter, with takeover modes so a knob does not make a value jump.
- Launching clips from pads, with launch velocity scaling the clip's volume, 0–100 %.
- Cue output and a crossfader.
- Grooves: timing and velocity templates applied to clips, committed or live.
- Tunings: loading scale and keyboard mapping files; reaching plugins through per-note tuning expressions where supported, otherwise pitch bend per note on separate channels; CV pitch outputs apply tunings directly.
- MPE input, editing and output.
- Tempo sync over the network (Link), shown as tempo sync.
- Freeze and bounce of tracks; the browser for files, devices and plugins, with search and preview.
- Advanced note editing: quantize, humanize, fold, mute notes, split, join, chance, scale tools, transforms and generators.

## Release 1.0 (milestone 6)

Releases on Linux, Windows and macOS; AU plugins; user documentation; installers.

## After 1.0

LV2 plugins; our own Stretch engine, made default only if it wins blind listening tests; audio to MIDI; video; stem separation; built-in instruments (sampler, drum sampler, two-oscillator synth); a scripting API for controllers; docking plugin editors on Linux.
