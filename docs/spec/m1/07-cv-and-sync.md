# CV and MIDI sync

CV leaves the computer through DC-coupled outputs of the audio interface. Milestone 1 sends CV; CV input is milestone 5.

## CV outputs

- **CV-1** The user marks any output channel of the audio device as a CV output in the I/O settings. A CV output cannot also be chosen as a track's audio output. *From milestone 4: it is called* Hardware CV out *([TOOL-46](../m4/11-cv-tools.md)).*
- **CV-2** Each CV output has a *span*: the voltage the interface produces at digital full scale. Default 10 V *(proposed)*, which matches VCV Rack and the common DC-coupled eurorack interfaces. The UltraLite mk3 line outputs need about 1 V.
- **CV-3** Each CV output has a two-point calibration. Evenflow holds the output at a low and a high test level (defaults 0 V and the lesser of +5 V and 90 % of the span *(proposed)*, so the UltraLite calibrates within its range), the user types the voltage a meter reads for each, and Evenflow derives an offset and gain. Calibration belongs to the computer and interface, not to a Project: it is stored in the user's settings by device and channel name, and a Project refers to CV outputs by name.
- **CV-4** A requested voltage beyond what the calibrated output can produce is clamped, and the output shows that it is clipping.
- **CV-5** CV is written at the audio sample rate, sample-accurately, with no smoothing, filtering or dither added after the device that produces it.
- **CV-6** CV reaches the output at the same moment as audio produced for the same musical time: latency compensation treats CV paths like audio paths. *From milestone 4: what goes to an Outboard leaves early ([LAT-10](../m4/01-inputs-and-monitoring.md)).*
  - *Detail (proposed).* The notes, clocks and modulation of a CV output device are all as late as Main's sound ([LAT-2](01-engine-and-audio-io.md)), but a CV modulation device's level control acts at once, as a track's volume does. When the audio engine stops, nothing still waiting is played: every CV output goes to 0 V at once ([CV-7](#cv-outputs)), and the MIDI notes that are sounding end at once.
- **CV-7** When the audio engine stops or the device is removed, gates go to 0 V at once; pitch and modulation outputs hold their last value until the engine stops, then go to 0 V.

## Pitch and gate device

An Instrument for MIDI Tracks that turns notes into pitch and gate voltages, polyphonically.

- **CV-10** It has N voices, 1 to 16, default 1. Each voice has a pitch output and a gate output; each may also have a velocity output. Each is assigned to a CV output; an unassigned output is simply not sent.
- **CV-11** Pitch is 1 V per octave. A *reference note* produces 0 V; default MIDI note 60, configurable per device. Transpose (±48 semitones) and fine tune (±100 cents) offset the pitch.
  - *Detail (proposed).* The reference note is shown by its name (60 is "C4"), and typed as a name or a number.
- **CV-12** Pitch bend moves the pitch of every voice by up to a configurable range, default ±2 semitones. *From milestone 4: the pitch wheel does it ([CV-34](../m4/01-inputs-and-monitoring.md)).*
- **CV-13** A gate is high (default +5 V, configurable 1–10 V) while its note is held and 0 V otherwise. When a voice moves straight from one note to another, its gate drops for a *retrigger gap* (default 2 ms *(proposed)*, 0 disables) so envelopes retrigger.
- **CV-14** Velocity, when used, maps 1–127 onto 0 V to a configurable maximum, default +5 V *(proposed)*.
- **CV-15** Voice allocation modes:
  - *Rotate* (default): each new note takes the next free voice in turn.
  - *Reuse*: a note goes to the voice that last played the same pitch, if free, so repeated notes land on the same oscillator; otherwise it takes the next free voice, as in *Rotate* *(proposed)*.
  - *Lowest*: each new note takes the lowest-numbered free voice.
- **CV-16** When all voices are busy, a new note steals the voice held longest; the stolen note does not come back *(proposed)*. With one voice, the device is monophonic with last-note priority: releasing a note returns to the most recent still-held note without a gate gap.
- **CV-17** Each voice's pitch, gate and velocity are Modulation Sources, and each voice's pitch is also a Destination, so a Modulator can add vibrato to the voltage (the per-voice model of [ADR 0010](../../adr/0010-modulation-offset-and-range.md)). *(proposed)*, all of what follows:
  - The gate is a unipolar Source: 1 while the gate is high, 0 while it is low, retrigger gap included. The velocity is unipolar too: from 0 for velocity 1 to 1 for velocity 127. The pitch is bipolar: 0 at 0 V, −1 five octaves below and +1 five octaves above it, where it stays beyond. It is the pitch played, with transpose, fine tune and bend but without what modulation adds to it.
  - They are Sources whether or not the voice's output goes to a CV output.
  - The pitch as a Destination is what is added to the pitch played, from −12 to +12 semitones; the voltage moves with it at once, as all CV does (CV-5).
  - Removing a voice, or the device, removes the Amounts from and to it (MOD-12).

## CV modulation output device

- **CV-20** A device on any track that sends a voltage to one CV output. Its *level* parameter, in volts across the output's span, is a Destination like any other, so Modulators, automation and Range mappings drive it.
- **CV-21** It passes the track's audio and notes through unchanged.

## Clock and reset output device

