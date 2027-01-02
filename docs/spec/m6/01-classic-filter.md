# The Classic Filter

An effect with ten filters after well-known analogue circuits, each with the settings that belong to it. It stands beside the [filter](../m2/06-effects.md#filter), which stays as it is: one is clean and does everything, the other has character.

[What built-in effects share](../m2/06-effects.md#what-they-share) holds for it too: every setting but *Quality* is a Destination, it has *Mix*, states and presets, and its panel shows its curve. Its methods come from the published literature [below](#where-the-methods-come-from). Values marked *(proposed)* may still change once they can be heard.

## What all ten share

- **CLF-1** *Character* chooses the filter, default *Ladder*. Only the settings of the chosen one are shown and can be mapped. Their names are plain words; the [manual](../../manual/effects.md) says which instrument each one is after.
- **CLF-2** *Frequency* and *Resonance*, where the new character has them, stay as they are when the character changes. A setting that the new one does not have keeps its value and its mappings, which rest, and comes back with a character that has it. The change is a crossfade of 10 ms with both running *(proposed)*.
- **CLF-3** *Frequency*: 20 Hz to 20 kHz, default 20 kHz. *Resonance*: 0–100 %, default 0. *Drive*: −12 to +36 dB, default 0, pushes the sound into the circuit's own saturation and is taken off again after it *(proposed)*.
- **CLF-4** A character that *sings* begins to sound by itself at 90 % resonance, as the filter does ([FLT-2](../m2/06-effects.md)): only while something plays into it, and dying away once that is silent. From 50 Hz to 10 kHz it is within 1 % of *Frequency* *(proposed)*.
- **CLF-5** *Bass Compensation*: 0–100 %, default 0, for the characters that lose bass as resonance rises. At 0 % they lose it as the originals do. At 100 % the level far below the frequency stays within 1 dB of that at resonance 0. The originals had no such control.
- **CLF-6** The characters are matched in loudness by a fixed gain for each: with pink noise at −18 dBFS, *Frequency* at 1 kHz, resonance and drive at 0, all low passes that have a *Frequency* are within 1 dB of each other *(proposed)*. Nothing makes up for a resonance that is turned up but *Bass Compensation*.
- **CLF-7** With a sound too quiet to saturate, the response is within 1 dB of the published circuit's, from 20 Hz to 16 kHz, for frequencies up to 10 kHz *(proposed)*.
- **CLF-8** It runs at a multiple of the sample rate set by *Quality*, and has the latency that goes with it, as the saturator has ([FX-9](../m5/04-effects.md)). What aliases is at least 80 dB below a 997 Hz tone at 0 dBFS with 12 dB of drive at the default, and 60 dB for *Howl*, *Raw* and *Grit* *(proposed)*.
- **CLF-9** No character becomes unstable or puts out a number that is none, whatever is modulated and however fast. The two sides are independent. Two renders of the same Project are the same: nothing drifts or hums by chance.
- **CLF-10** It has no envelope or LFO of its own: Modulators do that for any Device.

## The ten

Slopes are in dB per octave.

| Character | Passes | Sings | Loses bass with resonance | Its settings |
|---|---|---|---|---|
| *Ladder* | low, 24 | yes | yes, up to 14 dB | Frequency, Resonance, Drive, Bass Compensation |
| *Twin* | high, 6, then low, 12 | both, each by itself | no | Low Cut, Low Cut Resonance, Frequency, Resonance, Drive |
| *Sweep* | low, notch or high, 12; or band | no | no | Frequency, Resonance, Shape, Band Pass, Drive |
| *Smooth Ladder* | low, 24 | yes | no: the original made up for it | Frequency, Resonance, Drive |
| *Four Stage* | low, 24 | yes | yes, up to 14 dB | Frequency, Resonance, Drive, Bass Compensation |
| *Low Pass Gate* | low, 6 or 12, and level | no | no | Open, Decay, Mode, Drive |
| *Diode Ladder* | low, 24, with a soft corner | no | yes, more than *Ladder* | Frequency, Resonance, Drive, Bass Compensation |
| *Howl* | low, band or high, 12 | yes | no | Type, Frequency, Resonance, Drive |
| *Raw* | low, 12, or band, 6 | yes | no | Type, Frequency, Resonance, Drive |
| *Grit* | low, band or high, 12 | no | no | Type, Frequency, Resonance, Drive |

- **CLF-11** *Ladder*: four equal low passes in a row with the last fed back to the first. Each stage saturates, so a loud sound rounds off and its resonance gives way.
- **CLF-12** *Twin*: a high pass and a low pass in a row, each with positive feedback that is clipped by diodes. *Low Cut* is 20 Hz by default, with a resonance of its own. What limits is the feedback, not the sound: with drive the resonance breaks up and screams before the rest distorts.
- **CLF-13** *Sweep*: one circuit gives low, band and high at once. *Shape* goes from −100 % (low pass) over 0 (notch) to +100 % (high pass) without a step, default −100 %; *Band Pass* takes the band instead. At 100 % resonance its Q is 15 *(proposed)*.
- **CLF-14** *Smooth Ladder*: as *Ladder*, with the gain made up inside the loop and stages that saturate later. It is the cleanest of those with 24 dB.
- **CLF-15** *Four Stage*: four stages of transconductance amplifiers, each of which saturates by itself at its own input. A loud sound lowers the frequency a little, as its stages can follow it only so fast.
- **CLF-16** *Low Pass Gate*: *Open*, 0–100 %, default 100 %, moves a light-dependent resistor. At 0 % nothing is heard. *Mode*: *Both* (default), where level and highs go together; *Low Pass*; or *Level*. It opens in about 10 ms. *Decay*, 20 ms to 5 s, default 250 ms, is how long it takes to close by 90 %: fast at first and slower the further it is closed. So a gate of 10 ms mapped to *Open* gives a plucked sound *(proposed)*.
- **CLF-17** *Diode Ladder*: four poles that are not apart but load each other, the lowest with half the capacitor. Its corner is soft, so it is often taken for 18 dB. Its resonance squelches and does not sing at 100 %. The peak lies below *Frequency*, where the original has it.
- **CLF-18** *Howl*: two poles with diodes as the controlled resistors, which are in the path of the sound: how loud it is moves the frequency. Its resonance is wild, and locks on to what plays.
- **CLF-19** *Raw*: two amplifiers that are too slow for the job take the place of the capacitors. How fast they can move is a limit of its own, so loud highs turn into triangles, and the resonance clips hard at full level.
- **CLF-20** *Grit*: a state-variable filter with logic chips as amplifiers. It distorts unevenly and gradually, long before it clips, at any drive.

## Performance and acceptance

- **PERF-27** Each character costs at most 3 % of one core for a stereo track at its default settings *(proposed)*.
- **TEST-32** *Listening checks*, by a person, with a list of what to play through each character: a saw bass, drums, a chord, and a slow sweep at high resonance, beside recordings of the originals where there are free ones.

It is built in two parts: the first six characters of the table with all that they share, then the other four.

## Open points

1. **The names** *Twin*, *Sweep*, *Smooth Ladder*, *Four Stage*, *Howl*, *Raw* and *Grit*. They say what one sees or hears, and none is another maker's. *Recommended:* as they are.
2. **Resonance for the *Low Pass Gate*.** Some later versions of the circuit have it; the first did not. *Recommended:* leave it out.
3. **The milestone.** This file puts the effect in [milestone 6](../roadmap.md), before 1.0. *Recommended:* there, as it touches nothing else.

## Where the methods come from

- *Ladder* and its bass, *Twin*, and the leaky poles of *Diode Ladder*: W. Pirkle, *Designing Software Synthesizer Plugins in C++*, 2nd ed., chapter 12; V. Zavalishin, *The Art of VA Filter Design*. The former says that the filter after which *Smooth Ladder* is made compensates its gain.
- *Ladder*, its saturation: A. Huovilainen, *Non-linear digital implementation of the Moog ladder filter*, DAFx 2004.
- *Diode Ladder*: T. Stinchcombe, [*Diode ladder filters*](https://www.timstinchcombe.co.uk/index.php?pge=diode), which settles that it has four poles.
- *Low Pass Gate*: J. Parker and S. D'Angelo, [*A digital model of the Buchla lowpass-gate*](https://dafx.de/paper-archive/details/uqLQLFI9j52bBmv10UKKMg), DAFx 2013.
- *Grit*: [*A virtual analog model of the EDP Wasp VCF*](https://dafx2020.mdw.ac.at/proceedings/papers/DAFx20in22_paper_34.pdf), DAFx 2022.
- *Howl*: N. Steiner's article in *Electronic Design* 25, 1974.

Not settled by a source yet, and to be worked out from the circuits before each is built: the highest resonance of *Sweep*, *Raw* and *Grit*, the band and high slopes of *Howl*, and where *Raw* becomes too slow. No published model of *Raw* was found.
