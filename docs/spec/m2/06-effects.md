# Built-in effects

Seven effects: utility, EQ, parametric EQ, compressor, filter, delay and reverb. Their algorithms come from the public literature on audio signal processing, and their names are plain words.

## What they share

- **FX-1** They work in stereo at every sample rate of [IO-3](../m1/01-engine-and-audio-io.md), and sound the same at each of them as far as the rate allows. They go wherever an audio effect goes: on Audio Tracks, after an Instrument, on Groups, Returns and Main, and in Layers.
- **FX-2** Every setting is a Destination, except the compressor's *Look Ahead* *(proposed)*, because its latency is fixed for a compiled graph (FX-7). Continuous ones follow modulation sample by sample ([RT-5](../m1/01-engine-and-audio-io.md)), and neither a control that is moved nor modulation makes steps or clicks. Changing a switch or a list is heard without a click. Frequencies, times, ratios and Q move evenly in octaves or decades *(proposed)*.
- **FX-3** A device with neutral settings puts out its input bit for bit. Neutral are: the utility, the EQ with all three gains at 0 dB, the parametric EQ with no band that does anything, the compressor at a ratio of 1:1 without make-up gain, and any effect with *Mix* at 0 %. Where the device has latency, the output is that much late *(proposed)*. Entering or leaving neutral is a 10 ms crossfade *(proposed)*.
- **FX-4** *Mix*, 0–100 %, blends the input with the effect; compressor, filter, delay and reverb have it. The two are in time with each other; where the effect has latency, the dry is delayed by it *(proposed)*. It defaults to 100 %, except that a delay or reverb added anywhere but on a Return starts at 30 % *(proposed)*.
- **FX-5** A device whose input is silent keeps going until what it puts out is below −120 dBFS, and then uses no CPU ([SIG-3](../m1/01-engine-and-audio-io.md)).
- **FX-6** Switching a delay or a reverb off lets it ring out: its input closes and the dry signal goes on *(proposed)*. While it is off, a delay has no more *Feedback* than lets its echoes fall by 60 dB in 6 seconds, so that it always dies away; its setting stays as it is *(proposed)*. The others switch off as [TRK-3](../m1/05-tracks-and-mixer.md) has it.
- **FX-7** Those with latency say so, and it is compensated ([LAT-1](../m1/01-engine-and-audio-io.md)). Only a compressor that looks ahead has any.
- **FX-8** Each has a panel with all its controls and a picture of what it does: curves for the EQs and the filter, the gain reduction of the compressor, the echoes of the delay, the decay of the reverb.

## Utility

- **UTL-1** *Gain*: −inf to +24 dB, default 0 dB.
- **UTL-2** *Width*: 0–200 %, default 100 %: the difference between the sides is scaled by it. At 0 % both sides are their average.
- **UTL-3** *Phase*: a switch for each side that turns it upside down.
- **UTL-4** *Sides*: *stereo* (default), *left to both*, *right to both*, *swapped* or *mono* *(proposed)*. It comes first, then phase, width and gain.

## EQ

- **EQ-1** Three bands, low, mid and high, split at two frequencies: the lower from 50 Hz to 1 kHz, default 250 Hz, the upper from 1 to 12 kHz, default 2.5 kHz *(proposed)*.
- **EQ-2** Each band has a gain from −inf to +6 dB, default 0 dB, and a *kill* switch that silences it within 10 ms and brings it back at its gain *(proposed)*.
- **EQ-3** The slope between bands is 24 or 48 dB per octave, default 24. A killed band is at least 48 dB down two octaves outside its edge with the gentler slope, measured inside the band two octaves in from each edge where that is still inside it *(proposed)*.
- **EQ-4** With equal gains the sum of the bands is flat within 0.1 dB from 20 Hz to 20 kHz.

## Parametric EQ

