# The oscillator tuner

Calibration makes an output give the voltage that is asked for ([CV-3](../m1/07-cv-and-sync.md)). It does not know the oscillator: few follow 1 V per octave exactly, and the error grows towards the ends. The tuner plays the oscillator, listens to it, and makes a *pitch table* that puts right the whole chain of output, cable and oscillator, for each voice.

## Tuning a voice

- **TUN-1** *Tune voices...*, on the pitch and gate device, opens the tuner for its voices. The user chooses which voices, and the hardware input on which the oscillator is heard, any one of them. The input need not be DC-coupled.
- **TUN-2** First it shows how far the oscillator is from the reference note ([CV-11](../m1/07-cv-and-sync.md)) while its voice is held at 0 V: note name, frequency and cents, at least five times a second. The user turns the oscillator's own knob until it is right, within 20 cents *(proposed)*, and goes on.
- **TUN-3** Then it measures by itself. It plays every third semitone, or each if the user likes, from a lowest to a highest note the user sets, by default what the output's span can reach and at most C1 to C7. For each it opens the gate, waits until the pitch is steady, listens, and corrects the voltage until the note is within 0.5 cents or it has tried four times *(proposed)*.
- **TUN-4** It hears any steady sound with a pitch from 16 Hz to 8 kHz, whatever its waveform, at −40 dBFS or louder, and tells its pitch within 0.2 cents once it had 20 periods and at least 100 ms *(proposed)*. The sound should not be modulated; vibrato is told as *not steady*.
- **TUN-5** Three octaves with a point at every third semitone take less than 15 s a voice *(proposed)*. The progress shows, for each note, how far off it was and is.
- **TUN-6** Several voices are tuned one after another without a further click. The gates of the others are at 0 V meanwhile, so that they can all be heard on one input through one mixer. Where a voice has no gate output the user is asked to mute the others.
- **TUN-7** At the end it plays through notes between the points and says the largest error left. *Keep* stores the table; *Cancel*, or Esc at any time, leaves everything as it was.

## The pitch table

- **TUN-8** A pitch table holds, for a number of notes, how much voltage has to be added. Between two notes it goes in a straight line, and beyond the first and the last their correction holds. It is applied to the pitch a voice asks for last of all, after transpose, bend and modulation and before the output's calibration, sample by sample, so a glide or vibrato is in tune all the way.
- **TUN-9** With a simulated oscillator whose scale is off by up to 5 % and bends by up to 30 cents over five octaves, every semitone in the range is within 2 cents after tuning, and every measured one within 1 *(proposed)*. A real one drifts with its temperature, which no table can know.
- **TUN-10** A table has a name, such as that of the oscillator, and is kept in the user's settings by the CV output it was made for, since it belongs to the gear and not to the song ([PRJ-5](../m1/08-project.md)). Each voice of the device names the table it uses, or none. A Project on a computer without that table plays at 1 V per octave and says so ([Q12](open-points.md#q12)).
- **TUN-11** *Check* plays three notes of each voice in about 2 s. If all are off by the same amount, as after a change of temperature, it offers to move the table by that; if not, to tune again.

## When it does not work

- **TUN-12** Each of these is said in words at the note where it happens, and the user can try again, skip the note or stop: nothing is heard; the pitch is not steady; the pitch does not move with the voltage, or moves the wrong way; it is more than an octave off; the voltage it needs is beyond the span ([CV-4](../m1/07-cv-and-sync.md)). A table with fewer than two notes is not kept.
- **TUN-13** While a voice is tuned, the device plays no notes, and the rest of the Project may play on. Nothing of it is recorded, exported or an undo step but the choice of a table for a voice. If the device goes away the tuner stops, the voltages go as [CV-7](../m1/07-cv-and-sync.md) says, and nothing is kept.
- **CV-35** The voltages of the tuner are sent as they are asked for, with the calibration of the output applied. An output that was never calibrated can be tuned too: the table then has both errors in it, and calibrating it later makes the table wrong, which the tuner says before it starts and the calibration before it is stored.
