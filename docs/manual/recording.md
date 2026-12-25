# Recording

Evenflow records sound from your audio interface and notes from a keyboard, on the Timeline or into the Slots of the Grid. What the Grid plays is recorded with the same button: see [Record a performance](timeline.md#record-a-performance).

## Arm a track

1. Choose the track's **Input**: an input of your interface for an Audio Track. A MIDI Track takes what it listens to already.
2. Click the round button beside **S**, or press Ctrl+J for the selected tracks. The track is now *armed*: **Record** takes what comes in on it.

Each click arms one more track. Ctrl+click arms that one alone. A track without an input cannot be armed, and says why. Arming is not saved, so no Project opens with a live microphone.

The meter beside the track's own shows how loud the input is. Its light stays on once the interface has cut off the peaks. Turn the interface down then, since no fader brings them back.

**When you hear the input** depends on the monitor in the **Input** row. With **Auto** you hear it while the track is armed, but not while a clip of the track plays, unless you record. **On** is always, and **Off** is never. The input is recorded without the track's effects, volume and pan, so you can change them later.

## Record on the Timeline

1. Arm the tracks.
2. Press **Record** or Ctrl+R, then Play.
3. Press **Record** again, or stop.

Each track has a new clip, and it lies where you played it. For that Evenflow has to know how late your interface is. [Measure the round trip](settings.md) once for your interface, with a cable.

What was there before is not lost: it is a [take](#takes) now. Undo takes back the whole recording.

The arrow beside **Record** opens its settings:

| Setting | |
| --- | --- |
| **Count-in** | The metronome counts 1, 2 or 4 bars before everything starts |
| **Record length** | For Slots: how many bars a recording has. **Open** ends when you end it |
| **Punch** | Only what lies inside the loop range is recorded |
| **Add notes** | Notes are added to the clips of armed MIDI Tracks, instead of taking their place |
| **Disarm all** | Disarms every track |

## Record into a Slot

An armed track has a record sign in its empty Slots.

1. Click it, or select the Slot and press Return. It waits for the next bar, or whatever the launch quantization is, and records.
2. Click it again. On the next bar the recording ends and goes round as a clip, without a gap.

With a **Record length** it ends by itself. **Then stop** in the Slot's menu keeps the clip from playing. Ctrl+Shift+Return records into the selected Scene on all armed tracks at once.

On an armed MIDI Track a Slot that holds a clip has a control to add notes: what you play is added pass by pass.

## Keep what you played

You played something good, and nothing was recording. While a track is armed, Evenflow remembers the last minutes of what came in. Click **Keep what was played**, or press Ctrl+Shift+K. What you played while the transport ran goes to its place on the Timeline, and what you played while it stood goes into a Slot. How many minutes are remembered is in the audio [settings](settings.md).

## Takes

Every recording on the Timeline is kept as a *take*, and so is what it took the place of. Turn on the loop range while you record, and each time round is a take of its own.

The button with three lines at a track, or Ctrl+Shift+T, opens its takes under it. The newest is on top.

| To | Do this |
| --- | --- |
| Hear a take without choosing it | **Listen** |
| Put a take on the track | **Use** |
| Put a part of it on the track | Drag over that part, then press Return or double-click it |
| Do that in one movement | Switch on **Use by dragging** |
| Try the next take in the same place | Ctrl+Up and Ctrl+Down |
| Name, colour, copy or delete one | Its menu |
| Tidy up | **Edit > Takes > Delete Unused Takes** |

The part that the track plays is filled in; the rest is an outline. Parts that meet get a short crossfade.

## If something goes wrong

- **The disk is slow or full.** Evenflow keeps the sound in memory until the disk is back. If that cannot go on, the recording ends, keeps everything up to there, and says so.
- **There was a dropout.** The recording still lies where you played it. The place has a mark in the clip.
- **The interface was unplugged.** The recording ends there and is kept.
- **Evenflow or the computer crashed.** The next start offers the recording back, up to about the last 5 seconds, even if the Project was never saved.