- **CV-30** A device on any track that sends clock pulses to one CV output while the transport runs, aligned so a pulse lands on every beat subdivision, starting on the downbeat when the transport starts.
- **CV-31** Rate: 1, 2, 4, 8, 12, 24 or 48 pulses per quarter note, default 4 *(proposed)*. Pulse width: a percentage of the pulse period (default 50 %) or a fixed time in milliseconds (default 5 ms when chosen). A pulse is +5 V high, 0 V low *(proposed)*; the percentage is 1 to 99 and the time 0.1 to 1000 ms *(proposed)*, and whatever the width, the output is low for at least the last frame before the next pulse.
- **CV-32** An optional reset output sends one pulse (default 10 ms) when the transport starts and when the song position is moved while playing. An optional run output is high while the transport runs. Both are at the clock's levels, and the pulse's width is 0.1 to 1000 ms; a reset pulse that comes while another is high starts one frame late, so that the output falls in between *(proposed)*.
- **CV-33** No pulses are sent while the transport is stopped.

## MIDI clock out

- **SYNC-1** Any MIDI output port can send clock. It sends 24 clock messages per quarter note while playing, Start when playback starts from the beginning, Continue when it resumes elsewhere, Stop on stop, and Song Position before Continue.
  - *Detail (proposed).* No clock is sent while the transport is stopped. Song Position counts sixteenth notes, so when playback resumes between two of them it names the next one: Song Position and the clocks are sent from the first moment, so that the receiver has the tempo, and Continue goes out on that sixteenth. A jump while playing sends Stop, then starts or continues the same way. So does switching a port's Sync on while playing; switching it off sends Stop. Beyond 16 383 sixteenths, the most the message can say, the count starts again from 0. A clock leaves before the notes of the same moment.
- **SYNC-2** Clock messages are timestamped ahead of time, so each tick leaves the port when the matching audio leaves the speakers.
  - *Detail (proposed).* Clock takes the way notes take: each message is placed on the frame of its tick and as late as the plugins make the audio ([LAT-1](01-engine-and-audio-io.md)), and is handed to the driver together with the audio of that frame. What a MIDI interface adds or the audio interface's own latency leaves over is the port's offset (SYNC-3).
- **SYNC-3** Each MIDI input port and each MIDI output port has its own timing offset, −100 ms to +100 ms in 0.1 ms steps (default 0). It applies to everything on that port, clock and notes alike, to line up external gear.
  - *Detail (proposed).* A port with a positive offset sends that much later than the audio. A negative offset on an output sends earlier than the audio, which only works if everything else waits: while the port sends clock or is a track's output, the whole mix is at least that late, as it would be for a plugin with that latency ([LAT-1](01-engine-and-audio-io.md), [LAT-3](01-engine-and-audio-io.md)). What latent plugins add already is used first. A note that comes in cannot be played before it has arrived, so on an input a negative offset moves the clock it sends, not the notes heard live.
- **SYNC-4** Each MIDI port has separate switches for notes (*Track*), clock (*Sync*) and, later, control mapping (*Remote*). New input ports have Track on; everything else starts off *(proposed)*.
- **SYNC-5** Clock out keeps running while Evenflow follows an incoming clock. A port cannot be both the clock source and a clock destination.
  - *Detail (proposed).* Choosing another input as the clock source takes the place of the one before. Sync is refused, with a message, on a port that has it on in the other direction.
- **SYNC-6** Incoming MIDI is placed at the sample it arrived, using the driver's timestamps, never at the start of the block. MIDI played live through an Instrument is delayed by one buffer, so timing jitter becomes a fixed latency.

## MIDI clock in

- **SYNC-10** The user may choose one MIDI input port as the clock source. While following it, Evenflow's tempo is derived from the incoming clock and the tempo control is shown read-only. *From milestone 4: the source may be a CV input ([SYNC-17](../m4/11-cv-tools.md)).*
  - *Detail (proposed).* An input's Sync switch makes it the clock source. Until enough clocks have come to tell the tempo, a quarter of a beat or so, the Project's tempo plays on. The tempo followed is not saved with the Project: it has its own again when the source is turned off.
- **SYNC-11** The derived tempo is smoothed so small timing jitter does not move it, while a real tempo change is followed within about one beat *(proposed)*. Stretched clips follow the smoothed tempo.
  - *Detail (proposed).* A jump of the tempo is followed within two beats, a large one within a few clocks; what jitter leaves unsure, a few hundredths of a BPM, does not move the tempo about. While the clock pauses the last tempo stays.
- **SYNC-12** Start, Stop, Continue and Song Position from the source control Evenflow's transport. Song Position sets the musical position used for launch quantization. *For clips of the Timeline, see [SYNC-15](../m3/01-timeline.md).*
  - *Detail (proposed).* Start and Continue take effect on the next clock, on the sample it comes on, and the transport then keeps in time with the source's clocks, not only at their tempo: off by more than 1 ms, it plays a little faster or slower until it is not. Start while the transport plays stops the clips and begins again. Song Position while the source plays moves the position, and so the launch boundaries, by whole clocks; clips play on.
  - *Detail (proposed).* Play and Stop in Evenflow still work. Played while the source plays, the transport joins it where it is; played while it does not, it keeps in time with the nearest clock from where the transport stands.
- **SYNC-13** If the clock stops arriving for more than one second while playing, Evenflow keeps playing at the last tempo and shows that sync is lost; clock resuming re-locks without restarting.
  - *Detail (proposed).* It re-locks to the nearest clock, since the source does not say how many it left out. The transport bar and the status area show that the clock is lost until then, or until the transport stops.
