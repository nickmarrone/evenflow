# The Classic Compressor

An effect with seven compressors after well-known ones, each with the controls that belong to it. It stands beside the [compressor](../m2/06-effects.md#compressor), which stays as it is: that one is clean and sets everything, these have character and decide much by themselves.

[What built-in effects share](../m2/06-effects.md#what-they-share) holds for it too: every setting but *Quality* is a Destination, and it has *Mix*, states, presets and a panel with a picture. Its methods come from the manuals and the published literature [below](#where-the-methods-come-from). The user settled its names and what it has on 2027-01-02. Values marked *(proposed)* may still change once they can be heard.

## What all seven share

- **CLC-1** *Character* chooses the compressor, default *Punch*. Only the settings of the chosen one are shown and can be mapped. Their names are plain words; the [manual](../../manual/effects.md) says which unit each one is after.
- **CLC-2** Each character keeps its settings. Those that the new one does not have rest with their mappings, and come back with it. *Mix*, *Circuit*, *Link*, *Quality* and the sidechain belong to all and stay as they are. The change is a crossfade of 10 ms with both running *(proposed)*.
- **CLC-3** What was a knob on the original goes smoothly here, and what was a switch has its steps. Times are shown as times, whichever way the original's knob turned.
- **CLC-4** Levels are set so that the studio's +4 dBu, 0 on its meters, is −18 dBFS *(proposed)*. So each works where it did with a sound that averages about that.
- **CLC-5** *Circuit*: 0–100 %, default 100, is how much of the distortion of valves, transformers, transistors and diodes there is. At 100 % it is as much as in the original, at 0 % none; how it compresses stays the same. Hiss and hum are left out.
- **CLC-6** At their default settings all are within 1 dB of each other in loudness, with pink noise at −18 dBFS *(proposed)*. Nothing makes up for the level once a control is moved, except where the original did.
- **CLC-7** *Link*, on by default: both sides are turned down together, by the louder. Off, each goes by itself.
- **CLC-8** It has a sidechain with cuts and *Listen*, as the compressor has ([CMP-6](../m2/06-effects.md)). The low cut, off by default, keeps the bass from moving everything else. A character that listens to its own output, as most do, listens to the source in its place, turned down as its output is *(proposed)*.
- **CLC-9** For a steady 1 kHz tone, the level that comes out is within 1 dB of the original's published curve where there is one, and otherwise of the rule given below. Its times are within 20 % of those below *(proposed)*.
- **CLC-10** It runs at a multiple of the sample rate set by *Quality*, with the latency that goes with it, as the saturator has ([FX-9](04-effects.md)). What aliases is at least 80 dB below a 997 Hz tone at 0 dBFS at the default *(proposed)*. *Mix* stays in time.
- **CLC-11** No character becomes unstable or puts out a number that is none, whatever is modulated and however fast. Two renders of the same Project are the same: nothing drifts by chance.

## The seven

*Listens to* says where it measures the sound: before it is turned down, or after. One that listens to what it puts out is gentler and follows the music more.

| Character | Turned down by | Listens to | Its settings |
|---|---|---|---|
| *Punch* | A field-effect transistor | its output | Input, Output, Ratio, Attack, Release |
| *Smooth* | Light on a photo resistor | its input | Peak Reduction, Output, Limit, Emphasis |
| *Valve* | Valves that amplify less the harder they are driven | its output | Input, Threshold, Curve, Time, Sides, Output |
| *Bus* | A voltage-controlled amplifier | its output | Threshold, Ratio, Attack, Release, Output |
| *Knock* | A voltage-controlled amplifier | its input | Threshold, Ratio, Output |
| *Bridge* | A bridge of diodes | its output | Threshold, Ratio, Attack, Release, Output; Limit, and its Threshold, Attack and Release |
| *Squash* | A transconductance amplifier | its output | Sensitivity, Output |

- **CLC-12** *Punch*: the threshold is fixed, and *Input* pushes the sound into it. *Ratio*: 4:1 (default), 8:1, 12:1, 20:1 or *All*. The higher the ratio, the higher the threshold, by 7 dB from the lowest to the highest, and the harder the knee. *Attack*: 20 to 800 µs; *Release*: 50 ms to 1.1 s. *All* is as if every ratio were pressed at once: between 12:1 and 20:1, late on the first hit, and with much more distortion.
- **CLC-13** *Smooth*: *Peak Reduction*, 0–100 %, lowers the threshold and so deepens the compression; *Output* makes up for it. It takes about 10 ms to react. It lets go in two stages: half in 60 ms, the rest in 0.5 to 5 s, and the longer the more and the longer it was compressing. The ratio is about 3:1 to 4:1, and higher with *Limit*. *Emphasis*, 0–100 %, default 0, makes it listen more to the highs.
- **CLC-14** *Valve*: there is no fixed ratio; the louder it gets, the more it is turned down, from hardly at all to a limiter. *Curve*, 0–100 %, goes from the softest, which begins lowest, to the hardest. *Time* has six positions:

  | Time | Attack | Release |
  |---|---|---|
  | 1 | 0.2 ms | 0.3 s |
  | 2 | 0.2 ms | 0.8 s |
  | 3 | 0.4 ms | 2 s |
  | 4 | 0.8 ms | 5 s |
  | 5 | 0.4 ms | 2 s after a single peak, 10 s after several |
  | 6 | 0.2 ms | 0.3 s after a single peak, 10 s after several, 25 s after a long loud passage |

  *Sides*: *Left and Right* (default), or *Middle and Sides*, which compresses what both sides have in common and what differs by themselves. *Link* does not apply to that *(proposed)*.
- **CLC-15** *Bus*: for whole mixes. *Ratio*: 2:1, 4:1 (default) or 10:1; a lower ratio lowers the threshold too, so that the loudness stays about the same. *Attack*: 0.1, 0.3, 1, 3, 10 or 30 ms; *Release*: 0.1, 0.3, 0.6 or 1.2 s, or *Auto* (default), which lets go of short peaks in 100 ms and of what lasts in 12 s. It goes by peaks.
- **CLC-16** *Knock*: *Ratio* from 1:1 to inf:1, default 4:1, with a hard knee. It has no times to set: it goes by the average power over 36 ms. So it lets go by 120 dB per second, and reacts the faster the louder the jump: about 16 ms for one of 10 dB, 7 ms for 20 dB and 3 ms for 30 dB. The front of a drum gets through, and the rest is held.
- **CLC-17** *Bridge*: a compressor and a limiter that share one bridge; whichever asks for more decides. The compressor has *Ratio* 1.5:1, 2:1, 3:1 (default), 4:1 or 6:1, which is only reached 5 dB above the threshold; *Attack* *Fast*, 3 ms, or *Slow*, 6 ms, which listens less below 100 Hz; and *Release* 100, 400, 800 or 1500 ms. The limiter, off by default, lets nothing more than 0.1 dB louder above its threshold; *Attack* 2 or 4 ms; *Release* 50, 100, 200 or 800 ms. Both releases also have *Auto 1*, 100 ms after a peak and 2 s after what lasts, and *Auto 2*, 50 ms and 5 s.
- **CLC-18** *Squash*: turned up fully while nothing plays, and turned down by what comes. So quiet sounds come up, and every note has a click at its front before it is caught. It reacts within about 5 ms, the faster the louder the note, and comes up again over about a second. *Sensitivity*, 0–100 %, is how much it turns up. It was made for a guitar, and so its highs are a little dull *(proposed)*.

## The panel

- **CLC-19** The panel has the picture of the regular compressor ([CMP-7](../m2/06-effects.md)) for all seven: level, curve, and how much it is turned down now and over the last seconds. With *Middle and Sides* it shows both.

## Performance and acceptance

- **PERF-29** Each character costs at most 3 % of one core for a stereo track at its default settings *(proposed)*.
- **TEST-34** *Listening checks*, by a person, with a list of what to play through each: drums, a voice, a bass, a guitar and a whole mix, with little and with much compression, *Circuit* at 0 and 100 %, and beside recordings of the originals where there are free ones.

It is built in two parts: what all share, with *Punch*, *Smooth*, *Bus* and *Knock*; then *Valve*, *Bridge* and *Squash*. It comes with presets and a section in the manual.

## Where the methods come from

- *Punch*: times, ratios and the threshold that rises with the ratio from the maker's manual, as quoted by [*All Buttons In*](https://eprints.hud.ac.uk/id/eprint/27391/), Journal on the Art of Record Production, which also describes *All*; the 7 dB from [Sound on Sound](https://www.soundonsound.com/reviews/universal-appeal).
- *Smooth*: the maker's [manual](https://www.adorama.com/col/productManuals/UALA2AD.pdf), which says how the cell behaves; the 10 ms, and a ratio nearer 4:1 than the stated 3:1, from C.-Y. Yu and G. Fazekas, [a model fitted to recordings of the unit](https://arxiv.org/abs/2509.10706), 2025.
- *Valve*: the manual of a [modern rebuild](https://images.static-thomann.de/pics/atg/atgdata/document/manual/unfairchild_670m_manual.pdf), which has the original's six positions, says what its second threshold does, and that it listens to its output. Other lists differ for positions 4 to 6.
- *Bus*: the maker's guides to [one module](https://www.solidstatelogic.com/assets/uploads/downloads/SSL_500_Series_G_Comp_Module_User_Guide.pdf) and [its successor](https://www.solidstatelogic.com/assets/uploads/downloads/The_Bus_User_Guide_1.1.pdf), which gives the two stages of *Auto*. Builders of copies name parts for it that come out much shorter; the maker's figures are used.
- *Knock*: a [modern model's guide](https://assets.wavescdn.com/pdf/plugins/dbx-160.pdf) for the hard knee, the average power, and that it listens to its input. The 36 ms are calculated from the 120 dB per second that its data sheet is [quoted with](https://www.vintagedigital.com.au/dbx-160-compressor-limiter/). They also give the 3 ms for a jump of 30 dB that it is quoted with, which speaks for them.
- *Bridge*: the maker's [manual](https://www.ams-neve.com/wp-content/uploads/2022/01/33609N1.0usermanual.pdf) and an older [technical handbook](https://www.barryrudolph.com/recall/manuals/neve33609.pdf), which has the circuit. The older one has 5:1 where the newer has 6:1, and other times for *Auto*; the newer is used.
- *Squash*: a [simulation of the circuit](https://cushychicken.github.io/ltspice-mxr-dyna-comp-compressor). Its times are quoted differently everywhere, as they depend on the level.
- Curves, detectors and two-stage releases: D. Giannoulis, M. Massberg and J. Reiss, [*Digital dynamic range compressor design: a tutorial and analysis*](https://www.aes.org/e-lib/browse.cfm?elib=16354), JAES 60(6), 2012.

Not settled by a source yet, and to be worked out from the circuits before each is built: the exact curves of *Punch* and *Valve*, how much each distorts at which level, how late *All* is, and how far *Squash* turns up. Where nothing is found, the rule is set by ear with the user, and said so here.
