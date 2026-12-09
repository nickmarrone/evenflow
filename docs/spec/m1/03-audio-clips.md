# Audio clips and Stretch

## Importing audio

- **AUD-1** Evenflow imports mono and stereo WAV, AIFF, FLAC, Ogg Vorbis and MP3 files of any length, sample rate and bit depth. Files with more than two channels are refused with a message *(proposed)*.
- **AUD-2** Importing copies the file into the Project folder unless the user chose to reference files in place ([ADR 0008](../../adr/0008-project-folder-json.md)). The same file imported twice is stored once.
- **AUD-3** Compressed files are decoded once into a cache outside the Project, keyed by the file's content hash, and play from there. Analysis (waveform overview, tempo guess) is cached the same way. Evenflow never writes beside a file it imports.
- **AUD-4** A clip can be launched before its waveform overview is finished; the overview fills in as it is computed *(proposed; differs from the reference, which waits)*.
- **AUD-5** A file whose sample rate differs from the device's is converted while playing, always with high-quality interpolation.

## Stretch on or off

- **AUD-10** Each audio clip has Stretch on or off. With Stretch on, the clip follows the Project tempo. With Stretch off, it plays at its own speed regardless of tempo, for one-shots and speech.
- **AUD-11** Positions inside a stretched clip (start, end, loop) are musical, in ticks. Positions inside an unstretched clip are in samples of the source file.
- **AUD-12** Only stretched clips can loop *(proposed)*: an unstretched loop would drift against the tempo.

## Fitting a clip to tempo

- **AUD-20** On import, Evenflow finds the clip's source tempo in this order:
  1. tempo or beat-length metadata in the file;
  2. otherwise, assuming the file is a clean loop of 1, 2, 4, 8 or 16 bars, the bar count whose tempo is closest to the Project tempo.
  It places one Anchor at the start and one at the end accordingly. Files longer than 16 bars at that tempo are imported with Stretch on and a single Anchor at the start, at the Project tempo *(proposed)*.
- **AUD-21** An Anchor ties a sample position in the source to a musical position in the clip. Between two Anchors, audio is stretched evenly.
- **AUD-22** The user can add an Anchor, move it (changing which musical position the audio lands on), slide the audio under it (changing which sample it pins), and delete it. Moving the last Anchor re-times the whole clip.
- **AUD-23** The clip shows its source tempo as implied by its Anchors. Typing a tempo re-stretches the clip; halve and double commands fix a tempo read at the wrong octave.
- **AUD-24** *Set downbeat here* makes a chosen point the clip's musical start.
- **AUD-25** *Fit to N bars* replaces the Anchors with one at the clip start and one N bars later.
- **AUD-26** Anchors are saved with the clip in the Project.

## Stretch modes

- **AUD-30** Milestone 1 has two modes; their final names are chosen in milestone 4.
  - *Repitch*: speed and pitch change together, like tape. Transpose is unavailable in this mode.
  - *High quality*: time and pitch change independently, using Rubber Band. Suitable for full mixes, voices and polyphonic material. It offers formant preservation when transposing.
- **AUD-31** New clips use High quality by default *(proposed)*; the default is a setting.
- **AUD-32** When a clip's stretch ratio is exactly 1 and it is not transposed, it plays its source directly, so the output is bit-identical to the file.
- **AUD-33** Changing the Project tempo re-times every stretched clip at once, while playing, without clicks. Returning to the original tempo leaves no lasting change.
- **AUD-34** The stretcher's own latency is compensated, so a stretched clip starts exactly on its launch time.

## Clip properties

- **AUD-40** *Start* and *end* mark the part that plays. Without a loop, the clip plays from start to end and stops.
- **AUD-41** *Loop* on or off, with a loop start and loop length, by default the whole clip. Playback always begins at the start marker, so a clip may run into its loop from before it.
- **AUD-42** *Gain*: −inf to +24 dB, default 0 dB *(proposed)*.
- **AUD-43** *Transpose*: ±48 semitones; *detune*: ±50 cents *(proposed)*.
- **AUD-44** *Declick*: a short fade (up to 4 ms) at the start and end of playback and at loop points, on by default *(proposed)*.
- **AUD-45** *Name* defaults to the file name; renaming the clip never renames the file. *Colour* defaults to the track's.
- **AUD-46** *Active* on or off: an inactive clip does not play when launched.
- **AUD-47** *Time signature* per clip, for display only.
- **AUD-48** Changing a property of a playing clip takes effect within one audio block, without a click.

## Missing media

- **AUD-50** A Project whose media is missing still opens. Clips with missing media are marked offline and play silence. The user can point Evenflow at the file, or at folders to search; a single match is accepted, several are offered to the user.

## Open points

1. **Summing precision.** The reference sums in 64-bit at every mix point. We chose 32-bit audio (decided in the interview). Summing into a 64-bit accumulator at mix points costs little and keeps mixes of many tracks exact. Recommendation: sum in 64-bit at mix points, keep 32-bit everywhere else.
