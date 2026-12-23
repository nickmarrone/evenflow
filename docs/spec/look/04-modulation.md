# Sources, Patch view and taking over

## Sources

- **UI-90** The left panel lists the Modulation Sources in three groups that fold: *This track*, for the selected track and the Stacks in its chain; *Notes and voices*, on a track that has them; and *Project*. Each has its tag, name, a picture of its output and the number of its mappings. *+ Add* over a group adds a Modulator to it.
- **MOD-23** Each Modulator and Macro has a *tag*, a letter for its kind and a number, such as L1 or E2: L an LFO, E an envelope, Q a step sequencer, F a follower, R a random Modulator, M a Macro. Tags are unique in the Project, saved with it, and stay as they are when the Source is moved or renamed or another is removed. A new Source, and the copy of one, gets the lowest number its kind has free *(proposed)*. A new Modulator is named after its tag: *LFO 2* for L2, or *Project LFO 2* among those of the Project. The copy of one that still has that name is named after its own tag; a name the user gave stays. The velocity, pitch and random value of a note are N1, N2 and N3 on every track.
- **UI-91** The Source tab has all settings of the selected Source at the left, with its moving display ([UI-34](../m2/07-project-ui-and-performance.md)), and all its mappings at the right, with what [UI-5](../m1/10-ui.md) and [UI-37](../m2/07-project-ui-and-performance.md) ask for.
- **UI-92** A control that is mapped shows the Source's tag in its colour, an Offset as hatching from the Base Value to where it reaches, and a Range as a band with a hollow handle. With several mappings it shows the first tag and how many more there are; a click on the tag lists them all, and each leads to its Source.
- **UI-93** *Map* waits for a Destination: every control that can be one then has a frame in the Source's colour and a plus, on strips, cards, Layers, Sources and mappings. A click on one maps it. *Cancel mapping* or Esc ends the wait.

## Patch view

- **UI-94** *Patch view* shows a jack at every Source and every Destination in sight, and the mappings as cables between them, in both layouts. Only the cables of the selected Source are shown, or those of all Sources, by a switch; then the selected one's are stronger. A slider sets the opacity of the cables. The plugs keep full strength at any opacity and have the tag of their Source, so that they still say what is connected.
- **UI-95** A cable hangs from its two plugs under its own weight, as in a rack: the further apart they are, the lower it sags. It follows at once when either end moves, as in scrolling. A cable in the hand hangs from the pointer in the same way.
- **UI-96** Dragging from a jack of a Source to one of a Destination, or the other way round *(proposed)*, maps them as *Map* does ([MOD-10](../m1/09-modulation.md)). While dragging, the jacks it can go to have a ring. Dragging a plug off its Destination and letting go where there is no jack removes the mapping; on another jack, it moves the mapping there with its settings. Each is one undo step. Several mappings on one Destination have one plug, with the first tag and a count; dragging it off asks which one *(proposed)*.
- **UI-97** A cable to a Destination that is not in sight ends in a label beside the tabs of the lower area, with its name; a click goes there. Everything Patch view does can also be done without it, from the keyboard.

## Taking over

- **MOD-24** A control that a Range drives is taken over by moving it, with the mouse, the keyboard, the wheel or a typed value. It starts from the value it has at that moment, without a jump, and that mapping does nothing to it until it is released. Offsets on it go on. The control shows clearly that it is held, with the Range as a dashed outline.
- **MOD-25** *Release* on the control, or *Release all*, gives it back to its Range: the value goes there in about 50 ms, so without a click. What is held is not saved and not an undo step, and neither are the values set meanwhile; a control stays held when the transport stops, and is released when the Project is closed or the mapping removed *(proposed)*. The same goes for automation from milestone 3 on ([MOD-26](../m3/04-automation.md)).
