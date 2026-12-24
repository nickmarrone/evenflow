# Listening checks

What no test can judge ([TEST-25](10-acceptance.md)): a person listens, on headphones or good monitors, at a level that stays the same. The tests have already measured that hits are on the grid and as they are in the file, and that nothing steps. Listen for what they can't: holes, flams, stutters, metal, a groove that has gone wrong.

For each check, note the date, the version (`git describe --always`) and what you heard. A check passes when nothing in its last column is heard.

## Material

- *Drums*: a dry drum loop with kick, snare and hi-hats.
- *Room*: a drum loop with a loud room or long cymbals.
- *Drummer*: a drummer who played without a click, for a minute or more.
- *Mix*: a full stereo mix of a song.

## Slices

A clip in the mode **Slices**, cut at its transients.

| | Play | Set | Fails if you hear |
|---|---|---|---|
| S1 | Drums | The tempo at half, 0.8, 1.25 and twice the clip's own | Hits that are soft, doubled or cut off at their start; clicks |
| S2 | Drums | The tempo turned slowly from half to double while it plays | Clicks; a pitch that bends |
| S3 | Room | Half the tempo, **Fill** on | A stutter or a pitch in what fills the holes |
| S4 | Room | Half the tempo, **Fill** off | Clicks where a slice ends (the holes are right) |
| S5 | Drums | **Length** from 100 % to 10 % while it plays | Clicks |
| S6 | Drums | **Transpose** at −12, −5, +5 and +12 | Hits out of time |
| S7 | Drums | **Cut at** 1/8 and 1/16, at 1.25 times the tempo | Clicks at the cuts |

## Quantize

| | Play | Set | Fails if you hear |
|---|---|---|---|
| Q1 | Drummer, in Smooth, with the metronome | **Follow the beats** on every bar, then **Quantize** to 1/16 at 100 % | Hits beside the click; hits on the wrong 1/16; a wobble in the cymbals |
| Q2 | The same in Slices | The same | Hits beside the click; holes |
| Q3 | Drummer | **Quantize** at 50 % | A groove that is worse than before |
| Q4 | Mix, in Smooth | **Quantize** to 1/8 at 100 % | Metal, or voices that wobble |

## Takes

| | Play | Set | Fails if you hear |
|---|---|---|---|
| T1 | Three takes of a held note or a voice | Use parts of each, with the joins in the middle of the sound | Clicks; a hole at a join |
| T2 | Three takes of drums | Joins right before hits | Doubled or lost hits |
