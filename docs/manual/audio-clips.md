# Audio clips

Select a clip in the Grid, and the tab **Clip** in the lower area shows its settings and its sound.

![An audio clip in the lower area](pictures/clip.png)

## Import a file

Click an empty Slot of an Audio Track, or drop a file on it. Evenflow reads WAV, AIFF, FLAC, Ogg Vorbis and MP3, in mono and stereo and at any sample rate. [Where audio files are kept](projects.md#where-audio-files-are-kept) says what happens to the original.

## Stretch

With **Stretch** on, the clip follows the tempo of the Project. The list under it chooses how:

- **Smooth** keeps the pitch. Use it for most things.
- **Tape** plays faster or slower like a tape, so the pitch changes with the tempo. It costs almost nothing.
- **Slices** cuts the clip at its hits and plays each piece at its own speed, at its place in the bar. Use it for drums: the hits stay as sharp as they were, at any tempo. See [Slices](#slices).

With Stretch off, the file plays at its own speed whatever the tempo is. The clip then cannot loop, and its start and end are in seconds.

## The clip's own tempo

To follow the tempo, Evenflow has to know the tempo of the file. It takes it from the file where it says so. Otherwise it listens to the hits: a file that is a clean loop of 1, 2, 4, 8 or 16 bars gets that many, and in any other the hits tell the tempo and where the first bar starts. Where there are no hits to go by, it takes the number of bars that comes closest to the Project's tempo. The result is in the field **Tempo**, and over the waveform it says where it came from, and if it is *not sure*.

If the clip runs at the wrong speed:

- **/2** and **x2** correct a guess that is twice too fast or half too slow
- **Fit to bars** says how many bars the file is long
- type the tempo, if you know it
- right-click **Fit to bars** or the waveform and choose **Find the tempo again**, for example after you have changed its [transients](#transients)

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

A place that you click near a transient snaps to it. Hold Alt to choose exactly where you click.

To straighten a drummer who drifts, right-click the waveform and choose **Follow the beats**, with an Anchor on every bar or on every beat. If that goes wrong somewhere, choose **Set downbeat here** on the first hit of the first bar. Then, where a hit should be on a beat but is not, double-click it and Shift+drag the Anchor to the beat.

## Transients

A **transient** is where a sound begins sharply, such as the hit of a drum. Evenflow finds them in every file, and marks them at the top of the waveform. They tell the tempo, and they are where *Slices* cuts.

| To | Do this |
| --- | --- |
| Have more or fewer of them | Move **Sensitivity**. At 0 % there are only those you add |
| Add one | Right-click the waveform and choose **Add transient here** |
| Move one | Drag its mark |
| Delete one | Right-click it and choose **Delete transient** |
| Hold every hit where it is | **Anchors on all**. You hear no change until you move an Anchor |
| Put the hits on the grid | **Quantize**. Choose the steps beside it, and how far the hits go: 100 % is all the way |

*Anchors on all* and *Quantize* work on the part you have selected on the waveform, or else on the whole clip.

## Slices

With the mode *Slices*, the waveform shows the pieces that the clip is cut into, and there are three more settings:

- **Cut at** says where: at the transients, or at every 1/4, 1/8, 1/16 or 1/32 note
- **Length** makes every slice shorter, for a drier loop
- **Fill** is for tempos slower than the clip's own, where a slice is over before the next one starts. On, its end goes back and forth and fades, so that there is no hole. Off, there is silence

Transposed, each slice plays faster or slower, as in a sampler, and still starts in time.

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
| **Transpose**, **Detune** | The pitch, by up to 48 semitones and 50 cents either way. They need *Smooth* or *Slices* |
| **Formants** | In *Smooth*, keeps a voice sounding like the same person when you move its pitch |
| **Cut at**, **Length**, **Fill** | See [Slices](#slices) |
| **Tempo**, **/2**, **x2**, **Fit to bars** | See [above](#the-clips-own-tempo) |

Over the waveform, the two flags are the start and the end, and the light bar under them is the loop. Drag a flag, an end of the bar, or the bar as a whole. They snap to the beats; hold Alt to put them anywhere. What lies outside the start and the end is dimmed.

To see more detail, turn the wheel with Ctrl held, and turn it without Ctrl to scroll. The bar at the bottom says which part you see. **Show the whole waveform**, in the menu of a right-click, takes you back.
