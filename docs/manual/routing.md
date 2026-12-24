# Groups, Returns and routing

Without any of this, every track goes to Main. This chapter is about the other ways: tracks mixed together before Main, effects shared by several tracks, and tracks that feed or listen to each other.

![Two tracks in a Group, and a Return with a reverb](pictures/routing.png)

## Groups

A **Group** is a track that holds other tracks and mixes them. Its volume, its effects and its mute then work on all of them.

1. Click the name of the first track, then hold Ctrl and click the others, or hold Shift and click the last one.
2. Press Ctrl+G, or right-click and choose **Group tracks**.

| To | Do this |
| --- | --- |
| Put a track into a Group | Drop it on the middle of the Group's name |
| Take one out | Drag it to where it should stand |
| Hide the tracks of a Group | Click the triangle at its name, or right-click and choose **Fold Group** |
| Undo the Group and keep its tracks | Select it and press Ctrl+Shift+G |
| Add an empty Group | **+ Track > Add Group** |

A Group has no clips of its own. A filled Slot in its column launches that row of its tracks, and the square beside its name stops them all. Deleting a Group deletes what is in it. Groups can hold Groups.

## Returns and Sends

A **Return** is a track for an effect that several tracks share, such as one reverb for the whole song.

1. Choose **+ Track > Add Return**. It stands at the right of the tracks, and every strip gets a **Send** to it.
2. Click the Return's name, and add a reverb to its chain with **+ Device**.
3. On the strip of each track that should have some of it, turn up the Send.

**Post**, beside a Send, means that it follows the volume of the track. Click it for **Pre**: the Send then takes the sound before the volume and pan, so you can pull a track down and leave only its reverb. A muted track sends nothing either way.

A Return has Sends as well, also to itself. Such a loop comes round one audio buffer later each time. Keep it below 0 dB in all, or it grows.

## Solo

A soloed track is heard with everything on its way: its Groups with their effects, and the Returns it sends to, but from those only its own part. Soloing a Return lets you hear what all the tracks send to it.

Ctrl+click on a Return's **S** keeps it from ever being silenced by another track's solo.

## Where a track's sound goes

If the row is hidden, click **Hidden rows** at the left of the strips. The box in a track's strip chooses:

- *Main*, or the Group that the track is in
- a hardware output, by the name it has in the [settings](settings.md#audio), such as a drummer's headphones
- an Audio Track, to work on several tracks in one chain, or to use its strip
- *Sends only*

An output marked *(missing)* is one that this computer's audio device does not have. The track is silent, and is heard again when the output is back.

## Where a track's sound comes from

An Audio Track can take in the sound of another track, beside its own clips. Choose the track in the *Input* row; **Hidden rows** at the left of the strips shows it if it is hidden. The box under it says where the sound is taken:

| | |
| --- | --- |
| Pre fx | The clip or the Instrument alone |
| Post fx | With the chain, but before volume and pan |
| Post | As the track sends it on |

**Mon** switches the input off and on. A choice that would make a loop is listed with the tracks it goes through and cannot be chosen.

### Play through a track

Choose an input of your audio interface as the track's input, and set its monitor to **On**, or arm the track with **Auto**. You then hear yourself through the track's effects. Other tracks do not hold you back, however long their plugins take, and the track's own clips stay in time. If something on your way to the speakers takes long, the strip shows by how much beside the monitor, for example `+20 ms`, and the monitor's menu says what it is.

A recording lies where you played it. If you play ahead to make up for hearing yourself late, tick **Placed as heard** in the monitor's menu: the recording is then later by as much as you heard yourself late.

### Plugins with several outputs

Some Instruments, such as drum machines, have an output for each sound. Click **Outputs...** on the plugin's card, and a part folds out that says which track takes each of them and which are not heard. **Add tracks for outputs** makes an Audio Track for each that has none.

### Notes from another track

Under **Notes in**, at the left of the chain, the box with the ports also lists the other MIDI Tracks: the track then plays what that one plays, for a second sound on the same notes. Under **Notes out** of a track without an Instrument, choose another MIDI Track and a channel, so that several tracks play one plugin.

## Sidechains

A **sidechain** lets a device listen to another track. The usual use is a bass that gets out of the way of the kick:

1. Put a **Compressor** on the bass.
2. On its card, open **Sidechain** with the arrows and choose the kick's track as the **Source**.
3. Lower the **Threshold** until the graph shows the bass turned down on each beat, and set the **Release** to taste.

**Gain** makes the source louder for the device. **Listen** lets you hear what the device hears; click it again when you are done. **Mix** there blends the source with the device's own sound.

The kick drives the compressor even while it is muted or another track is soloed, unless you take it at *Post*. The [filter](effects.md#filter) and the [follower](modulation.md#follower) listen in the same way, and so do plugins that have a sidechain.

## Delay a track

Click **Hidden rows** at the left of the strips and choose *Delays*. The number in a track's strip moves the track by up to 500 ms, later or, with a minus, earlier. Click **ms** for samples. It moves notes to hardware and CV too, which is how you line up a slow synthesizer.
