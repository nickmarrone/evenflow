# Groups, Returns, Sends and routing

This adds to [Tracks and mixer](../m1/05-tracks-and-mixer.md).

## Groups

- **GRP-1** A Group is a track that contains other tracks and sums their output ([SIG-4](../m1/01-engine-and-audio-io.md)). It holds Audio Tracks, MIDI Tracks and other Groups, to any depth; never a Return or Main.
- **GRP-2** *Group* puts the selected tracks into a new Group where the first of them was. Tracks can be dragged into and out of a Group. *Ungroup* puts the tracks back in its place and removes the Group with its chain, strip and Modulators. Deleting a Group deletes what it contains. Each is one undo step. Ctrl (Cmd on macOS) or Shift with a click on track headers selects several tracks, which are then grouped, dragged, copied and deleted together. A track dropped on the middle of a Group's header goes into that Group after what is there; dropped at the edge of a column it goes beside that one, in the same Group, or first in a Group at the right edge of its header; dropped past the last column it goes into no Group *(proposed)*.
- **GRP-3** A Group has a strip like any track's, a chain of audio effects, Sends, an output, and may have Modulators. It has no Instrument, no input and no clips.
- **GRP-4** A new track in a Group goes to the Group, and one moved out of it goes to what contains it now, unless the user had chosen another output (TRK-20).
- **GRP-5** A Group can be folded, which hides its tracks and shows only the Group. Folding is saved with the Project, is not an undo step, and changes nothing that is heard *(proposed)*. What is selected in it gives way to the Group, and a track dropped after it goes after what it holds *(proposed)*.
- **GRP-6** A Group's Slot in a Scene stands for the Slots of its tracks in that row. It shows whether any is filled, playing or pending, and how many clips there are *(proposed)*. Launching it launches those Slots together as the Scene would, empty ones included ([GRID-10](../m1/02-transport-and-grid.md), [GRID-40](01-launching.md)), on the same sample; where none is filled it so stops the tracks, and it can be launched for that. A Group's stop control stops all its tracks.
- **GRP-7** Duplicating a Group copies everything in it, with the mappings among its tracks pointing at the copies, as [MOD-11](../m1/09-modulation.md) has it for a track.

## Returns and Sends

- **SEND-1** A Return is a track fed only by Sends. It has a chain of audio effects, a strip, Sends, an output and Modulators; it has no clips and no Slots. Returns stand between the tracks and Main, in an order the user chooses, and cannot be in a Group. A track dropped on a Return's column goes after the last track, and a Return dropped among the tracks stays where it is *(proposed)*.
- **SEND-2** Every Audio Track, MIDI Track, Group and Return has one Send to each Return. Adding a Return adds a Send to every track, and deleting one removes them, as one undo step.
- **SEND-3** A Send has a *level* from −inf to 0 dB, default −inf *(proposed)*. The level is a Destination, with the travel of a volume fader scaled to end at 0 dB ([MIX-8](../m1/05-tracks-and-mixer.md)).
- **SEND-4** Each Send is *post-fader* (default) or *pre-fader*. Post-fader takes the signal after the track's volume and pan, pre-fader after its chain and before both.
- **SEND-5** A track that is muted, or silent because another is soloed, sends nothing, pre-fader or post-fader *(proposed)*.
- **SEND-6** A Return may send to another Return, to an earlier one or to itself. Where Sends close a loop, the signal goes round it one audio block later, at the Send that closes it. Which one that is depends only on the order of the Returns, not on when they were made *(proposed)*. A Send can also close a loop through an Audio Track that takes in what the Return goes to; of several such Sends, the one that closes it is the last in the order of the tracks *(proposed)*.
- **SEND-7** A Send at −inf that nothing modulates costs nothing, and closes no loop.
- **SIG-5** A device or a loop that puts out something that is not a number, or is infinite, has that block replaced by silence, is reset, and is named in the status area *(proposed)*. A loop counts as infinite above 300 dB, which only one that grows without end reaches, and everything its sound goes on to, up to Main, is reset with it, so that nothing of it is heard later *(proposed)*. Other finite levels are never limited ([SIG-2](../m1/01-engine-and-audio-io.md)). Such samples in an audio file are read as silence *(proposed)*.
- **SIG-6** *Clear sound*, in the right-click menu of a track, a Group, a Return and Main, empties the effects and plugins of its own chain, an Instrument's sounding notes included. Its sound fades out and in again, in at most 20 ms in all beyond one buffer, and its clip plays on where it is. No setting changes, *Freeze* included, and no other track does: a Group's tracks and the Returns a track sends to keep what sounds in them *(proposed)*.

## Solo

