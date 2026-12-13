# Calibrated CV on the UltraLite mk3

The hardware check of [TEST-4](../spec/m1/11-acceptance.md#test-layers) and [scenario 10](../spec/m1/11-acceptance.md#scenarios): a pitch output calibrated with a meter is within 5 mV of the requested voltage across its range. A person runs it before milestone 1 closes, and writes the readings [below](#results). It takes about 20 minutes.

The test "A pitch output calibrated with a meter is within 5 mV across its range" (`tests/engine/pitch_gate_output_test.cpp`) does the same against a simulated output whose offset and gain are off, so what is left to find here is what only the hardware can show.

## You need

- The UltraLite mk3, connected, and the PipeWire or JACK session running on it.
- A multimeter that reads DC to 1 mV: a 2 V range for the line outputs alone, or a range above the gain stage's output.
- A cable from a line output with its conductors exposed, for example a TRS to bare wire cable.
- For the second run only: a DC-coupled gain stage, such as a eurorack amplifier or offset module.

Use the same meter, on the same range, for the calibration and for the check. The check then says how well Evenflow corrects the output, and the meter's own error cancels out.

**Unplug speakers, headphones and amplifiers from the output you test.** It carries a steady voltage, which can damage them. Connect the meter between the tip and the sleeve, never the ring.

## Set up

1. Let the interface and the meter warm up for 15 minutes.
2. On the interface, set the trim of the output to its maximum, if it has one, and mute everything else that its own mixer sends there. Change nothing on it from here on.
3. In the system's sound settings, set the interface's output volume to 100 % and leave it. Every output must be a channel of its own in the audio graph: where the sound settings offer the interface a profile, choose *Pro Audio*.
4. Start Evenflow: `pw-jack build/release/app/evenflow_app_artefacts/Release/Evenflow`. The line above the problems area must say that audio is running.
5. Click **Settings...** and choose the *Audio* page. Under *Outputs* choose 3 channels, or one more than you have. Name the new channel `Pitch` and switch on its **CV**.
6. Set its **Span** to `1` V. With a gain stage, set it to the voltage the stage gives when the output is at full scale: 1 V times its gain.
7. Click **Apply**.
8. Connect the port `Evenflow:Pitch` to the line output, in a patchbay such as qpwgraph or with `pw-link`. Nothing else may be connected to that output.

## Calibrate

1. In the row of `Pitch`, click **Calibrate...**. It says which voltage the output is held at: 0 V first.
2. Wait for the meter to settle, type what it reads, with the sign, in volts and to the millivolt, and click **Next**.
3. The output is now held at 0.9 V (90 % of the span, and never more than 5 V). Type what the meter reads and click **Finish**. The row says *Calibrated*; point at that word for the offset and gain, and write both down.
4. If the gain is below 0.95 or above 1.05, the span is wrong: set **Span** to the span times the gain, click **Apply**, and calibrate again. This does not make the voltages more exact, but the output then reaches as far as Evenflow believes it does.

If both readings are 0 V, the output is not connected. If the meter drifts back to 0 V within seconds, the output is not DC-coupled.

## Check the pitch

1. Right-click the Grid and choose **Add MIDI Track**. In the detail area, click **Choose...** under *Instrument* and pick **Pitch and gate device (CV)**.
2. On the card *Voice 1: CV outputs*, click **Pitch** and pick `Pitch`.
3. Leave **Ref note** at 60 and **Fine tune** at 0. Until a note is played, the device sends the voltage of the reference note, moved by **Transpose**: one semitone is 1/12 V, so there is no need to play anything.
4. Set **Transpose** to each value of the table in turn (type it into the box beside the slider), let the meter settle, and write down what it reads. Every reading must be within 5 mV of the requested voltage.
5. Set **Transpose** to 48, which asks for 4 V. Without a gain stage, or with a span below 4 V, the meter must stay near the span, and the problems area must say that a CV output is clipping (CV-4). Set it back to 9.
6. Quit Evenflow without disconnecting the meter: it must fall to the output's own offset (CV-7).
7. Start Evenflow again, connect the port again, and repeat the first two steps of this section. With **Transpose** at 9 the meter must read 0.750 V, within 5 mV, without calibrating: the calibration belongs to the computer (CV-3).

## Results

Copy this section for each run, newest first. Commit it with the version that was tested.

### Not run yet

| | |
|---|---|
| Date, and who ran it | |
| Commit | |
| Output, and the gain stage if any | |
| Meter and range | |
| Span | |
| Calibration: offset and gain | |

| Transpose | Requested | Read | Off by |
|---:|---:|---:|---:|
| −11 | −0.917 V | | |
| −9 | −0.750 V | | |
| −6 | −0.500 V | | |
| −3 | −0.250 V | | |
| −1 | −0.083 V | | |
| 0 | 0.000 V | | |
| 1 | 0.083 V | | |
| 3 | 0.250 V | | |
| 6 | 0.500 V | | |
| 9 | 0.750 V | | |
| 11 | 0.917 V | | |

With a gain stage whose span is 5 V or more, use −48, −36, −24, −12, 0, 12, 24, 36 and 48 instead, for −4 V to 4 V in steps of 1 V.

| Check | Passed |
|---|---|
| Every reading is within 5 mV | |
| Beyond the span the output stays there, and the problems area says it is clipping | |
| After quitting, the output falls to its own offset | |
| The calibration is still there after a restart | |
