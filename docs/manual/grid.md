# The Grid and the transport

![The Grid with four tracks; the second Scene plays](pictures/grid.png)

Each column is a track, and each row a **Scene**. Where they cross is a **Slot**, which holds one clip or is empty. A track plays one of its clips at a time.

## The transport

![The transport bar](pictures/transport.png)

| Control | |
| --- | --- |
| **Play** | Starts from where the transport is |
| **Stop** | Stops there. A second click on Stop goes back to the start |
| Position | Bar, beat, and the fine position within the beat |
| **Launch** | The [launch quantization](#when-a-launch-takes-effect) |
| **Signature** | The beats in a bar, 1 to 99, and the length of a beat |
| **Metronome** | The click, higher on the first beat of a bar, and its volume |
| **Tempo** | 20 to 999 BPM: type it, click - or +, or drag up and down |
| **Dropouts** | How often the computer did not finish the sound in time. See [Crackles and dropouts](troubleshooting.md#crackles-and-dropouts) |
| **CPU** | How much of the time for each piece of sound is used |

Space plays and stops, from any part of the window.

## Launch clips and Scenes

- Click the triangle at a clip's left edge, or select the clip and press Return. If the transport is stopped, it starts.
- Click a Scene's triangle, at the right edge of the Grid, to launch its whole row. A track whose Slot in that row is empty stops.
- Click **Stop** under a track's name to stop its clip and leave the others playing.

A clip that plays has a green frame, and a line that runs along its lower edge. A clip that waits for its turn blinks in orange until it starts; launch another one in the same track and that one waits instead.

### When a launch takes effect

The box **Launch** in the transport bar says what launches and track stops wait for: the next bar (the default), the next 2, 4 or 8 bars, a note value from 1/2 to 1/32, also as triplets, or nothing (*None*). It counts from the start of the song, so clips launched at different moments still start on the same grid.

A clip can have a launch quantization of its own: right-click it and open **Launch quantization**, or use the button **Launch** in the [clip view](audio-clips.md#every-setting). *Global* follows the transport bar.

## Tracks

Click **Add...** at the top right for an **Audio Track**, which plays audio files, or a **MIDI Track**, which plays notes.

| To | Do this |
| --- | --- |
| Select a track | Click its name. The detail area shows its chain |
| Rename it | Double-click its name |
| Move it | Drag its name sideways |
| Copy it, with its clips, devices and mappings | Select it and press Ctrl+D |
| Delete it | Select it and press Delete |
| Give it a colour | Right-click its name, **Colour** |

The menu of a right-click has all of these.

## Scenes

A new Project has eight. **Add... > Add Scene** adds one at the end. Select, rename, move, copy and delete a Scene the way you do with a track; you drag it up and down. A Scene's number is its place, so it changes when the Scene moves. Its name stays.

## Clips

To make one:

- in an Audio Track, click an empty Slot and choose an audio file
- in a MIDI Track, click an empty Slot for an empty clip of one bar
- drop audio or MIDI files on a Slot
- right-click an empty Slot for every way there is, such as **Import MIDI file...**

| To | Do this |
| --- | --- |
| Select a clip | Click its name. The detail area shows it |
| Rename it | Double-click it |
| Move it | Drag it to another Slot. It takes the place of what was there |
| Copy it | Drag it while holding Ctrl or Alt |
| Copy it into the next empty Slot below | Select it and press Ctrl+D |
| Delete it | Select it and press Delete |

The line under the Grid says why something could not be done, such as a file that cannot be read.

If the Grid is larger than its part of the window, the wheel moves up and down, and Shift with the wheel moves sideways. The mixer moves with it.
