# The Timeline with a modular

The hardware check of milestone 3 ([#514](https://github.com/nickmarrone/evenflow/issues/514)): clock, gates and voltages that follow the Timeline, on a eurorack system. A person runs it, in one evening with [the one of milestone 4](recording-a-modular.md) if they like, and writes down [below](#results) how it went. It takes about 30 minutes.

The tests measure the same through a loopback: scenarios [33, 37, 38 and 40](../spec/m3/10-acceptance.md#scenarios). What is left to find here is what only a modular shows.

## You need

- The interface set up with four CV outputs, as [the manual](../manual/cv-and-sync.md) has it: a pitch that is calibrated, a gate, a clock, and one for modulation. The calibration is the check in [ultralite-mk3.md](ultralite-mk3.md).
- An oscillator with an envelope and a VCA, a sequencer or clock divider with a clock and a reset input, and a filter with a CV input.
- Speakers for the modular, not on the outputs that carry CV.

## Set up

1. On a MIDI Track add **Pitch and gate device (CV)**, with the pitch and the gate to the voice.
2. On another add **Clock**, with the clock and the reset to the sequencer.
3. On a third add **CV level**, with its output to the filter.
4. On an Audio Track have a drum loop, so that you hear both against each other.

## Check

| | Do this | It passes if |
| --- | --- | --- |
| 1 | Put a melody of eight bars and the drum loop on the Timeline, and play | The voice plays in time with the drums, and the sequencer steps with them |
| 2 | Loop four of the bars for two minutes | At each return the sequencer starts from its first step, no note hangs, and nothing drifts |
| 3 | Click the ruler at other bars while it plays | The sequencer is back in step from there |
| 4 | Ramp the tempo from 140 to 90 BPM over the eight bars | Drums, voice and sequencer slow down together |
| 5 | Open the lane of the CV level: draw a slow ramp, then steps | The filter opens smoothly, then jumps on the beat, without clicks from the ramp |
| 6 | Take the level over by hand, then click **Release** | The filter follows the hand, and goes back to the lane without a jump |
| 7 | Launch another melody in the Grid, then press **Back** | The voice changes on the bar both times, and no note hangs |
| 8 | Press **Record**, play with clips, the filter and a Scene for a minute, stop, then **All back to Timeline** and play | The voice and the filter do again what you did |
| 9 | Export the Timeline while the modular is connected | The clock and gates are still, the pitch holds, and the window names the tracks that play only hardware |
| 10 | Play a song of your own with the modular on the Timeline | You would use it |

## Results

Copy this section for each run, newest first. Commit it with the version that was tested.

### Not run yet

| | |
| --- | --- |
| Date, and who ran it | |
| Commit | |
| Interface and modules | |
| Passed | |
| What was wrong | |
