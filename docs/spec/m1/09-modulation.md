# Modulation and the LFO

The model is set by [ADR 0010](../../adr/0010-modulation-offset-and-range.md); this file says how it behaves. Milestone 1 has one Modulator, the LFO; the others come in milestone 2.

## Values

- **MOD-1** A Destination's value is its Base Value plus the sum of its Offset Amounts, clamped to its range. The Base Value comes from its Range mapping if it has one, otherwise from its control. (Automation joins in milestone 3, between the Range mapping and the control.)
- **MOD-2** An Offset Amount is a signed fraction of the Destination's full range, −100 % to +100 %, applied to the Source's output, which runs from −1 to +1 for bipolar Sources and 0 to 1 for unipolar ones.
- **MOD-3** A Range mapping has a minimum and a maximum in the Destination's own units; the Source's lowest output gives the minimum and its highest the maximum. The minimum may be above the maximum to invert. In between, the value moves along the Destination's own travel: a volume's along its fader's *(proposed)*.
- **MOD-4** Each Amount has a curve that bends the Source's output before scaling: −100 % to +100 %, default 0 (straight). Nothing, the highest and the lowest stay where they are. Above 0 the output is further on its way in between: half of it becomes 50 % plus 0.4 times the curve, so 90 % at +100 %. Below 0 it lags, and undoes exactly what the same curve above 0 does. Both sides of a bipolar output bend alike; a unipolar Amount and a Range mapping bend the whole way from the lowest output to the highest *(proposed)*.
- **MOD-5** A Destination has at most one Range mapping. While it has one, its own control is shown as driven and cannot be moved; it keeps its value, which counts again once the Range mapping is gone *(proposed)*.
- **MOD-6** A parameter shows distinct marks for *modulated* (Offsets present) and *driven* (Range mapping), and shows its current value moving.
- **MOD-7** Every Amount is itself a Destination (its strength), so a Source can modulate another Source's Amount. Only an Offset has a strength: what modulates the strength of a Range mapping stays with it and does nothing until that is an Offset again *(proposed)*.
- **MOD-8** A Destination with discrete values (a switch, a list) moves in steps: the modulated value is rounded to the nearest step.
- **MOD-9** There is no limit to the number of Amounts on a Source or a Destination.
- **MOD-16** Each Amount has a *unipolar* switch, off by default. When on, a bipolar Source's −1…+1 is mapped to 0…1 before scaling, so the Destination moves in one direction only. A Range mapping already goes from its minimum to its maximum, so the switch does nothing there; the Amount keeps it for when it is an Offset again *(proposed)*.

## Making mappings

- **MOD-10** To map, the user picks a Source and then clicks a parameter, a plugin's parameter in the generic panel ([PLG-20](06-plugins.md)) or the one touched in its editor ([PLG-21](06-plugins.md)), a CV output device's level, the pitch of a voice of the pitch and gate device ([CV-17](07-cv-and-sync.md)), or the strength of another mapping in the modulation panel (MOD-7). A new mapping from a Macro is a Range mapping; from any other Source, an Offset. Either can be switched afterwards. An Offset that becomes a Range mapping covers what it covered around the control's value, so the sound does not jump; a Range mapping that becomes an Offset moves the Destination as far as before, around the control's value *(proposed)*.
- **MOD-11** A Source on one track may drive Destinations on any track; a Source on the Project may drive anything. Duplicating a track copies the Amounts that reach its Destinations: where the Source is the track's own Modulator, or a voice of its pitch and gate device, the copy's takes its place, otherwise the Source stays the same. The Amounts on the copied Amounts are copied with them (MOD-7). What the track's own Sources do to other tracks is not copied, so the other tracks stay as they were *(proposed)*.
- **MOD-12** Removing a Source removes its Amounts; removing a Destination removes the Amounts that reach it. An Amount is a Destination too, so removing one removes the Amounts on it (MOD-7). Both are undoable. While playing, an Amount that comes or goes fades in or out over a few milliseconds rather than making the value jump *(proposed)*.

## Timing

- **MOD-13** Modulation is computed at audio rate. Internal Destinations follow it sample by sample; plugins receive it as fast as their format allows ([PLG-23](06-plugins.md)); CV outputs carry it sample by sample.
- **MOD-14** A Modulator whose output depends only on time (LFO, step sequencer) is evaluated at the latency-compensated time of each Destination, so the result lines up with the audio there. Sources derived from audio on another track are not compensated in milestone 1.
  - *Detail (proposed).* A plugin's parameter is as late as the plugins running ahead of it in its chain report together; a track's volume is as late as every track's sound is ([LAT-1](01-engine-and-audio-io.md)); the strength of an Amount is as late as what that Amount moves. CV outputs are not compensated yet, so a CV output device's level is not late. Only the modulation waits: a control still acts at once. When a Destination's lateness changes, its modulation fades from the old to the new time within a few milliseconds.
- **MOD-15** A loop of Sources modulating each other is resolved with a one-block delay at the point where the loop closes: the Amount there goes by the strength it had at the end of the block before, which it reaches in a straight line over the block *(proposed)*.

## LFO

- **LFO-1** An LFO is a Modulator on a Track or on the Project (Stacks come in milestone 2). It is bipolar.
- **LFO-2** Waveforms: sine, triangle, ramp up, ramp down, square, and random (a new random value each cycle). A sine and a triangle start at the centre on the way up, the ramps at one end, and a square high. A random LFO puts out the same values each time the Project is played from the start, and no other LFO's *(proposed)*.
- **LFO-3** *Rate*: free from 0.01 Hz to 40 Hz, with a ×10 range up to 400 Hz; or synced, from 1/64 note to 8 bars, including dotted and triplet values. Default 1 bar synced *(proposed)*.
- **LFO-4** *Shape*: −100 % to +100 %, skewing the waveform; not available for random. *Steps*: off or 2–24 levels, quantizing the output; not available for random and square. Above 0 % Shape makes what the cycle starts with take longer, below 0 % shorter: the way up of a sine or a triangle and the high part of a square take 50 % plus half of Shape of the cycle, so at ±100 % a triangle is a ramp and a square stays at one end; a ramp gets to its middle at 50 % plus 0.4 times Shape, with its ends where they were. Steps divide the output's range into as many equal parts, with levels evenly spaced from the lowest to the highest. A waveform without one of these keeps its setting for when the waveform changes again. A change of waveform, Shape or Steps is heard without a click *(proposed)*.
- **LFO-5** *Jitter*: 0–100 %, adds randomness to the output. *Smooth*: 0–100 %, slews sudden changes, including square edges and random steps.
- **LFO-6** *Level*: 0–100 %, default 100 %, scales the output for every Amount at once. *Bias*: −100 % to +100 %, default 0, shifts the output's centre.
- **LFO-7** *Phase*: 0–360°, the cycle's starting point. A synced LFO takes its phase from the transport position, so it stays locked across stop and start and follows MIDI clock.
- **LFO-8** *Retrigger*: a control that restarts a free-running LFO at its Phase; free LFOs also restart when the transport starts *(proposed)*. Restarting on notes comes with per-voice modulation in milestone 2.
- **LFO-9** *Hold*: freezes the output while held; releasing continues from the held value.
