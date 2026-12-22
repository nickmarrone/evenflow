# Stacks, Layers and Macros

A Stack holds parallel chains, its Layers, and is used in a chain as one item.

## Stacks

- **STK-1** There are two kinds. An *Instrument Stack* stands where an Instrument does: each Layer has MIDI effects, at most one Instrument, and audio effects, as a MIDI Track's chain does ([TRK-1](../m1/05-tracks-and-mixer.md)). An *Effect Stack* stands where an audio effect does, on any track, Group, Return or Main, and its Layers hold audio effects only. CV devices can sit in either kind, but not on Main ([MIX-7](../m1/05-tracks-and-mixer.md)). The pitch and gate device goes in the Instrument's place of a Layer of an Instrument Stack *(proposed)*. Notes that another track sends to a track with an Instrument Stack ([TRK-26](02-routing.md)) play the plugin Instruments of all its Layers *(proposed)*.
- **STK-2** *Stack these* turns the selected neighbouring devices of a chain into a Stack with one Layer that holds them. The sound and every mapping stay as they were. *Unstack* puts the devices of a Stack with one Layer back into the chain; with several Layers it is not offered *(proposed)*. Clicking a device selects it, and Shift-clicking another selects all from the one to the other *(proposed)*. Effects stacked together with an Instrument become part of what stands in the Instrument's place, so a tap before the track's effects ([TRK-24](02-routing.md)) then has them too *(proposed)*.
- **STK-3** A Stack goes wherever a device does: it can be moved, copied, switched off ([TRK-3](../m1/05-tracks-and-mixer.md)) and removed, and has a name and a colour. A Layer may hold further Stacks, to any depth.
- **STK-4** The Layers of a Stack process the same input side by side, may run on different cores ([RT-3](../m1/01-engine-and-audio-io.md)), and their outputs are summed ([SIG-4](../m1/01-engine-and-audio-io.md)). They are lined up with each other when their latencies differ ([LAT-4](02-routing.md)).
- **STK-5** Layers can be added, removed, duplicated, reordered, named and coloured. Adding a Layer to an Effect Stack adds an empty one, which passes its input through unchanged; that is also how to blend an effect with the dry sound. A Layer without an Instrument in an Instrument Stack is silent. A Stack with no Layers at all passes its input through, and an Instrument Stack without Layers is silent *(proposed)*.

## Layer strips

- **STK-10** Each Layer has volume, pan, mute, solo and a meter, with the ranges and rules of a track's ([MIX-1](../m1/05-tracks-and-mixer.md) to [MIX-8](../m1/05-tracks-and-mixer.md)), except that a Layer's pan is a balance: at the centre both sides pass at unity, so that a Layer at its defaults leaves the sound as it was (STK-2, STK-5), and towards one side the other falls along the pan law's curve to silence at the end *(proposed)*. Volume, pan and mute are Destinations.
- **STK-11** Soloing a Layer silences the others in its own Stack and nothing else.

## Which Layers play

- **STK-20** Each Layer of an Instrument Stack has a *key zone* and a *velocity zone*: a lowest and a highest note number, and a lowest and a highest velocity, both included. The whole range by default. A note goes to every Layer whose zones it is in.
- **STK-21** Each side of a zone may have a *fade*, inside the zone, over which the velocity passed on rises from 1 to the note's own, for crossing from one Layer to the next. Default none *(proposed)*.
- **STK-22** Every Stack has a *Layer Selector*, a whole number from 0 to 127, default 0, and each Layer a *selector zone* with fades, the whole range by default. A Layer plays while the selector is in its zone. The selector is a Destination, so a Macro or any other Source can move through the Layers.
  - *Detail (proposed).* Modulation that lands between two whole numbers goes to the nearest.
- **STK-23** In an Instrument Stack, the selector and the zones decide where a note goes when it starts. A note already sounding plays to its end where it started, and its note-off always goes there too.
  - *Detail (proposed).* The selector counts where it is on the note's own sample, modulation included, so that a sequencer can pick the Layer for a note on the same beat. Only where the selector is moved by something the note itself makes, such as the pitch voltage of a device in that Layer, does it count where it was a block earlier. A fade of the selector zone lowers the note's velocity as the other zones' fades do.
