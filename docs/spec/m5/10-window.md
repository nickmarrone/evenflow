# The window

This adds to [the new look](../look/README.md) and to the windows of [milestone 3](../m3/09-window.md) and [milestone 4](../m4/09-window.md), whose rules hold here too. It needs drawings, approved as those before were, before it is built.

- **UI-158** *Map controllers* is a switch in the transport bar. While it is on, everything that can be mapped is tinted and shows what moves it. The list of mappings is a tab of the lower area.
- **UI-159** A control that waits to be picked up ([MAP-8](01-controllers.md)) shows the hardware's position as a second, thinner mark, which differs in shape and not by colour alone ([UI-61](../look/01-window.md)).
- **UI-160** *Cue* is beside Mute and Solo in each strip once there is a cue output. The crossfader is at Main, and each strip has *A* and *B*. All of it can be hidden ([UI-75](../look/02-grid-and-mixer.md)). It is hidden at first, and shows itself when a cue output is chosen *(proposed)*.
- **UI-161** The Clip tab of a MIDI clip has *Scale*, *Fold*, *Groove* and *Tools*. A note shows if it is off, has a chance, or repeats, by a sign of its own in it. A lane under the notes shows velocity, chance, Pressure or Slide.
- **UI-162** MIDI effects have cards as other Devices have. The arpeggiator's shows its pattern and where it is, and Chord, Scale and Random show the notes that go in and come out on a small keyboard.
- **UI-163** The seven effects have the panels that [FX-8](../m2/06-effects.md) asks for: curves of the saturator and the distortion, gain and reduction of the limiter and the gate, the notches of the phaser and the flanger, the voices of the chorus.
- **UI-164** A frozen track and its clips look so, in words too, and its Devices are shown but dimmed. *Freeze*, *Unfreeze* and *Bounce* are in the menus of tracks and clips.
- **UI-165** The browser can be made wider and narrower, and opens and closes with Ctrl+Alt+B *(proposed)*. At 1280 × 720 the Grid keeps at least four tracks beside it. In Perform it is closed and can be opened.
- **UI-166** Places are flags on the ruler, in the Grid as a list beside the next change ([UI-74](../look/02-grid-and-mixer.md)). The one that is played in is filled there, and when there are more than fit, the list says how many *(proposed)*.
- **UI-167** *Tempo sync* stands beside the tempo, with the number of others in words.
- **UI-168** *Lock* ([UI-110](../look/05-perform-and-lock.md)) holds back every edit of this milestone, freezing and mapping included. It does not hold back mapped controls, *Cue*, the crossfader, going to places, the preview, or *Tempo sync*.
- **UI-169** *Patch view* has jacks for the per-note CV of [MPE-7](03-tunings-and-mpe.md) and the new Devices' settings; *Find* finds places, MIDI effects and what is in the browser. What it finds there comes after what it finds in the Project, and going to it opens the browser with that chosen; Return then puts it where it belongs *(proposed)*.
- **UI-170** Everything can be reached by mouse and from the keyboard, says its name and state to screen readers ([UI-65](../look/01-window.md)), and has a row in the [window tests](../../../tests/ui/controls.md) ([UI-66](../look/01-window.md)).
