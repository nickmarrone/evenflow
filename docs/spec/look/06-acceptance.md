# Acceptance

## Tests

- **TEST-10** The parts the window is made of are compared with the approved sheet of [every state](../../design/states-5-every-state.png), by eye. A test measures the contrast of each state's colours (UI-60, UI-62), and one that every two states of a kind can be told apart in grey (UI-61).
- **TEST-11** A window test works every row of the [list of controls](../../../tests/ui/controls.md) without the mouse, and a test fails when a control has no name for screen readers.
- **TEST-12** The performance targets PERF-1 to PERF-7 hold with the new window open, in both layouts and with Patch view on, and the window keeps to UI-23.

## Scenarios

24. **A set in Perform.** A person plays a set of several Scenes in Perform on a 13-inch screen: launches, Next Actions, Mute and Solo, chosen controls, a frozen reverb and a delay above 100 % cleared from *Still sounding*, and a control taken over and released. With Lock on nothing is changed by accident.
25. **A track in Build.** A person builds a track in Build at that size, from an empty Project: tracks, clips, a Stack, a sidechain, Modulators mapped with *Map* and with cables, and finds every one of them again with Ctrl+F.
26. **Two problems at once.** A plugin crashes while a file is missing: both are in the list, the crash first, each is dealt with from there, and the sound of the other tracks never stops.
27. **From one layout to the other.** While clips play, a launch waits and a control is held, the layout is changed back and forth: the sound is the same, to the sample, as without *(proposed)*.
28. **An older Project.** A Project from milestone 2 opens, sounds as before, and gets its tags; saved and opened again it has the same ones.