- **STK-24** In an Effect Stack, the selector opens and closes the input of each Layer, with the fade as its level, in a few milliseconds and without a click; a Layer that closes rings out *(proposed)*.
- **STK-25** A Layer whose input is closed and which has rung out uses no CPU ([SIG-3](../m1/01-engine-and-audio-io.md)).
  - *Detail (proposed).* Evenflow's own effects know when they have rung out ([FX-5](06-effects.md)). Plugins do not say, so a Layer with a plugin has rung out once all it puts out has stayed below −120 dBFS for 5 seconds. In an Instrument Stack a Layer counts as closed while the selector is outside its zone, and does not rest while a note of it still sounds.
- **STK-26** *Spread selector zones* gives each Layer an equal part of the range, in order, as one undo step *(proposed)*. Fades are taken away; with more Layers than values, neighbours share one.

## Macros

- **MAC-1** A Stack has Macros: controls that are unipolar Modulation Sources, from 0 to 100 %. A new Stack has 8, and can have 0 to 16 *(proposed)*.
- **MAC-2** A Macro has a name, a colour, a value and a default value. Its name is by default that of the first Destination mapped to it.
  - *Detail (proposed).* Until then it is called by its place, such as *Macro 1*. A name taken away again gives way to that of the first mapping. *Set default* makes the value it has now the default.
- **MAC-3** Mapping a Macro works as mapping any Source does ([MOD-10](../m1/09-modulation.md)), and makes a Range mapping over the Destination's whole range. If the Macro had no mappings yet, it moves to where the Destination's value stays as it is *(proposed)*.
  - *Detail (proposed).* A Macro that a Range mapping drives stays where that puts it. A Macro cannot be mapped to itself.
- **MAC-4** A Macro's value is itself a Destination: a Modulator can move it, and a Macro of an outer Stack can drive one of an inner Stack.
- **MAC-5** Moving a Macro moves what it drives within the same block, sample by sample and without steps, as a control does.
- **MAC-6** Macros are shown with their Stack, and on the track's strip area when the Stack is the first one of its track's chain *(proposed)*.
  - *Detail (proposed).* With their Stack they are listed among the Sources of the detail area, while a Layer of the Stack is shown together with those of the Stacks around it, or else while the track's own chain is shown. A track's strip has only the Macros that move something, and like its other rows these can be hidden for all strips at once ([UI-31](07-project-ui-and-performance.md)).

## Modulators in Stacks

- **STK-30** A Stack may have Modulators of its own ([MOD-17](04-modulators.md)). They go with it when it is moved, copied, saved as a preset or removed.
  - *Detail (proposed).* They are listed where the Stack's Macros are ([MAC-6](#macros)), and one gets there with *Move to* ([MOD-18](04-modulators.md)). What such a Modulator calls its own track is the one the Stack is on. *Unstack* leaves them on the track, or in the Stack around, with their mappings; the Macros go.
- **STK-31** Macros and Modulators of a Stack may drive anything in the Project, as any Source may ([MOD-11](../m1/09-modulation.md)). Copying a Stack copies the mappings that stay inside it, to the copies; mappings from it to the outside are not copied, so that a copy never moves something else's controls *(proposed)*.
  - *Detail (proposed).* Mappings from the outside into it are copied, from the same Source, as a copied track's are. An Instrument Stack is copied with its track or the Layer around it, as a chain has one Instrument.

## Decided in review

1. **Number of Macros** (MAC-1). *Decided:* 8 by default and at most 16; more than fit on a controller are better split over inner Stacks.
2. **Where a new Macro mapping starts** (MAC-3). *Decided:* as written, so mapping never changes the sound. The second Destination of a Macro has to jump, since the Macro already has a value; the jump is undoable.
3. **Saving several settings of all Macros and moving between them.** Not in the outline. *Decided:* not now; the A/B states of [DEV-1](05-devices-and-presets.md) cover the need to compare two.
