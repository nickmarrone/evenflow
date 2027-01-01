# Stretched clips take their heavy steps ahead, between two blocks

A clip in Smooth costs little in most blocks and a lot in some: its stretcher works in steps of a whole window, one for about every second block of 128 frames. With 64 stretched Tracks each block had some thirty such steps, all begun and finished inside it. On average that left enough room. But while the system or another program works on the other half of its core, a step can take almost four times as long, and one that was begun late in a block then missed the deadline on its own. That dropped a block or more in 8 of 29 runs of PERF-1, of 60 seconds each.

So a step is begun as soon as it is known. After a block, each clip that has too little sound ready for the next one leaves its next step. The render threads do those in the time until the next block, while the audio thread returns to the device. If a step has not begun when the next block does, the block does it itself, as before. If it is not finished, only that clip's Track waits for it.

- **No latency.** A step uses audio of the clip that is known already, so it is only done earlier.
- **Never more than one step ahead.** The step is taken at the tempo at the end of the block before. After a change of tempo one step can therefore still be at the old tempo, and the correction that keeps a clip on its tick makes up for it (AUD-33). More steps ahead would be late for longer.
- **Enough is enough for a whole block.** A ramp cuts a block in two where its tempo changes ([ADR 0018](0018-tempo-ramps-in-steps.md)). Also after a short last part, a clip looks whether it has sound for a whole block of the device, as that is what comes next.
- **The result does not depend on time or threads.** Whether a clip leaves a step, and which, follows from its position alone. Who does it and when does not matter, so live play, an export and any number of render threads give the same samples.
- **The CPU load counts the work ahead,** from the end of a block to the end of its last step, so that it still says how much room is left. Dropouts are still blocks that were late (RT-4).

Measured on the development machine with PERF-1, the engine before and after in turn, 8 runs of 60 seconds each, blocks of 2.67 ms:

| | Runs with a dropout | Slowest block of each run | CPU load |
| --- | --- | --- | --- |
| Before | 3 of 8 | 2.42 to 2.88 ms | 58 to 60 % |
| After | 0 of 8 | 0.23 to 0.63 ms | 59 to 61 % |

Everything else, plugins and our own effects included, stays inside the block: it depends on what is played live in it.

## Rejected

- **A larger buffer, or a block of latency for stretched Tracks.** It would hide the late step, but every Track would have to be delayed to match (LAT-1), and playing live would feel it.
- **Spreading one step over several blocks.** The step is inside Rubber Band, so this would be a much deeper change to our copy (ADR 0015).
- **Fewer render threads,** so that none of ours share a core. Other programs and the system would still use the other halves.
- **Raising the threads' priority further.** They already run ahead of other programs. That does not keep those off the other half of a core, which is what slows a step.
- **Several steps ahead.** It gives more room, but a change of tempo would be heard later, and a launch or stop throws more work away.