- **PEQ-1** Eight bands in a row, each with an on/off switch, a type, a frequency from 20 Hz to 20 kHz, a gain from −18 to +18 dB and a Q from 0.1 to 18 *(proposed)*. For shelves, Q is the cookbook shelf's Q, 0.71 giving no overshoot *(proposed)*.
- **PEQ-2** Types: *bell*, *low shelf*, *high shelf*, *low cut* and *high cut* at 12, 24 or 48 dB per octave, and *notch*. Cuts and notches have no gain. A 24 or 48 dB per octave cut is a Butterworth cascade whose last (highest-Q) section is scaled by the band's Q over 0.71, so Q 0.71 is Butterworth *(proposed)*.
- **PEQ-3** A new one has all bands off, spread over the spectrum: a low cut at 30 Hz, a low shelf at 100 Hz, four bells at 250 Hz, 800 Hz, 2.5 kHz and 6 kHz, a high shelf at 10 kHz and a high cut at 18 kHz, the cuts at 24 dB per octave, gains at 0 dB and Q at 0.71 *(proposed)*.
- **PEQ-4** Each band works on *both sides* (default), *left*, *right*, *mid* or *side* *(proposed)*.
- **PEQ-5** *Output*: −18 to +18 dB, default 0 dB.
- **PEQ-6** A band's response stays within 0.5 dB of the ideal analogue curve—the usual analogue bell, shelf, cut and notch prototypes—up to 16 kHz at a sample rate of 48 kHz, so a bell near the top is not squeezed; shelves and 24 dB per octave cuts stay within 0.6 dB, and 48 dB per octave cuts within 0.8 dB. This holds for frequencies up to 16 kHz and Q up to 8 *(proposed)*.
- **PEQ-7** The panel shows each band's curve, their sum, and the spectrum before or after the EQ. Bands are dragged on it: frequency across, gain up, Q with the wheel or a modifier.
- **PEQ-8** *Listen* on a band plays just the part of the sound it works on, while held *(proposed)*: for a bell or a notch, a band pass at its frequency and Q; for a low shelf or a low cut, what lies below its frequency; for a high shelf or a high cut, what lies above it; on the band's sides only. The change fades in and out over about 10 ms *(proposed)*.

## Compressor

- **CMP-1** *Threshold*: −60 to 0 dBFS, default −20 dBFS. *Ratio*: 1:1 to 20:1 and inf:1, default 4:1, shown as "4.0:1" *(proposed)*; a *Ratio inf:1* switch beside it selects inf:1 *(proposed)*. *Knee*: 0 to 24 dB, default 6 dB *(proposed)*.
- **CMP-2** *Attack*: 0.05 to 300 ms, default 10 ms. *Release*: 5 ms to 3 s, default 100 ms, or *Auto*, which gets slower the longer the compressor has been working: from the set time to ten times it after about two seconds of steady compression *(proposed)*. Each is the time in which 90 % of a change of gain is done.
- **CMP-3** *Detect*: *Peak* (default) or *RMS* (a 10 ms one-pole mean square per side *(proposed)*). Both sides are turned down together, by the louder one.
- **CMP-4** *Make-up*: −12 to +24 dB, default 0 dB, or *Auto*, which adds half of what a signal at 0 dBFS would lose *(proposed)*; switching Auto is a 10 ms crossfade *(proposed)*.
- **CMP-5** *Look ahead*: off (default), 1, 5 or 10 ms; it is the compressor's latency, fixed per compiled graph; the reduction is the largest over the look-ahead window, then smoothed *(proposed)*. A switched-off compressor still delays its input by it *(proposed)*.
- **CMP-6** It has a sidechain ([SIDE-1](02-routing.md) to [SIDE-6](02-routing.md)), with a low cut and a high cut on what it listens to, whether that is the source or its own input. *Sidechain mix*, 0–100 %, default 100, blends the source into the compressor's own input; with no source it listens to its input *(proposed)*. The low cut, 20 Hz to 5 kHz, default 100 Hz, and the high cut, 200 Hz to 20 kHz, default 8 kHz, are Butterworth at 12 dB per octave, each off by default and switched with a fade of 10 ms *(proposed)*. Listening ([SIDE-4](02-routing.md)) hears what the detector hears, after the mix and the cuts, delayed by the look-ahead so that it lines up with the output *(proposed)*.
- **CMP-7** The panel shows the input level, the threshold, the gain curve, and how much the sound is turned down at the moment and over the last seconds. The audio thread publishes the input peak and the largest reduction since the last read, and the panel keeps the last seconds of history *(proposed)*.

## Filter

