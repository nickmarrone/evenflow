# Open points of milestone 5

Each has the choices there are and a recommendation. None is decided yet. The spec is written as recommended, and a [ticket](tickets.md) that hangs on one of them waits for it. What is only marked *(proposed)* in the files is not asked here; it can be changed once it can be used.

### Q1

**Shall controller mappings belong to the Project, or to the computer?**

- *Both:* knobs and Slots are mapped in the Project, since they are about its tracks. Play, *Record*, pedals and other commands are mapped once on the computer and work in every Project.
- *Project only:* one place to look, but the pedal has to be mapped anew in every Project, or in a template.
- *Computer only:* set up once, but it cannot point at a certain filter of a certain song.

**Recommended:** both ([MAP-4](01-controllers.md)).

### Q2

**What shall a knob do when it does not stand where the value is?** That happens after every change of Project or bank.

- *Wait:* nothing until the knob passes the value. No jumps on stage, but a knob can seem dead; the screen shows where it stands.
- *Jump:* always alive, with a jump in the sound.
- *Scale:* always alive and without a jump, but the knob's position is not the value's until an end is reached.

**Recommended:** *Wait* as the default, all three for each mapping ([MAP-6](01-controllers.md)).

### Q3

**How far shall Evenflow light up a controller's pads?**

- *Values set by hand:* five values for the states of a Slot, sent back on the pad's own message. It works with whatever lights its pads by note or controller, once set up. No device is known by name.
- *Ready-made for some controllers:* works out of the box for those few, and each is a piece of code to keep up. After 1.0 the scripting API is meant for that.
- *Not at all:* about one ticket less; pads are blind.

**Recommended:** values set by hand ([MAP-13](01-controllers.md)). Which controllers do you have? They decide what is tested first.

### Q4

**Shall a groove work while the clip plays, or be written into the notes?**

- *Live, and written on request:* the notes stay as played, and the amount can be turned while listening. The editor has to show two places for a note.
- *Written only:* simpler, about one ticket less, but trying another groove means undoing the one before.

**Recommended:** live, and written on request ([GRV-3](02-notes-and-grooves.md)).

### Q5

**One tuning for the Project, or one for each track?**

- *Project, with exceptions:* a song is in one tuning, and a drum track or a plugin that has its own can be left out of it.
- *Project only:* less to get wrong, but no way round a plugin that is tuned twice.

**Recommended:** Project, with exceptions ([SCL-3](03-tunings-and-mpe.md)).

### Q6

**Shall MPE go as far as the modular?** Each voice of the pitch and gate device could send Pressure and Slide as voltages.

- *Yes:* a finger on a pad opens a filter in the rack, voice by voice. It needs four outputs for each voice, so the UltraLite carries two such voices.
- *No:* only Bend reaches the modular; about half a ticket less.

**Recommended:** yes ([MPE-7](03-tunings-and-mpe.md)). Do you have an MPE controller to try it with? Without one, *Expression for single notes* could go to the end of the milestone.

### Q7

**Tempo sync: with Ableton's own Link library, or left out?** The outline names Link.

- *With the library:* it is offered under GPL version 2 or later, which goes with our AGPLv3; the ticket checks the licence of the version we take and of what it needs. It works with everything else that speaks Link. One more submodule.
- *An implementation of our own:* no dependency, but the protocol would have to be worked out from their source, and every fault is ours.
- *Left out:* MIDI and CV clocks are there already.

**Recommended:** the library, with an ADR ([SYNC-19](08-sync-places-and-voltages.md)).

### Q8

**What shall a frozen track keep alive?**

- *Volume, pan and Sends:* the sound after the Devices is rendered, and mixing goes on.
- *Nothing:* it saves a little more, but each change of a fader means unfreezing.
- *All after a chosen Device:* freeze a heavy synth and still play its filter. More to show and to explain, about one ticket more.

**Recommended:** volume, pan and Sends ([FRZ-2](06-freeze-and-bounce.md)).

### Q9

**Where shall the browser be?**

- *At the left, closed at first:* sounds are dragged to the right, where the tracks are. It takes width from the Grid while it is open.
- *In the lower area, as a tab:* takes no width, but hides the Chain that a Device is dragged to.
- *A window of its own:* good with two screens, in the way with one.

**Recommended:** at the left ([BRW-1](07-browser.md)). It is drawn, and approved, before it is built.

### Q10

**Shall cue and crossfader come now?** They were put here from milestone 2.

- *Yes:* a second pair of outputs for headphones, and a crossfader. Three tickets with the window. It takes two outputs away from the modular.
- *Cue only:* one ticket less.
- *Neither.*

**Recommended:** yes ([CUE-1](01-controllers.md), [XFD-1](01-controllers.md)).

### Q11

**One milestone in stages, or two?** There are 41 [tickets](tickets.md); milestone 4 had 57.

- *One, in stages:* controllers first, then notes and grooves, effects, freezing, the browser, and expression, tunings and sync.
- *Two:* playing (controllers, cue, places, sync, grooves, notes) now, and the rest as a milestone before 1.0. An earlier end, two acceptances.

**Recommended:** one, in stages.
