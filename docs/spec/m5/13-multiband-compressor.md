# The Multiband Compressor

An effect that splits the sound into bands, compresses each by itself, and puts them together again. It turns down what is loud and can raise what is quiet. It stands beside the [compressor](../m2/06-effects.md#compressor), which stays as it is and whose curve, detector and times it shares.

[What built-in effects share](../m2/06-effects.md#what-they-share) holds for it too, except where a rule here says otherwise: every setting is a Destination, and it has states, presets and a panel with a picture. Its methods come from the published literature [below](#where-the-methods-come-from). The user settled what it has on 2027-01-02. Values marked *(proposed)* may still change once they can be heard.

## Bands

- **MBC-1** *Bands*: 2, 3 (default) or 4. They are *Low* and *High*; *Low*, *Mid* and *High*; or *Low*, *Low Mid*, *High Mid* and *High*. Only the settings of bands that are there are shown and can be mapped. A band that goes keeps its settings and its mappings, which rest, and comes back with them; *Mid* and *Low Mid* are the same one *(proposed)*. The change is a crossfade of 10 ms *(proposed)*.
- **MBC-2** *Low Crossover*, default 120 Hz, is there always; *High Crossover*, default 3 kHz, with 3 or 4 bands; *Mid Crossover*, default 800 Hz, with 4 *(proposed)*. Each goes from 20 Hz to 20 kHz. They stay at least half an octave apart: one that is moved or modulated against its neighbour stops there, and where modulation would have them cross, the higher one gives way *(proposed)*.
- **MBC-3** All crossovers fall by 24 dB per octave, and there is no latency. While nothing is turned up or down, the bands add up to the level of the input within 0.1 dB, from 20 Hz to 20 kHz and for all crossovers that MBC-2 allows. What does change is the phase: with the defaults, the lows around 80 Hz come about 5 ms later than the highs.
- **MBC-4** So [FX-3](../m2/06-effects.md) does not hold for it: with nothing turned up or down it still shifts the phase. Switched off, it puts out its input bit for bit, as all do.

## What each band does

- **MBC-5** *Threshold*, −60 to 0 dBFS, default −24, and *Ratio*, 1:1 to 20:1 or inf:1, default 2:1: above the threshold the band is turned down *(proposed)*.
- **MBC-6** *Raise Below*, −80 to 0 dBFS, default −48, and *Raise Ratio*, 1:1 (default, which raises nothing) to 1:20: below it the band is turned up, by *Most*, 0 to 36 dB, default 12, at the most. Between the two nothing happens. *Raise Below* never lies above *Threshold*: it gives way *(proposed)*.
- **MBC-7** What is nearly silent is not raised: from −70 dBFS down the raising falls away, and is gone at −90 dBFS. So noise between songs stays where it was, and the Device can still fall asleep ([FX-5](../m2/06-effects.md)) *(proposed)*.
- **MBC-8** *Attack*, 0.05 to 300 ms, and *Release*, 5 ms to 3 s, mean what they mean in the compressor ([CMP-2](../m2/06-effects.md)). By default the lower a band, the slower it is: 30 and 200 ms for *Low*, 10 and 100 ms for the middle ones, 3 and 60 ms for *High* *(proposed)*.
- **MBC-9** *Gain*, −24 to +24 dB, default 0, is the band's level afterwards. *On*, by default, says whether the band is worked on at all: off, it passes as it is.
- **MBC-10** *Solo* plays the band alone, or several together, for setting it up. Like *Listen* ([SIDE-4](../m2/02-routing.md)) it is not saved, not an undo step and not a Destination *(proposed)*. It goes off when the panel closes, so that no band is missing unnoticed *(proposed)*.

## All bands together

- **MBC-11** *Amount*, 0–100 %, default 100, scales in dB all that turns the bands up or down: what is taken off, what is raised, and each *Gain*. At 0 % only the phase is shifted.
- **MBC-12** It has no *Mix*, unlike [FX-4](../m2/06-effects.md): as the bands shift the phase, some frequencies would cancel out against the dry sound. *Amount* does in its place what *Mix* is used for.
- **MBC-13** *Time*, 10 to 1000 %, default 100, multiplies every attack and release *(proposed)*. None goes beyond the limits of MBC-8.
- **MBC-14** *Knee*, 0 to 24 dB, default 6, and *Detect*, *Peak* (default) or *RMS*, are for all bands. In each band both sides are turned together, by the louder one. *Output*, −24 to +24 dB, default 0, comes last, and *Amount* does not touch it *(proposed)*.

## Sidechain

- **MBC-15** It has one sidechain ([SIDE-1](../m2/02-routing.md) to SIDE-6), split into the same bands. In each band *Listen to* says what moves it: *Sidechain* (default) or *Input*. So a kick can duck the bass alone, while the other bands go by themselves. With no source all go by the input.

## The panel

- **MBC-16** The picture shows the bands side by side over the frequencies, each with its level, its two thresholds, and how much it is turned down or up at the moment. Crossovers and thresholds are dragged in it. Each can also be set without the mouse, as a control.
- **MBC-17** Below the picture are the settings of one band, the one that was clicked last, and beside them those for all. Each band's *On* and *Solo* are always in view. Which band is chosen belongs to the window and not to the Project *(proposed)*.

## Performance and acceptance

- **PERF-28** With four bands that all turn down and raise, and a sidechain, it costs at most 1.5 % of one core for a stereo track *(proposed)*.
- **TEST-33** *Listening checks*, by a person, with a list: a whole mix, a bass with a kick as its source, drums with everything raised, and a voice; each with *Amount* at 0, 50 and 100 %, beside the input.

It comes with presets and a section in the manual that says what the phase does, and when the regular compressor is the better choice.

## Left out

- Crossovers that leave the phase alone. They need latency and smear the start of drums; they may come later as a choice.
- An automatic *Release* and make-up gain, which the regular compressor has: *Time*, *Gain* and *Output* do here *(proposed)*.
- *Look ahead*, as the effect is to have no latency.

## Where the methods come from

- Crossovers whose bands add up in level: S. Linkwitz, *Active crossover networks for noncoincident drivers*, JAES 24(1), 1976.
- More than two bands, each corrected for the crossovers that it does not pass: J. D'Appolito, [*Active realization of multiway all-pass crossover systems*](https://www.aes.org/e-lib/browse.cfm?elib=5213), JAES 35(4), 1987.
- Curve, knee and detector: D. Giannoulis, M. Massberg and J. Reiss, [*Digital dynamic range compressor design: a tutorial and analysis*](https://www.aes.org/e-lib/browse.cfm?elib=16354), JAES 60(6), 2012, as the regular compressor.

Calculated before this was written: with the correction 2, 3 and 4 bands add up to exactly the input's level, also with crossovers only half an octave or less apart. Without it up to 20 dB are missing in the worst case. Half of it mixed with the dry sound cancels some frequencies altogether.
