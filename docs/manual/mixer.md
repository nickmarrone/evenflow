# The mixer

![The mixer](pictures/mixer.png)

Each track has a strip under its column of the Grid, and **Main**, the sum of all tracks, is on the right.

| Control | |
| --- | --- |
| Meter | The level, left above right: the bright bar is the loudness, the dim bar behind it the peaks, and the thin line the highest peak of the last two seconds |
| Box beside the meter | Lights up when the level went over 0 dB, and stays lit until you click it |
| Upper slider | Volume, from silence to +6 dB |
| Lower slider | Pan: negative is left, positive is right |
| **Mute** | Silences the track |
| **Solo** | Silences every other track. Solo on another track takes over; Shift+click adds it to the first |
| Sends, output, input, delay | See [Groups, Returns and routing](routing.md) |
| Macros | The controls of the track's [Stack](stacks.md#macros) that move something |

Hold Shift while you drag a slider to move it ten times finer. Double-click it to put it back to 0. To set it exactly, double-click the number beside it, type the value and press Return.

A track that goes over 0 dB does no harm, because Evenflow has room for it. When **Main** goes over, the sound card cuts off the peaks and you hear it: turn Main down, or the tracks.

Click **Main** to see its chain in the detail area. Effects there work on the whole mix.

The buttons **Sends**, **Outputs**, **Inputs**, **Delays** and **Macros** in Main's strip hide or show those rows in every strip. If the strips are taller than their place, the wheel scrolls them.

A coloured number above a slider is the value that a Modulator gives it at the moment. See [Modulation](modulation.md).
