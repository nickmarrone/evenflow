# A tempo ramp plays in steps of a 1/64 note

A change of tempo on the Timeline can go to the next one in a ramp. A ramp plays as steps of a 1/64 note (5 040 ticks), counted from its start. Each step has one tempo: the one the ramp has where the step begins, rounded to 0.01 BPM. So a Timeline with ramps is only a longer list of plain changes, and everything that is exact for one tempo stays exact.

The time base needs this. A position is a whole tick and an exact fraction ([ADR 0006](0006-integer-tick-time-base.md)), and the fraction works because a tempo is a whole number of hundredths. With steps the position after any number of samples is the same live, in an export, at every buffer size and on every machine.

A step is 31 ms at 120 BPM. In a ramp of 20 BPM over a bar a step is 0.31 BPM, which is 5 cents for a clip in Repitch: small, but a document that is saved with a ramp sounds like this from now on. Changing the length of the step later changes how every such song sounds, and moves its unstretched clips against the bars.

What follows from it:

- **A block is cut where a step begins,** as it is for a Scene with a tempo. Everything that plays sees blocks with one tempo.
- **Whoever looks further than the block asks the table of steps:** what gets a clip ready before it starts, where an unstretched clip ends, and the stretcher, which works on sound that is heard some 50 ms later and takes the tempo of then. That depends on the position alone, as [ADR 0016](0016-stretch-ahead-between-blocks.md) wants.
- **Going to a place in the song** needs the time that has passed since a clip began. It is taken from sums kept with the table, not from playing through, so an unstretched clip can be a sample off what playing through gives.

## Rejected

- **A tempo that changes with every sample.** The position is then a sum of a square, or of a logarithm if the ramp is even in time. Neither stays in whole numbers, so positions would drift apart between buffer sizes.
- **One tempo for each block.** Cheap, but the song would depend on the buffer size.
- **Shorter steps.** At a 1/256 note a ramp cuts four times as many blocks, for differences nobody hears in High quality.
- **Steps of a fixed time.** They would not fall on the same ticks when an earlier change is moved.
