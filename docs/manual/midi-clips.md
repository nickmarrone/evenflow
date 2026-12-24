# MIDI clips

A MIDI Track plays notes through an Instrument, or sends them to another device.

## Make a MIDI Track sound

1. Click **+ Track** and choose **Add MIDI Track**.
2. In the lower area, click **+ Device** and pick an instrument plugin. If the list is empty, see [Plugins](plugins.md#find-your-plugins).
3. Click an empty Slot of the track. It gets an empty clip of one bar, and the lower area shows the note editor.
4. Double-click in the editor to add some notes, then click the clip's triangle in the Grid.

## The note editor

![Notes of a clip in the note editor](pictures/notes.png)

Pitch goes up, time goes to the right, and the handles at the bottom are the velocities: how hard each note is played.

| To | Do this |
| --- | --- |
| Add a note | Double-click an empty place |
| Delete a note | Double-click it, or select it and press Delete |
| Select notes | Click one, drag a rectangle around several, or press Ctrl+A for all. Shift+click adds one or takes it away |
| Select nothing | Press Escape |
| Move notes | Drag them, or use the arrow keys: left and right by a grid step, up and down by a semitone, or by an octave with Shift |
| Copy notes | Drag them while holding Ctrl |
| Make a note longer or shorter | Drag its left or right edge |
| Change how hard notes are played | Drag a handle at the bottom, drag a note up or down with Shift+Alt, or type 1 to 127 in **Velocity**, over the notes, and press Return. This changes all the selected notes |
| See other pitches or times | Turn the wheel, or Shift with the wheel |
| Zoom | Ctrl with the wheel |

**Grid step** sets the steps that notes snap to, from 1/1 to 1/64, straight or as triplets (`T`). It can also follow the zoom. **Snap** switches snapping on and off, and holding Alt ignores it for one drag. Escape during a drag puts everything back.

With **Preview** on, you hear notes as you add, click and move them.

## Length and loop

The settings beside the editor are those of an [audio clip](audio-clips.md#every-setting), without the ones that only concern sound. A new clip is one bar and loops. For a clip of four bars, type `5.1` in **End**, because the clip ends where bar 5 starts, and `4 bars` in **for**.

## Import a MIDI file

Right-click an empty Slot of a MIDI Track and choose **Import MIDI file...**, or drop the file on the Slot. A file with several tracks gives a clip for each, in Slots one below the other. The tempo and the time signature in the file are ignored: the clip follows the Project.

## Play from a keyboard

Under PipeWire or JACK, Evenflow has a port named `MIDI In`. Connect your keyboard to it in a patchbay such as qpwgraph. Then select a MIDI Track with an Instrument, and play.

**Notes in**, on the card at the left of the track's chain, says what the track listens to: one port or all of them, one channel or all of them, and when you hear it:

- **Auto**: while the track is selected
- **On**: always, for example to play two tracks at once
- **Off**: never

What you play is not held back for other tracks, however long their plugins take. If you still hear it late, the card says why, for example `+20 ms by Reverb`: a reverb the track sends to needs that long. Turn that Send down, or use another effect while you play.

## Send notes to another device

A MIDI Track without an Instrument can play a synthesizer or another program. Under **Notes out** on the same card, choose a port and a channel, and connect Evenflow's port `MIDI Out` to the device in a patchbay. You can have more ports, and name them after your devices: see [Settings](settings.md#audio). To keep the device in time, see [MIDI clock](cv-and-sync.md#midi-clock).

For a eurorack system, use the [pitch and gate device](cv-and-sync.md#play-notes-over-cv) instead.
