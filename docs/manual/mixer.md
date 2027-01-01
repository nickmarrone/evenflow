# The mixer

![The mixer](pictures/mixer.png)

Each track has a strip under its column of the Grid, and **Main**, the sum of all tracks, is on the right.

| Control | |
| --- | --- |
| Meter | The level, left beside right: the bright bar is the loudness, the dim bar behind it the peaks, and the thin line the highest peak of the last two seconds |
| Box over the meter | Lights up when the level went over 0 dB, and stays lit until you click it |
| Fader | Volume, from silence to +6 dB |
| Pan | Negative is left, positive is right |
| **M** | Mute. Silences the track |
| **S** | Solo. Silences every other track. Solo on another track takes over; Shift+click adds it to the first |
| **Cue**, **A**, **B** | See [Controllers, cue and crossfader](controllers.md#cue-listen-before-the-others-do) |
| Sends, output, input, delay | See [Groups, Returns and routing](routing.md) |
| Macros | The controls of the track's [Stack](stacks.md#macros) that move something |

Hold Shift while you drag a slider to move it ten times finer. Double-click it to put it back to 0. To set it exactly, double-click its number, type the value and press Return.

A track that goes over 0 dB does no harm, because Evenflow has room for it. When **Main** goes over, the sound card cuts off the peaks and you hear it: turn Main down, or the tracks.

Click **Main** to see its chain in the lower area. Effects there work on the whole mix.

What the rows are is said once, at the left of the strips. **Hide** beside a name hides that kind of row in every strip, and **Hidden rows** shows it again. In a low window the strips show only the level, Mute and Solo: click **Show all rows** to give the rows room, and again to take it back. If they still do not all fit, they scroll with the wheel. To type a pan or a Send, right-click it and choose **Type a value...**.

Hatching beside the handle of a slider shows how far a Modulator moves it at the moment, and a hollow handle is one that a Range sets. See [Modulation](modulation.md).
