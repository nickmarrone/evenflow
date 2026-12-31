# Freeze and bounce

- **FRZ-1** *Freeze* renders a track with its Devices and plays that sound in their place, so that they cost no CPU and no plugin has to run. It can be undone at any time with *Unfreeze*, and nothing of the track is lost.
- **FRZ-2** What is rendered is the sound after the chain and before volume, pan and Sends ([Q8](open-points.md#q8)), of every clip of the track: those in Slots each with its loop and its tail, and the Timeline from start to end. The strip, its automation and the Sends go on working.
- **FRZ-3** A frozen track plays as it did: launched, looped, located and stopped alike, in time to the sample. A looped clip is rendered twice round, so that tails run into the loop as they did. The first pass and the ones after it are therefore kept apart.
- **FRZ-4** While frozen, clips can be launched, moved, copied and cut on the Timeline, and Devices, notes and Stretch settings cannot be changed; what is refused says so and offers *Unfreeze*.
- **FRZ-5** The tempo may be changed: sound rendered at another tempo is stretched as Smooth is, and the track says that it is not as it was. *Freeze again* renders it at the new one.
- **FRZ-6** What comes from outside the track and changes its Devices, such as modulation from another track or a sidechain, is rendered as it is when only what it needs plays from the start. The window says that such a track may sound different, and why. A random value is as [NEXT-14](../m2/01-launching.md) has it.
- **FRZ-7** Rendering goes on in the background, at a lower priority than playing, with progress and *Cancel*, and the track plays as before until it is done. Several tracks, or a Group with all that is in it, are frozen in one go.
- **FRZ-8** A track with a Hardware Device ([HWD-1](../m4/06-hardware-devices.md)) is frozen in real time, as an export through hardware is ([EXP-18](../m4/06-hardware-devices.md)).
- **FRZ-9** The rendered files are in the Project's folder, in 32-bit floating point, are left out of *Remove unused files* while in use, and are made again if they are missing. Freezing is an undo step; plugins of a frozen track are unloaded, with their state kept.
- **BNC-1** *Bounce* makes audio clips of clips: *To a new track* leaves the track as it is, and *In place* puts them where the clips were, with the Devices gone, as one undo step.
- **BNC-2** It takes the selected clips or the time selection, each clip by itself or all as one, *before effects*, *after effects* (default) or *after the strip* ([TRK-24](../m2/02-routing.md)), with the tail or cut at the end.
- **BNC-3** The new clip has Anchors so that it plays its file directly at the tempo it was made at ([TED-9](../m3/03-editing.md)). A bounce sounds as the export of the same track does, bit for bit before dither.
- **BNC-4** Bouncing a clip in a Slot keeps its loop: what comes after the first pass is what is rendered, unless the user asks for the first.
