# Clip Automation and Clip Modulation

Two kinds of envelope inside a clip. Clip Automation sets a parameter while a clip of the Grid plays. Clip Modulation is a Modulation Source whose curve each clip has for itself.

## What they share

- **CLA-1** A clip in a Slot may have *Clip Automation* for any parameter of its own track that can be automated ([AUT-2](04-automation.md)), Devices, Sends and the track's Modulators included. While the clip plays it sets the Base Value, in the place it has in [AUT-7](04-automation.md).
- **CLA-2** An envelope, of either kind, has its time in the clip: its start is the clip's first tick, and the value heard is the one at the place the clip is at. It goes round with the clip's loop. Or it has a *length of its own*, and then goes round by itself, counted from the start of the clip *(proposed)*. In a clip that is not stretched, places are in seconds.
- **CLA-3** Points, curves and *Hold* are those of a lane ([AUT-3](04-automation.md), [AUT-4](04-automation.md)), and so is the editing ([AUT-12](04-automation.md) to [AUT-18](04-automation.md)). Timing and lining up are as in [AUT-5](04-automation.md) and [AUT-6](04-automation.md).

## Clip Automation

- **CLA-4** From one clip to the next, a parameter goes over in a few milliseconds, to the new clip's envelope if it has one, otherwise to what is next in AUT-7. In a CV output it jumps on the sample of the change. A clip that ends or is stopped lets go of its parameters on that sample.
- **CLA-5** Clips on the Timeline have no Clip Automation, since the lanes do its work there. Where a clip goes from a Slot to the Timeline, by recording ([REC-5](02-grid-and-timeline.md)) or by copying ([TED-19](03-editing.md)), it is written into the lanes of the track over the length of the clip, pass by pass, and what the lanes had there is replaced. Copied from the Timeline to a Slot, a clip takes the automation over its first pass along as Clip Automation, if *Automation follows clips* is on ([TED-17](03-editing.md)) *(proposed)*.
- **CLA-6** A clip copied to another track keeps the Clip Automation of volume, pan, Mute and Sends, and loses that of Devices and Modulators the other track does not have. The status bar says so *(proposed)*.

## Clip Modulation

- **CLM-1** An Audio Track or MIDI Track may have Sources of the kind *Clip Modulation*, up to 8 *(proposed)*, listed with its others ([UI-90](../look/04-modulation.md)). Each has a name, a colour and a tag with the letter C, such as C1 ([MOD-23](../look/04-modulation.md)). Each clip of the track, in a Slot or on the Timeline, may have a curve for each of them, from −100 % to +100 % ([Q3](open-points.md#q3)).
- **CLM-2** It is mapped once, for the track, like any Source: to anything in the Project, as an Offset or a Range, with a strength, a curve and a cable ([MOD-10](../m1/09-modulation.md), [MOD-11](../m1/09-modulation.md)). The mapping stays when the clips change. It is bipolar and has one value for all notes.
- **CLM-3** While the clip that plays has a curve for it, the Source puts that out. Otherwise it puts out 0. From one to the other it goes in a few milliseconds.
- **CLM-4** The curves go with a clip that is moved, copied, split or recorded. On another track they go, in their order, to the Clip Modulation Sources there, and those that are missing are added, without mappings *(proposed)*.
- **CLM-5** Removing the Source removes its mappings ([MOD-12](../m1/09-modulation.md)) and its curves in all clips, as one undo step.
