# Automation

Automation sets the Base Value of a parameter over the time of the Timeline. This adds to [Modulation](../m1/09-modulation.md) and to [taking over](../look/04-modulation.md).

## Lanes

- **AUT-1** A *lane* holds the automation of one Destination: points, each at a tick, with a value in the Destination's own units. A Destination has at most one. Its lane is listed at the track, Group or Return it is on, or at Main, which also has those of the Project's own Modulators.
- **AUT-2** Every Destination can be automated: volume, pan, Mute, Send levels, the settings of Devices, plugin parameters, the strips and the Layer Selector of Stacks, Macros, the settings of Modulators, the strength of an Amount, and the level of a CV output device. Not automated are the pitch of a CV voice, which has no value of its own ([CV-17](../m1/07-cv-and-sync.md)), and what is no Destination, such as Solo ([MIX-6](../m1/05-tracks-and-mixer.md)), the on/off switch of a Device, the compressor's *Look Ahead* ([FX-2](../m2/06-effects.md)) and the properties of clips.
- **MIX-14** Main's volume is a Destination like a track's ([MIX-8](../m1/05-tracks-and-mixer.md)), so it can be modulated and automated.
- **AUT-3** Between two points the value goes evenly along the Destination's travel, as a Range mapping does ([MOD-3](../m1/09-modulation.md)), bent by a curve of the first point from −100 % to +100 % ([MOD-4](../m1/09-modulation.md)), default 0. Or it *holds*: it stays at the first point's value until the second. A Destination with discrete values always holds.
- **AUT-4** Before the first point the value is that of the first, after the last that of the last. Two points at one tick are a jump: the first counts up to it, the second from it on. There are never three.

## How it is heard

- **AUT-5** On the first sample at or after a point's tick the value is the point's, and between points it moves sample by sample ([RT-5](../m1/01-engine-and-audio-io.md)). It is lined up with the sound at the Destination as a synced LFO is ([MOD-14](../m1/09-modulation.md)), whatever latency is compensated. A jump of the value is gone over in a few milliseconds, except in a CV output, which jumps ([CV-5](../m1/07-cv-and-sync.md)).
- **AUT-6** A plugin's parameter gets its automation as changes of the parameter, sample-accurately and at least every 32 samples while it moves ([PLG-23](../m1/06-plugins.md)). Evenflow keeps the parameter's own value meanwhile, and the state it saves has that value, so playing a Project does not change its files.
- **AUT-7** The Base Value of a Destination comes from the first of these that it has:

  1. the hand, while the control is taken over (MOD-26);
  2. its Range mapping;
  3. the Clip Automation of the Grid clip its track plays ([CLA-1](05-clip-envelopes.md));
  4. its lane, while that counts (AUT-9);
  5. its control.

  The Offsets are then added, whichever it is ([MOD-1](../m1/09-modulation.md)).
- **AUT-8** A lane whose Destination has a Range mapping is kept and does nothing, and says so. It counts again when the mapping is gone. To automate such a parameter, the user automates the Source: a Macro has a lane like any parameter.
- **AUT-9** The lanes of a track count while the track is with the Timeline, whether the transport plays or stands. While it is with the Grid they rest, and its parameters are at the values of their controls: moving one then is an edit like any other, not a taking over. The lanes of Groups, Returns and Main always count. A lane that starts or stops counting is gone over to in a few milliseconds ([Q1](open-points.md#q1)).
- **AUT-10** The control of an automated parameter shows the value of the lane and moves with it. It keeps the value it had before, its own, which counts wherever the lane does not. When the first point is made, the lane gets that value, so making it changes nothing that is heard.

## Taking over

- **MOD-26** A control that automation drives, from a lane or from Clip Automation, is taken over by moving it, as one that a Range drives is ([MOD-24](../look/04-modulation.md)): without a jump, with Offsets going on, until *Release* or *Release all*. It then goes to the value due at that moment in about 50 ms. It is not saved and not an undo step ([MOD-25](../look/04-modulation.md)).
- **MOD-27** A control stays held through a stop, a locate, a return of the loop, a launch and a change between Grid and Timeline. Editing its lane does not release it. Removing its lane does, if nothing else drives it: the hand's value goes, and the control's own counts.

## Making and editing

- **AUT-11** *Show automation*, in the right-click menu of every control that can be automated, opens its lane. A lane without points does nothing and is not saved. For a plugin's parameter, the Touched Parameter's lane can be opened too ([PLG-21](../m1/06-plugins.md)).
- **AUT-12** A double-click adds a point where it is, or deletes the point that is there. Points are selected as notes are ([MID-22](../m1/04-midi-clips.md)) and moved by dragging or with the arrows, in time by the grid and in value, together. Shift makes the value ten times finer. A point's tick and value can be typed. Points that are moved over others take their place.
- **AUT-13** Dragging a line between two points up or down with Alt held bends it, and a double-click with Alt makes it straight *(proposed)*. The menu of a point switches *Hold*.
- **AUT-14** *Draw* is a mode in which dragging writes the lane: with snapping on, one held value for each step of the grid; with it off, a line that follows the hand, simplified as in AUT-17. One stroke is one undo step.
- **AUT-15** *Insert shape* fills the time selection of a lane with a line, a sine, a triangle, a ramp up, a ramp down or a square, with a chosen number of cycles, between the lowest and the highest value selected, or the whole range if there is none *(proposed)*.
- **AUT-16** The points in a time selection can be stretched in time by its sides, scaled in value by its upper and lower edge, and skewed by its corners, which raises or lowers one end more than the other. All of it is along the Destination's travel.
- **AUT-17** *Simplify* removes points as long as the line stays within 1 % of the Destination's travel from what it was, or another tolerance the user sets *(proposed)*.
- **AUT-18** Points are copied from one lane to another: values as they are where the units and ranges are the same, otherwise by their place on the travel.
- **AUT-19** Deleting the automation of a parameter leaves it at its control's own value, as removing a Range mapping does ([MOD-5](../m1/09-modulation.md)) ([Q9](open-points.md#q9)).
- **AUT-20** A lane belongs to its Destination. It goes with a Device or a Stack that is moved, is copied with a track, Device, Stack or Modulator that is copied, and is removed with it. Undo brings it back.