- **FLT-1** *Type*: *low pass* (default), *high pass*, *band pass* or *notch*, at 12 or 24 dB per octave, default 24. A change of type or slope is a crossfade of 10 ms with both filters running *(proposed)*.
- **FLT-2** *Frequency*: 20 Hz to 20 kHz, default 20 kHz, at which a new low pass is open *(proposed)*. At resonance 0 % the response is −3 dB at the frequency for both slopes, with a Butterworth response *(proposed)*. *Resonance*: 0–100 %, default 0. For a low or high pass the Q rises exponentially to 45 at 90 %, a peak of about +28 dB at 24 dB per octave and +33 dB at 12 dB per octave, and from there to 100 % the damping goes on down past nothing, so that at the top the filter sounds by itself, at its frequency and about −3 dBFS. What goes round in the resonance is held softly from −6 dBFS on, the more firmly the higher the resonance, so a loud sound does not peak far above full scale. It sounds by itself only while something plays into it: once its input is silent it dies away as at 90 %. A band pass or notch, which is no louder at its frequency however high the resonance, has a Q of 45 at 100 % and neither *(decided after the listening checks)*. It stays stable however fast either is modulated.
- **FLT-3** *Drive*: 0 to 24 dB, default 0, pushes the signal into a soft saturation ahead of the filter and takes as much off after it. The saturation is `tanh(G·x) / G`, where `G = 10^(drive/20)`; it and the filter run at twice the sample rate whenever drive is above 0 dB, through a polyphase allpass halfband, crossfading over 10 ms between the 1× and 2× paths *(proposed)*. Aliasing is measured with a 0 dBFS tone at 44.1 kHz (1 kHz) and at 48 and 96 kHz (997 Hz), low pass open at 20 kHz, resonance 0, Mix 100 %, drive +12 dB *(proposed)*; every component not a harmonic of the tone is at most −80 dB relative to the fundamental.
- **FLT-4** *Envelope*: follows the input, or a sidechain ([SIDE-1](02-routing.md) to [SIDE-6](02-routing.md)) blended in by a *sidechain mix* of 0–100 %, default 100 *(proposed)*, and moves the frequency by up to ±8 octaves, default 0, its control finer near 0: an octave is half way out; with attack (default 5 ms) and release (default 150 ms) from 0 to 5 s. The follower detects the louder side's peak, max(|L|, |R|), and moves both sides together *(proposed)*. Attack and release are one-pole smoothers whose time is that in which 90 % of a change is done, with 0 instant *(proposed)*. The level is from 0 to 1 linear, full scale being the full amount in octaves *(proposed)*.
- **FLT-5** *LFO*: moves the frequency by up to 8 octaves, default 0, its control finer near 0: an octave is half way; with the waveforms and rates of the LFO Modulator ([LFO-2](../m1/09-modulation.md), [LFO-3](../m1/09-modulation.md)), and a *stereo phase* from 0 to 360° between the sides, default 0. One logarithmic rate from 0.01 Hz to 400 Hz replaces the Modulator's ×10 switch *(proposed)*. The right side reads the waveform at the left side's phase plus the stereo phase, and the right side's cutoff moves with it *(proposed)*. A random waveform's values are seeded per filter, as an LFO's are per Modulator. A change of waveform, sync or cycle crossfades the LFO's output over 10 ms *(proposed)*.
- **FLT-6** The envelope and the LFO add to the frequency, in octaves, after any modulation from outside.

## Delay

- **DLY-1** Each side has a time, linked by default: *synced*, 1 to 16 sixteenths, dotted and triplet values included, default 1/8 dotted; or *free*, 1 ms to 5 s, default 250 ms. One *Sync* switch chooses synced or free for both sides, and each keeps its value while the other is used. A synced time follows the tempo; times longer than 7 s are held at 7 s *(proposed)*. *Offset*, −33 % to +33 %, default 0, moves the right side's time relative to the left's, synced or free *(proposed)*. The note list, shortest first, is 1/16 triplet, 1/16, 1/8 triplet, 1/16 dotted, 1/8, 1/4 triplet, 1/8 dotted, 1/4, 5/16, 1/2 triplet, 1/4 dotted, 7/16, 1/2, 9/16, 5/8, 11/16, 1/2 dotted, 13/16, 7/8, 15/16 and 1/1 *(proposed)*.
- **DLY-2** When a time changes, *Glide* (default) reads the sound already in the delay faster or slower on the way, so its pitch bends; it does 90 % of a change in 100 ms. *Fade* crosses from the old time to the new one within 50 ms *(proposed)*. While *Freeze* is on, time changes are held until it ends *(proposed)*.
- **DLY-3** *Ping-pong*, off by default: the input goes into the left side as mono, and each side feeds the other.
- **DLY-4** *Feedback*: 0 to 110 %, default 40 %. The time once round is exact to the sample for a free time that is a whole number of samples. Above 100 % a soft limit inside the loop keeps it from growing without end; it is linear below −6 dBFS and bends smoothly to a ceiling of 0 dBFS, applied to the feedback return *(proposed)*.
- **DLY-5** A low cut (20 Hz to 5 kHz, default 100 Hz) and a high cut (200 Hz to 20 kHz, default 8 kHz) sit in the feedback, so each echo is filtered once more than the one before; both are 12 dB per octave and off by default *(proposed)*.
- **DLY-6** *Freeze*: what is in the delay goes round without loss or new input until it is switched off. The input closes over 10 ms, feedback is exactly 100 % with the cuts and limit out of the loop, and the time is held at an integer number of samples. Switching a frozen delay off ends Freeze too, so that it rings out and stops *(proposed)*.

