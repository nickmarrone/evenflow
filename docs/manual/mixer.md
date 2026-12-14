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

Double-click a slider to put it back to 0. To set it exactly, double-click the number beside it, type the value and press Return.

A track that goes over 0 dB does no harm, because Evenflow has room for it. When **Main** goes over, the sound card cuts off the peaks and you hear it: turn Main down, or the tracks.

Click **Main** to see its chain in the detail area. Effects there work on the whole mix.

A coloured number above a slider is the value that an LFO gives it at the moment. See [Modulation](modulation.md).
