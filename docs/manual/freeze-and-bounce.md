# Freeze and bounce

Both turn what a track plays into sound. Freezing saves computing power and can be undone at any time. Bouncing makes audio clips that you go on working with.

## Freeze a track

Right-click the name of a track and choose **Freeze**. Evenflow renders its clips, in the Grid and on the Timeline, while the track plays on. The track's menu says how far it is, and cancels it. Then the sound takes the place of the Devices, and its plugins are unloaded.

You can still launch its clips and arrange them on the Timeline, and the fader, pan, Sends and their automation go on working. To change a note or a Device, choose **Unfreeze**: everything is as it was.

![The chain of a frozen track](pictures/frozen.png)

- Select several tracks, or a Group, to freeze them together.
- If you change the tempo, the frozen sound no longer fits. The card **Frozen** in the chain then offers **Freeze again**.
- What comes from other tracks, such as a sidechain, is rendered as it is when only what it needs plays. The card says when that may sound different.
- Notes that you play on a frozen track are not heard.
- A track with a hardware device is rendered in real time, since the gear has to play.

## Bounce clips

Right-click a clip, or the name of a track, and choose **Bounce...**.

| | |
| --- | --- |
| **What** | The clips that are selected, each by itself or all as one |
| **Taken** | *Before effects*, *After effects*, or *After the strip*, with volume and pan in it |
| **Goes** | *To a new track* leaves the old one as it is. *In place* puts the sound where the clips were and takes the Devices away, which turns a MIDI Track into an Audio Track |
| **Tail** | Lets reverbs and delays ring out at the end, or cuts them off |
| **Loop** | For a clip in a Slot: *With the tail of the time before* goes round without a seam, and *The first time round* begins dry |

A bounce is one step of undo.
