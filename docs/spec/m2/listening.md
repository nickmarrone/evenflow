# Listening checks

What no test can judge ([TEST-9](08-acceptance.md#test-layers)): a person listens, on headphones or good monitors, at a level that stays the same. The tests have already measured levels, times, noise and aliasing, so listen for what they can't: clicks, roughness, metal, pumping that sounds wrong.

For each check, note the date, the version (`git describe --always`) and what you heard. A check passes when nothing in its last column is heard.

## Material

- *Snare*: a dry snare or a rimshot, one hit a bar.
- *Speech*: a dry spoken sentence.
- *Mix*: a full stereo mix of a song, at about −14 LUFS.
- *Drums*: a dry drum loop with a loud kick.
- *Saw*: a held sawtooth chord, or a synthesizer's pad.

## Reverb

On a Return, with **Mix** at 100 %; send the track to it at −6 dB.

| | Play | Set | Fails if you hear |
|---|---|---|---|
| R1 | Snare | As it is when added | Single echoes, a flutter, or a pitch in the tail |
| R2 | Snare | **Decay** 10 s, **Size** at both ends | A metallic ring; a tail that comes and goes in waves |
| R3 | Speech | **Decay** 1 s, **Pre-delay** 0 and 60 ms | A boxy or comb-like colour on the voice |
| R4 | Mix | **Size** dragged slowly from end to end and back | Clicks, zips or tearing (a change of pitch is right) |
| R5 | Saw | **Freeze** on for a minute, then off | Clicks as it goes on or off; a level that grows; beating |
| R6 | Snare | **Width** 0 %, 100 % | Any side left at 0 %; a hole in the middle at 100 % |

## Delay

| | Play | Set | Fails if you hear |
|---|---|---|---|
| D1 | Speech | **Change** on Glide; drag **Left Time** while it repeats | Clicks (the pitch slides, as a tape does) |
| D2 | Speech | **Change** on Fade; drag **Left Time** while it repeats | Clicks, or a slide of the pitch |
| D3 | Drums | Synced to 1/8 dotted; change the Project's tempo while it plays | Clicks; repeats that stay off the beat |
| D4 | Snare | **Feedback** at its highest, both cuts on, for a minute | Harshness that grows; a rumble |

## Compressor

| | Play | Set | Fails if you hear |
|---|---|---|---|
| C1 | Mix | **Ratio** 4:1, gain reduction of about 6 dB, **Release** 50, 200 and 1000 ms | Crackle or distortion in the bass; a gain that jumps |
| C2 | Drums | The same with automatic release | Dullness after each kick that lasts too long |
| C3 | Saw, with Drums as its sidechain | **Ratio** 8:1, **Release** 150 ms | A click at each kick |
| C4 | Drums | **Look Ahead** switched between its choices while it plays | Clicks |

## Filter

| | Play | Set | Fails if you hear |
|---|---|---|---|
| F1 | Saw | Low pass, **Resonance** at its highest, **Frequency** swept slowly by hand | Steps or zips; a whistle that bursts out |
| F2 | Saw | The same, with an LFO at 5 Hz on **Frequency** | Clicks at the ends of the sweep |
| F3 | Drums | **Drive** raised with high **Resonance** | A fizz or notes that aren't in the sound |

## Results

| Date | Version | Who | Checks | What was heard |
|---|---|---|---|---|
| 2026-12-22 | c21933a | The maintainer, on headphones | R1, R3, R4, R6, D1 to D4, C1 to C4 | Pass. |
| 2026-12-22 | c21933a | The maintainer, on headphones | F1 to F3 | Pass, but the resonance was tame, and the LFO's depth went too far as soon as its slider was touched. Both were changed (#350), and sounded better at 7f1df08. |
| 2026-12-22 | c21933a | The maintainer, on headphones | R2, R5 | Fail. R2 was metallic and came in waves at both ends of **Size**; R5 had a rhythm while frozen. |
| 2026-12-22 | cb040ef | The maintainer, on headphones | R1, R2, R3, R5, again with the new tail | Pass: the metal and the waves are gone, and the rest sounds good. |
