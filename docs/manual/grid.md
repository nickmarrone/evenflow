# The Grid and the transport

![The Grid with four tracks; the second Scene plays](pictures/grid.png)

Each column is a track, and each row a **Scene**. Where they cross is a **Slot**, which holds one clip or is empty. A track plays one of its clips at a time.

## The transport

![The transport bar](pictures/transport.png)

| Control | |
| --- | --- |
| Play | Starts from where the transport is |
| Stop | Stops there. A second click on Stop goes back to the start |
| **Stop all sound** | [Silences everything](#stop-all-sound) at once |
| Position | Bar, beat, and the sixteenth within the beat |
| Tempo, before **BPM** | 20 to 999: double-click it to type, drag it up and down, or turn the wheel over it (with Shift by 0.1). Or tap it: press Ctrl+Alt+Space twice or more in time |
| **Signature** | The beats in a bar, 1 to 99, and the length of a beat |
| **Launch** | The [launch quantization](#when-a-launch-takes-effect) |
| **Metronome** | The click, higher on the first beat of a bar, and its volume |
| **Next Actions** | Whether [Next Actions](#next-actions) happen |
| **Perform**, **Build** | The [layout of the window](getting-started.md#perform-and-build) |
| **Patch view** | Shows the [mappings as cables](modulation.md#patch-view) |
| **Lock** | [Holds back edits](projects.md#lock) while you play |

The status bar has two numbers that belong to it. **Dropouts** is how often the computer did not finish the sound in time: see [Crackles and dropouts](troubleshooting.md#crackles-and-dropouts). **CPU** is how much of the time for each piece of sound is used.

Space plays and stops, from any part of the window.

## Launch clips and Scenes

- Click the triangle at a clip's left edge, or select the clip and press Return. If the transport is stopped, it starts.
- Click a Scene's triangle, at the left edge of the Grid, to launch its whole row. A track whose Slot in that row is empty stops, if the Slot has a [stop mark](#stop-and-cancel).
- Click the square beside a track's name to stop its clip and leave the others playing.

A clip that plays is filled with its colour, and a line that runs along its lower edge shows how far it is. A clip that waits for its turn has a dashed frame and the time left until it starts; launch another one in the same track and that one waits instead. The panel at the right of the Grid names the next change on any track, with **Stop all clips** and **Cancel waiting** under it.

### When a launch takes effect

The box **Launch** in the transport bar says what launches and track stops wait for: the next bar (the default), the next 2, 4 or 8 bars, a note value from 1/2 to 1/32, also as triplets, or nothing (*None*). It counts from the start of the song, so clips launched at different moments still start on the same grid.

A clip can have a launch quantization of its own: right-click it and open **Launch quantization**, or choose it at **At** in the [clip view](audio-clips.md#every-setting). *Global* follows the transport bar.

### Stop and cancel

- An empty Slot has a small square, its **stop mark**. Click it to stop the track. Right-click the Slot and untick **Stop mark**, and a Scene launched leaves what the track plays alone.
- **Stop all clips** (Ctrl+.) stops every track's clip. The transport runs on.
- **Cancel waiting** (Ctrl+Shift+.) drops every launch and stop that still waits. To drop one, right-click its Slot or Scene and choose **Cancel launch**.

### Stop all sound

When something howls, hangs or will not end, press the red button **Stop all sound**, or Ctrl+Shift+Space. It silences everything at once: the transport and every clip stop, held notes end, and the tails of all effects and plugins are gone. Gates and clocks on the Hardware CV outs drop to 0 V, and your MIDI instruments are told to end their notes and sounds.

Your settings stay as they are, but each **Freeze** that is on is switched off; Undo brings it back.

### What holding the triangle does

A clip's **launch mode** says what pressing and letting go of its triangle, or Return, does. Right-click the clip and open **Launch mode**. The Slot shows the mode when it is not Trigger.

| | |
| --- | --- |
| **Trigger** | Pressing launches the clip |
| **Gate** | It plays for as long as you hold |
| **Toggle** | Pressing launches it, and pressing again stops it |
| **Repeat** | While you hold, it starts again at every boundary of its launch quantization |

Scenes launch every clip as a Trigger.

With **Legato** on, in the clip view, a clip takes over in the middle: it starts as far in as the clip before it was. Loops of the same length then stay in step however you switch between them.

### Move inside a clip that plays

- Ctrl+Shift+Left and Ctrl+Shift+Right move the clip of the selected track back or forward by one step of the launch quantization.
- Hold Ctrl and click the ruler of the note editor, or the waveform of an audio clip, to play from there.

Launching the clip again puts it back in time.

## Next Actions

A **Next Action** says what plays after a clip by itself. A song can so play through, or wander, without you.

![A clip's Next Action](pictures/next-action.png)

1. Select a clip, and switch on **Next Action** in its view, or in the panel at the right of the Grid.
2. Choose what it does: *Next* plays the clip below, for example.
3. Choose when: **Played**, after it has played through so many times, or **After**, so many bars after its launch.

| | |
| --- | --- |
| *Play on* | Nothing. The time begins again |
| *Stop* | The track stops |
| *Again* | The clip starts again |
| *Previous*, *Next* | The clip above or below, and from the end round to the other end |
| *First*, *Last* | The first or the last one |
| *Any*, *Other* | One by chance; *Other* never picks this clip |
| *Jump to* a Scene | The clip in that Scene |

*Previous* to *Other* stay among the clips that follow each other without an empty Slot between them, so you can have several such rows on one track.

For a bit of chance, turn the percentage down. It says how often the first choice is taken; otherwise the second one is.

The Slot shows an arrow, and while the clip plays, the bars and beats until its Next Action. A Next Action does not wait for the launch quantization, so the next clip follows without a gap. A clip that you launch yourself takes over from it.

**Scenes** have Next Actions too: select one and click **Next Action** in its view. They choose among the Scenes that hold clips. **Played** there goes by the Scene's longest clip. If a Scene and one of its clips are due at the same moment, the Scene's happens.

**Next Actions** in the transport bar switches all of them off and on.

## Tracks

Click **+ Track**, at the right over the Grid, for an **Audio Track**, which plays audio files, or a **MIDI Track**, which plays notes. Groups and Returns have [a chapter of their own](routing.md).

| To | Do this |
| --- | --- |
| Select a track | Click its name. The tab **Chain** in the lower area shows its chain |
| Rename it | Double-click its name |
| Move it | Drag its name sideways |
| Copy it, with its clips, devices and mappings | Select it and press Ctrl+D. Or Ctrl+C, and Ctrl+V where you want it |
| Select several | Ctrl+click their names, or Shift+click the last |
| Delete it | Select it and press Delete |
| Give it, or several, a colour | Right-click its name, **Colour** |

The menu of a right-click has all of these.

## Scenes

A new Project has eight. The **+** over the Scenes adds one at the end. Select, rename, move, copy and delete a Scene the way you do with a track; you drag it up and down. A Scene's number is its place, so it changes when the Scene moves. Its name stays.

Right-click a Scene and choose **Capture playing clips** to add a Scene below it with a copy of every clip that plays now.

Select a Scene, and the tab **Scene** in the lower area shows what it sets as it starts: switch on **Sets the tempo** or **Sets the time signature**, and choose the value. *Launching it does this* lists for each track which clip starts, or whether it stops, plays on or stays silent. The Grid shows it beside the Scene's name. The song then keeps that tempo until something else changes it. While Evenflow [follows a MIDI clock](cv-and-sync.md#midi-clock), a Scene's tempo is ignored.

To step through a set with one key, choose *Selects the next Scene* in the [general settings](settings.md#general): each press of Return then launches a Scene and selects the one below.

## Clips

To make one:

- in an Audio Track, click an empty Slot and choose an audio file
- in a MIDI Track, click an empty Slot for an empty clip of one bar
- drop audio or MIDI files on a Slot
- right-click an empty Slot for every way there is, such as **Import MIDI file...**

| To | Do this |
| --- | --- |
| Select a clip | Click its name. The tab **Clip** in the lower area shows it |
| Select several | Ctrl+click them, or Shift+click the last; Ctrl+A for all. What you then set in the tab **Clip**, or drag, copy or delete, is done to all of them |
| Rename it | Double-click it |
| Move it | Drag it to another Slot. It takes the place of what was there |
| Copy it | Drag it while holding Ctrl or Alt |
| Copy it into the next empty Slot below | Select it and press Ctrl+D |
| Delete it | Select it and press Delete |

The status bar says why something could not be done, such as a file that cannot be read.

If the Grid is larger than its part of the window, the wheel moves up and down, and Shift with the wheel moves sideways. The mixer moves with it. Returns and Main stay in sight at the right. The strip over the Grid shows all the tracks, those that play filled, with a frame around what is in sight: click or drag in it to go there.
