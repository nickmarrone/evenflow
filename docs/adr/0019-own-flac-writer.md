# FLAC files are written by our own small encoder

An export writes WAV, AIFF and FLAC (EXP-6). The first two are a head and samples. FLAC is packed, and so far the engine only reads it, with dr_flac (ADR 0012), which cannot write.

We write it with about 350 lines of our own (`engine/src/flac_writer.*`), after RFC 9639. A FLAC file is always lossless; an encoder only chooses how well it packs. Ours takes blocks of 4096 samples, tries left, right, middle and side, predicts each with the five predictors that are fixed in the format, and picks the best parameters for what is left. It is the same on every machine, so two exports are the same bytes (EXP-13).

What that costs: files are some percent larger than those of the reference encoder, which also works out predictors of its own (LPC). And the head says that the checksum of all samples (MD5) is not known, which the format allows; every frame still has its own checksum, which readers verify.

The tests read every file back with dr_flac, and with libsndfile, which uses the reference decoder, where it is installed.

## Rejected

- **libFLAC** (BSD-3-Clause). Packs best and is the reference. But it is a submodule with its own build system and feature checks on three systems, for one file format on one menu item. If size comes to matter, it can take the place of `flac_writer.hpp`'s two functions.
- **libsndfile** (LGPL-2.1+). Would write all formats, but needs libFLAC and more besides (ADR 0012).
- **No FLAC.** WAV files can be packed by other programs, but the user would need one.