- **MIX-10** With Groups, Returns and routing, a soloed track stays audible all the way to the speakers. While anything is soloed, what is heard is:
  - every soloed track;
  - every track on the way from a soloed one to its hardware output or Main: the Groups around it, the tracks it goes to, the Returns it sends to;
  - if a Group is soloed, every track in it;
  - if a Return is soloed, every track that sends to it, through those Sends only.
- **MIX-11** A Return or a Group heard only because it is on the way carries only what comes from the soloed tracks. This holds too where it goes on to a soloed Return: that Return gets from it only what comes from the soloed tracks *(proposed)*. An Audio Track that is only on the way from a soloed one is heard without its clip *(proposed)*.
- **MIX-12** Soloing never changes a sidechain: a track that is silent because another is soloed still drives the effects that listen to it (SIDE-4). Muting does not change one either unless it listens after the strip *(proposed)*.
- **MIX-13** A modified click on a Return's solo makes it *solo safe*: it is never silenced by another track's solo. Off by default; saved with the Project *(proposed)*. It goes on putting out what it still holds, such as the rest of an echo, and what solo-safe Returns send to each other; a track silent because another is soloed sends nothing to it (SEND-5) *(proposed)*.

## Where a track's audio goes

- **TRK-20** Each track has an *output*, one of:
  - *Main*, or the Group it is in (default);
  - a hardware output of the audio device, mono or stereo, by the name the user gave it ([IO-4](../m1/01-engine-and-audio-io.md));
  - an Audio Track, whose input it then joins (TRK-23);
  - *Sends only*: nothing but its Sends is heard.
- **TRK-21** A hardware output may be shared: what goes to it is summed. CV outputs are not offered ([CV-1](../m1/07-cv-and-sync.md)). A mono output gets the sum of both sides at −6 dB *(proposed)*.
- **TRK-22** The Project remembers a hardware output by its name. If the device has none of that name, the track is silent, its output is shown as missing, and the choice is kept for when it is back *(proposed)*.

## Where a track's audio comes from

- **TRK-23** An Audio Track may have an *input*: another track, at a tap point, or an extra output of a plugin (PLG-60). The tracks whose output it is are added to it. The input runs through the track's chain together with the track's clip. When the track it takes is deleted, it takes none; the tracks whose output was a deleted Audio Track go to Main or their Group again, or to their Sends only where that would close a loop *(proposed)*.
- **TRK-24** The tap points of a track are: *before effects* (an Audio Track's clip and input; a MIDI Track's Instrument), *after effects* (after the chain, before volume and pan; default) and *after the strip* (what the track sends on). Taking a signal at a tap point changes nothing for the track it is taken from. A Group's or Return's sound *before effects* is what it takes in *(proposed)*. A mute is heard only after the strip, as with a sidechain (MIX-12); solo applies at every tap point, as to a Send (SEND-5) *(proposed)*.
- **TRK-25** An Audio Track's input has a monitor switch, on by default. While it is off the input is not heard *(proposed)*, nor are the tracks whose output it is *(proposed)*. Hardware inputs and recording come in milestone 4. *From milestone 4: the monitor has three states ([TRK-34](../m4/01-inputs-and-monitoring.md)).*
- **TRK-26** A MIDI Track may take its notes from another MIDI Track, before or after that track's MIDI effects, and may send its notes to the Instrument of another MIDI Track on a channel from 1 to 16. The second is how several tracks play one multi-timbral plugin.
  - *Detail (proposed): taking.* The notes are the ones that track plays, from its clips and its own input, on the same samples and whatever its mute or output. They join the track's own clips. *Auto* (TRK-11) always hears a track that is taken; *Off* does not. There is no channel to choose, and the choice of before or after MIDI effects comes with the MIDI effects.
  - *Detail (proposed): sending.* The tracks offered are the other MIDI Tracks with a plugin as their Instrument; a pitch and gate device ([CV-10](../m1/07-cv-and-sync.md)) can take a track's notes instead. A track that has an Instrument plays only that. The target's own notes are on channel 1. If the target loses its Instrument, the track is silent until it has one again. A pitch that two tracks play on one channel sounds once, and ends with the last of them. While a track that sends to it is soloed (MIX-10), the whole Instrument is heard.
  - *Detail (proposed): held notes* get their note-off at once when the routing changes. When the track at the other end is deleted, the input goes back to all ports and the output to nowhere.
- **TRK-27** An input or output that would close a loop is not offered, and says why: it is listed with the tracks that the loop would go through, and cannot be chosen *(proposed)*. Only Sends (SEND-6) and sidechains (SIDE-5) may close loops *(proposed)*.

## Plugins with several outputs

- **PLG-60** Where a plugin has more than one audio output, the first goes on through its own track, and each further one can be chosen as the input of an Audio Track, by the name the plugin gives it.
  - *Detail (proposed).* It is listed after the plugin's track, as `<track>: <output>`, and an output without a name goes by its place, such as `Output 3`. It has no tap point: it is taken as the plugin gives it, before the rest of the chain, so the volume and mute of the plugin's track do not change it. Deleting or replacing the plugin sets the input to none. The outputs of a plugin on Main are not offered, as they would close a loop (TRK-27). A plugin can have up to 32 further outputs.
