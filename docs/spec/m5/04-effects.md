# More effects

Seven more beside those of [milestone 2](../m2/06-effects.md). [What they share](../m2/06-effects.md#what-they-share) holds for these too: every setting but look-ahead is a Destination, neutral is bit for bit, *Mix*, states, presets, a panel with a picture. Their methods come from the public literature.

- **FX-9** The saturator and the distortion run at two, four or eight times the sample rate, chosen by *Quality* (default four). What aliases is at least 80 dB below a 997 Hz tone at 0 dBFS with 12 dB of drive, at the default. The filters for it have latency that is reported ([FX-7](../m2/06-effects.md)), or none in the quality *Live*, which shifts the phase of the highs instead *(proposed)*. Because it sets the latency, *Quality* is not a Destination *(proposed)*.
- **FX-10** The chorus, the phaser and the flanger have an LFO with the waveforms and rates of the filter's ([FLT-5](../m2/06-effects.md)), free or synced, and *Stereo phase*. Synced, it stands where the bar says after every locate.

## Limiter and gate

- **LIM-1** *Ceiling*, −24 to 0 dBFS, default −0.3; *Gain* before it, 0 to +24 dB; *Release*, 1 ms to 1 s, or *Auto* (default). No sample is ever above the ceiling. It has no *Mix*, because what is mixed back in could be above it *(proposed)*.
- **LIM-2** *Between samples* (on by default) looks at four times the rate: what a converter makes of it stays within 0.1 dB of the ceiling *(proposed)*. *Look ahead* is 1, 3 (default) or 5 ms, and is its latency.
- **LIM-3** *Link* 0–100 %, default 100, says how far one side is turned down with the other. The panel shows the level, the ceiling, and what is taken off over the last seconds.
- **GAT-1** *Threshold*, −80 to 0 dBFS, default −40; *Hysteresis*, 0–24 dB, default 4, by which it closes later than it opens; *Range*, how far it turns down, 0 to −inf dB, default −inf.
- **GAT-2** *Attack* 0.02–100 ms, *Hold* 0–1 s and *Release* 1 ms–3 s; *Look ahead* off (default), 1 or 5 ms; and *Turn over*, which lets through only what is below the threshold. It opens with the first sample at the threshold *(proposed)*.
- **GAT-3** It has a sidechain with cuts and *Listen*, as the compressor's ([CMP-6](../m2/06-effects.md)). Whether it is open, letting the sound through, is a gate for CV that can be patched anywhere, one block late *(proposed)*.

## Saturator and distortion

- **SAT-1** *Drive*, −12 to +36 dB, default 0, and *Output*. *Curve*: *Soft* (default), *Tape*, *Tube*, *Hard*, *Fold* or *Sine* *(proposed)*. *Bias* moves the middle for even harmonics; the direct voltage that makes is taken off again.
- **SAT-2** *Colour*: a tilt before the curve that is undone after it, so that lows or highs are driven harder. *Same loudness* (on by default) makes up for the drive.
- **DST-1** A chain of a low cut, two stages with *Gain* and *Curve*, and a tone control of three bands, in this order; *Drive*, 0–60 dB, goes to both stages, and *Tightness* cuts the lows between them, and *Output* and *Mix* come last *(proposed)*.
- **DST-2** *Crush*: a word length of 1 to 16 bits and a sample rate from 200 Hz to the device's, off by default. Its aliasing is what it is for, so FX-9 does not hold for it.
- **DST-3** *Speaker* off (default) or one of three filters that sound like a loudspeaker in a cabinet, made from filters and not from recordings *(proposed)*.

## Chorus, phaser and flanger

- **CHO-1** 1 to 4 voices a side, each delayed by 5 to 40 ms and moved by the LFO at evenly spread phases; *Depth* in ms, *Feedback* −50 to +50 %, *Width* from 0 (mono) to 200 %, and a low cut under which the sound stays dry, default 150 Hz *(proposed)*.
- **PHA-1** 2 to 12 stages in pairs, default 4, around *Frequency*, 50 Hz–10 kHz, moved by up to 4 octaves by the LFO, and up to ±4 by an envelope that follows the input (*Follow Input*; at 90 % within 5 ms, and back within 150 ms *(proposed)*); *Feedback* −95 to +95 %.
- **PHA-2** The notches lie within 1 % of where they belong at every sample rate of [IO-3](../m1/01-engine-and-audio-io.md).
- **FLA-1** A delay of 0.05 to 20 ms, moved by the LFO; *Feedback* −98 to +98 %. In *Through zero* the dry sound is late by half the longest way, 5 ms, which is then its latency; the other goes from *Depth* before it to *Depth* after it, so the two pass each other, and *Delay* does not count *(proposed)*. It is not a Destination *(proposed)*.
- **FLA-2** The delay is read between samples without a loss of more than 1 dB up to 15 kHz at 48 kHz.