## Reverb

- **RVB-1** *Pre-delay*: 0 to 500 ms, default 10 ms. *Size*: 0–100 %, default 50 %; the space runs from half as large at 0 % to twice as large at 100 % *(proposed)*. *Decay*: 0.1 to 60 s, default 2 s: the time in which a sound of 1 kHz falls by 60 dB, within 10 % *(proposed)*. Where a short Decay meets a large Size, the space is made smaller so that the tail still follows Decay *(proposed)*.
- **RVB-2** *Early*: −inf to +6 dB, default 0 dB, the level of the first reflections against the rest. *Density*: 0–100 %, default 80 %.
- **RVB-3** *Damping low* and *Damping high*: how much faster than at 1 kHz the lows and the highs decay, each with a frequency; defaults: lows as fast, highs twice as fast above 5 kHz *(proposed)*. *Damping low*: 0.25 to 4 times, below 20 Hz to 1 kHz, default 200 Hz; *Damping high*: 0.25 to 8 times, above 1 to 20 kHz *(proposed)*.
- **RVB-4** A low cut and a high cut on the input, default 20 Hz and 20 kHz, which is off. The low cut runs from 20 Hz to 5 kHz and the high cut from 200 Hz to 20 kHz, each 12 dB per octave *(proposed)*.
- **RVB-5** *Width*: 0–100 %, default 100 %. A mono input gives a stereo reverb, whose two sides have a correlation of less than 0.2 *(proposed)*.
- **RVB-6** *Freeze*: the tail goes on without decaying or taking in anything new until it is switched off.
- **RVB-7** The tail of an impulse has no echo or ring that stands out: after the first 100 ms, no partial of it decays more than one and a half times as slowly as *Decay* and the damping say *(proposed)*.
- **RVB-9** No partials stand out of the tail however long *Decay* is: at 10 s and at every *Size*, the spectrum of 1.4 s of it is close to that of noise (the mean of its squared energy, in bands of 35 Hz from 200 Hz to 6.4 kHz, is less than 3.5 times the square of the mean, where noise has 2). Frozen, the tail has no rhythm: its level, taken every 10 ms, has a correlation with itself of less than 0.25 at any distance from 60 ms to 3 s *(proposed)*.

## Decided in review

1. **The filter's own envelope and LFO** (FLT-4, FLT-5), when Modulators do the same for any device. *Decided:* keep them, as the outline has them: they are the one place where the sides can move apart, and a filter with both is quick to use.
2. **Oversampling in the filter's drive** (FLT-3). *Decided:* oversample by two whenever drive is above 0, with a filter of no latency; judge by ear and by measuring aliases against a limit of −80 dB at 1 kHz and +12 dB of drive. The halfband is a polyphase IIR made of two allpass chains (Valenzuela & Constantinides, 1983; Regalia, Mitra & Vaidyanathan, 1988), flat to 0.1 dB to 20 kHz at 44.1 kHz and at least 90 dB down from 24 kHz *(proposed)*.
3. **How the reverb sounds** can be bounded by measurements, not settled by them. *Decided:* build two candidates of different structure early and have a person choose between them on drums, voice and synth. *Chosen:* the feedback delay network, over a figure-of-eight loop of allpasses ([ADR 0017](../../adr/0017-reverb-tank-a-feedback-delay-network.md)).
4. **Linear-phase EQ.** Not in the outline. *Decided:* not now; it costs latency and few mixes need it.