- **PLG-61** *Add tracks for outputs* adds an Audio Track for each further output that has none, named after the output, below the plugin's track, as one undo step.
  - *Detail (proposed).* In the Grid, below means after it. The new tracks go into the Group the plugin's track is in.
- **PLG-62** An output that no track takes is not heard, and the plugin's menu shows how many there are.

## Sidechains

- **SIDE-1** A device or Modulator that listens to a second signal has a *sidechain* section: the compressor, the filter's envelope, the follower ([FOL-1](04-modulators.md)), and any plugin with a sidechain input.
- **SIDE-2** The *source* is none (default), in which case a built-in device listens to its own input, or any track at any tap point of TRK-24.
- **SIDE-3** *Gain* is −inf to +24 dB, default 0 dB. *Mix* is 0–100 %, default 100 %: how much of what the device listens to is the source, the rest being its own input. A plugin has no mix, as it decides itself what to do with its sidechain *(proposed)*.
  - *Detail (proposed).* A VST3 plugin is told that it has a sidechain by being switched off and on again, so setting its source, or setting it to none, can silence it for a moment.
- **SIDE-4** *Listen* plays what the device listens to in place of its output, for setting it up. It is on for one device at a time in the Project, is not saved, and is not an undo step.
  - *Detail (proposed).* It can be switched on only where there is a source, goes off when the source is set to none, and does nothing while the device is off.
- **SIDE-5** The source arrives in time with the signal it acts on ([LAT-1](../m1/01-engine-and-audio-io.md)). Where a sidechain closes a loop, it is one audio block late, and is shown as such.
  - *Detail (proposed).* A device that listens to its own track before the effects closes no loop, unless an Instrument makes that sound.
- **SIDE-6** Deleting the source track sets the source to none; undo brings both back.
  - *Detail (proposed).* Duplicating tracks together makes the copies listen to the copies; a track copied alone listens to what the original does.

## Timing

- **TRK-30** Each track has a *delay* from −500 to +500 ms, or the same as a number of samples, default 0 *(proposed)*. It moves everything the track sends out, audio, notes to hardware and CV alike. A negative one makes the track early by delaying all the others, which adds to the total latency shown in the settings ([LAT-3](../m1/01-engine-and-audio-io.md)).
  - *Detail (proposed).* In samples the limit is 500 ms at the audio device's rate, and a delay keeps its unit when the rate changes. The delay also moves what the track sends to Returns, to another track's input and to a sidechain, but a Device on the track itself hears its own track at once. Notes a shrunk or deleted delay still holds are sent out at once, each track's in their order. A changed delay makes the track's CV jump, as any change of latency does ([LAT-2](../m1/01-engine-and-audio-io.md)). The strips show the delays when asked, under the outputs.
- **LAT-4** Compensation covers every path of this file: Groups, Returns, Sends, sidechains, tap points, a track's own hardware outputs, and the parallel Layers of a Stack. Two copies of one signal that go different ways to Main arrive on the same sample. Only a path that closes a loop is left as late as its loop makes it.
  - *Detail (proposed).* A Return, like Main, waits for the latest sound that goes into it. A Send's level, and the track's volume, pan and mute on the way through a Send, are modulated in time with the sound that the Send brings ([MOD-14](../m1/09-modulation.md)), which can be at another time than on the track's way to its output. A Send turned up from -inf fades in once its sound has come through what it waits for.
- **LAT-5** The delay in a loop of Sends is one block of the audio device, so its length depends on the buffer size. It never depends on the number of cores or on the order in which tracks were rendered.

## Decided in review

1. **Pre- or post-fader per Send or per Return** (SEND-4). *Decided:* per Send. Per Return is simpler to look at, but makes a headphone mix and an effect need separate Returns even for one track.
2. **Muting and pre-fader Sends** (SEND-5). Some mixers keep them open, for headphone mixes. *Decided:* as written; a mute that leaves the reverb of a track running surprises more people than it helps, and cue outputs come later.
3. **Loops outside Sends and sidechains** (TRK-27). *Decided:* not offered; a loop is hardly ever meant there, and Sends can make any that is.
4. **The length of the delay in a loop** (LAT-5). It could be fixed, so that feedback sounds the same at each buffer size. *Decided:* one block, as [ADR 0010](../../adr/0010-modulation-offset-and-range.md) has it for modulation. The delay effect's own feedback ([DLY-4](06-effects.md)) is exact, and is the better tool where the time matters.
5. **Cue output and crossfader** stay after this milestone, as in the outline. *Decided:* milestone 5, with MIDI mapping.
