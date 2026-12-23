# A recording is written under its own name, and can be read at any moment

*Proposed on 2026-12-23 with the spec of [milestone 4](../spec/m4/README.md), and not agreed yet.*

Everything else that Evenflow writes goes under another name first and is renamed when it is whole (PRJ-10, EXP-11), so that a crash leaves the old file or the new one. A recording is the opposite case: half of it is worth much more than none, and there is no old one.

So it is written into `media/` under its final name from the first sample, as a WAV file of 32-bit floats. Its head has room for the long form (RF64) from the start and is brought up to date every few seconds. A file whose head is behind is read by its size. Clips can point to it, and the recovery copy can name it, while it grows.

32-bit floats are what the engine and JACK have, so nothing is rounded, a level above full scale from another track is kept, and a voltage stays exact. It takes a third more room than 24 bits.

## Rejected

- **Write elsewhere and move it at the end.** After a crash there are two places to look, and the end of a long recording waits for a copy where the places are on different disks.
- **FLAC.** Half the size, but only whole numbers, more work while recording, and a broken end is harder to read.
- **24-bit WAV.** Enough for any converter, but not for the sound of another track (TRK-23) that is to come back the same.
- **One file for all inputs.** Fewer files to write at once, but no other program could use a single track of it.
