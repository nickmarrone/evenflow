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

- **AUD-20** On import, Evenflow finds the clip's source tempo in this order *(from milestone 4 also from the transients: [AUD-54](../m4/05-transients-and-stretch.md))*:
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

- **AUD-30** Milestone 1 has two modes; their final names are chosen in milestone 4. *From milestone 4: they are *Tape* and *Smooth*, and a third is *Slices* ([AUD-67](../m4/05-transients-and-stretch.md)).*
  - *Repitch*: speed and pitch change together, like tape. Transpose is unavailable in this mode.
  - *High quality*: time and pitch change independently, using Rubber Band. Suitable for full mixes, voices and polyphonic material. It offers formant preservation when transposing.
- **AUD-31** New clips use High quality by default *(proposed)*; the default is a setting.
- **AUD-32** When a clip's stretch ratio is exactly 1 and it is not transposed, it plays its source directly, so the output is bit-identical to the file.
- **AUD-33** Changing the Project tempo re-times every stretched clip at once, while playing, without clicks. Returning to the original tempo leaves no lasting change.
  - *Detail (proposed).* A clip in High quality may take a new tempo up one block later than the others, and is back in time within its next steps.
- **AUD-34** The stretcher's own latency is compensated, so a stretched clip starts exactly on its launch time.

## Clip properties

- **AUD-40** *Start* and *end* mark the part that plays. Without a loop, the clip plays from start to end and stops.
- **AUD-41** *Loop* on or off, with a loop start and loop length, by default the whole clip. Playback always begins at the start marker, so a clip may run into its loop from before it.
- **AUD-42** *Gain*: −inf to +24 dB, default 0 dB *(proposed)*.
- **AUD-43** *Transpose*: ±48 semitones; *detune*: ±50 cents *(proposed)*.
- **AUD-44** *Declick*: a short fade (up to 4 ms) where playback starts or ends inside the file (a start or end marker that trims it) and at loop points, on by default *(proposed)*. The file's own first and last samples are not faded, so a clip that plays the whole file stays bit-identical to it (AUD-32).
- **AUD-45** *Name* defaults to the file name; renaming the clip never renames the file. *Colour* defaults to the track's.
- **AUD-46** *Active* on or off: an inactive clip does not play when launched.
- **AUD-47** *Time signature* per clip, for display only.
- **AUD-48** Changing a property of a playing clip takes effect within one audio block, without a click.

## Missing media

- **AUD-50** A Project whose media is missing still opens. Clips with missing media are marked offline and play silence. The user can point Evenflow at the file, or at folders to search; a single match is accepted, several are offered to the user.
  - *Clarification (proposed): offline.* A clip is offline when its file is not found, is there but cannot be read or decoded, or is there but does not hold the part the clip plays (its region or Anchors reach past the file's end). Which of the three it is, is said in words, naming the file. Offline is a state found when the file is looked for, never a setting of the document: no key is written (PRJ-3), the clip keeps every setting and its media reference exactly as the document has them, and nothing that depends on the file's length or sample rate (the region, Anchors, loop, source tempo) is changed, clamped or recomputed while it is away. Opening and saving a Project whose file is missing writes the same `project.json`. Only a document that is wrong in itself (not JSON, a clip that starts after it ends, Anchors out of order) is refused. Recovery copies open the same way.
  - *Clarification (proposed): playing.* An offline clip is a clip like any other for launching, stopping, quantization and Scene launches: it plays about one second of silence from a buffer made when the Project is handed to the engine, never on the audio thread (RT-1, RT-2). Media that comes back reaches the audio thread only as a newly compiled graph. What needs the file (its region, Anchors, loop, Stretch fitting) cannot be edited while it is offline and says to link the file; the rest (name, colour, gain, Declick, Active, launch quantization, pitch) can.
  - *Clarification (proposed): relinking by file.* Choosing a file for a missing one relinks every offline clip that names it. The file goes where an import would put it (AUD-2): copied into `media/` (or referenced in place, by the setting), except a file already inside the Project folder, which is referenced where it is, as a path relative to the folder. A file that is not audio, or that does not hold what a clip plays, is refused with a message and nothing changes. One relink, however many files, is one undo step (PRJ-30): undo puts the clips back offline and redo links them again.
  - *Clarification (proposed): searching.* Searching goes through the chosen folders and everything below them for a file of the same name as each missing file, all at once. Names compare equal when they differ only in the case of the letters A to Z, so Linux, Windows and macOS find the same files; no other folding or Unicode normalization is done. One match is linked at once; several are listed for the user to pick from, and so is a single match that is not certain (the search was stopped or reached its limits, or two missing files have the same name); none leaves the clip offline and says so. Two paths to one file (a hard link, a folder chosen twice, a folder inside another) and files with identical bytes count as one match, the first by path. The search runs on a thread of its own and can be cancelled; it is bounded (32 levels of folders, 200 000 folders, 64 matches for a name); a folder that cannot be read is skipped; a symbolic link to a folder is not followed, so no loop of them can trap it (a folder the user chooses may itself be one).
