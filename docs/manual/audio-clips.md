# Audio clips

Select a clip in the Grid, and the tab **Clip** in the lower area shows its settings and its sound.

![An audio clip in the lower area](pictures/clip.png)

## Import a file

Click an empty Slot of an Audio Track, or drop a file on it. Evenflow reads WAV, AIFF, FLAC, Ogg Vorbis and MP3, in mono and stereo and at any sample rate. [Where audio files are kept](projects.md#where-audio-files-are-kept) says what happens to the original.

## Stretch

With **Stretch** on, the clip follows the tempo of the Project. The list under it chooses how:

- **High quality** keeps the pitch. Use it for most things.
- **Repitch** plays faster or slower like a tape, so the pitch changes with the tempo. It costs almost nothing.

With Stretch off, the file plays at its own speed whatever the tempo is. The clip then cannot loop, and its start and end are in seconds.

## The clip's own tempo

To follow the tempo, Evenflow has to know the tempo of the file. It takes it from the file where it says so. Otherwise it assumes that a short file is a loop of 1, 2, 4, 8 or 16 bars, and takes the number of bars that comes closest to the Project's tempo. A longer file is assumed to have the Project's tempo. The result is in the field **Tempo**.

If the clip runs at the wrong speed:

- **/2** and **x2** correct a guess that is twice too fast or half too slow
- **Fit to bars** says how many bars the file is long
- type the tempo, if you know it

## Anchors

An **Anchor** ties a moment of the sound to a beat. Between two Anchors the sound is stretched evenly. They are the lines with a triangle on the waveform, and every clip has at least one. Add more to straighten out a recording that was not played to a click.

| To | Do this on the waveform |
| --- | --- |
| Choose an Anchor, or a place between them | Click it. It is named above the waveform, and the three buttons there work on it |
| Add an Anchor | Double-click an empty place, or choose it and click **Add Anchor here** |
| Slide the sound under an Anchor, so that another moment falls on its beat | Drag the Anchor |
| Move the Anchor to another beat | Drag it with Shift. It snaps to beats, unless you hold Ctrl too |
| Delete it | Choose it and click **Delete Anchor** |
| Say where bar 1 starts | Choose the place and click **Set downbeat here** |

For example, to straighten a drummer who drifts: choose **Set downbeat here** on the first hit of the first bar. Then go through the file, and where a hit should be on a beat but is not, double-click it and Shift+drag the Anchor to the beat.

## Every setting

| Setting | |
| --- | --- |
| **Name**, **Colour** | Only for you; the file keeps its name. *Track's colour* follows the track |
| **Mode** | Its [launch mode](grid.md#what-holding-the-triangle-does) |
| **At** | A [launch quantization](grid.md#when-a-launch-takes-effect) of its own, or *Global* |
| **Signature** | How the clip counts its bars on screen. It does not change the sound |
| **Legato**, **Next Action** | See [What holding the triangle does](grid.md#what-holding-the-triangle-does) and [Next Actions](grid.md#next-actions) |
| **Active** | Off, the clip does not play when it is launched |
| **Start**, **End** | The part of the file that plays, as bar.beat: `3.1` is the start of bar 3 |
| **Loop**, **from**, **for** | The part that repeats, and its length: type `2 bars`, or a number of beats. The clip plays from its start into the loop and stays there |
| **Stretch** and its mode | See [above](#stretch) |
| **Declick** | Short fades where the clip starts, ends and is cut, so that nothing clicks. Turn it off if it softens a drum hit |
| **Gain** | Down to silence, and up to +24 dB |
| **Transpose**, **Detune** | The pitch, by up to 48 semitones and 50 cents either way. They need *High quality* |
| **Formants** | Keeps a voice sounding like the same person when you move its pitch |
| **Tempo**, **/2**, **x2**, **Fit to bars** | See [above](#the-clips-own-tempo) |

Over the waveform, the light bar is the loop, and what lies outside the start and end is dimmed. You set them by typing, not by dragging.
