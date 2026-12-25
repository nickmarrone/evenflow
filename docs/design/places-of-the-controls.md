# Where the controls are in the new window

Every row of [tests/ui/controls.md](../../tests/ui/controls.md), with its place in the [drawings](README.md). The names at the left were copied from there before the new window was built, to plan that nothing would be lost; what there is now, and what tests it, is in that file. "Unchanged" means that the new look alone reaches it, such as a dialog. Menus are not drawn; the table names the one that has the control.

## The main window, its menus and dialogs (`main`)

| Control | Place |
| --- | --- |

| `Transport`, `Grid`, `Mixer`, `Audio status`, `Problems` | The transport is the bar at the top, the Grid the middle, the mixer the strips under it; audio status and problems are in the status bar. [frame 1] |
| `Chain`, `Modulation`, `Clip` | Tabs *Chain*, *Source* and *Clip* of the lower area. [lower 1], [lower 9], [lower 6] |
| The window's size | From 1280 × 720 up. [frame 7], [frame 5], [frame 10] |
| The windows that stay above it | Unchanged: plugins' editors, *Parameters...* and the history stay in windows of their own |
| `State`, the audio status line | Status bar, at the right; a click opens *Settings...* [frame 1] |
| `Settings...` in the menu and in the window, `Ctrl+,` | *Edit* menu, and the button at the right end of the status bar. The settings keep a window of their own. [frame 1] |
| The menus File, Edit and View | At the left of the transport, on every system. [frame 1] |
| `New`, `Ctrl+N` | *File* menu |
| `Open...`, `Ctrl+O`, `Open a Project folder` | *File* menu |
| `Save`, `Ctrl+S` | *File* menu; *Saved* in the status bar says when. [frame 1] |
| `Save As...`, `Ctrl+Shift+S`, `Save the Project as a new folder` | *File* menu |
| `Collect Files Into Project` | *File* menu |
| Quit, `Ctrl+Q`, and the window's close button | *File* menu and the window's own button |
| Saving, quitting or closing while a number is typed | Unchanged: it has no place of its own |
| `Save changes?`: `Save`, `Don't save`, `Cancel` | Dialog, unchanged |
| `Save over the older document?` | Dialog, unchanged |
| `Recover unsaved changes?`: `Restore`, `Open saved`, `Show both`, `Cancel` | Dialog, unchanged |
| Undo, `Ctrl+Z`; Redo, `Ctrl+Shift+Z`, `Ctrl+Y` | *Edit* menu |
| `History...` | *Edit* menu; a window of its own |
| `Play / Stop`, `Space` | *Play* and *Stop* in the transport. [frame 1] |
| `Launch Selection`, `Return` | On the selected Slot or Scene: the key, or its launch edge. [frame 1] |
| `Nudge Clip Back`, `Ctrl+Shift+Left`; `Nudge Clip Forward`, `Ctrl+Shift+Right` | *Edit* menu |
| `Stop All Sound`, `Ctrl+Shift+Space` | Red button beside *Stop*, and *Edit* menu. [frame 1], [frame 2] |
| `Stop All Clips`, `Ctrl+.`; `Cancel Pending Launches`, `Ctrl+Shift+.` | Buttons *Stop all clips* and *Cancel waiting* in the *Next* panel, and *Edit* menu. [frame 1], [frame 2] |
| `Group`, `Ctrl+G`; `Ungroup`, `Ctrl+Shift+G` | *Edit* menu, and the right-click menu of a track's name |
| `Copy`, `Ctrl+C`; `Paste`, `Ctrl+V`, named by what is pasted (`Paste Track`) | *Edit* menu, and the right-click menu of what is selected |
| `Duplicate`, `Ctrl+D` | *Edit* menu, and the right-click menu of what is selected |
| `Delete`, `Delete` and `Backspace` on the keyboard | *Edit* menu, and the right-click menu of what is selected |
| Show and Hide Plugin Windows, `Ctrl+Shift+E` | *View* menu |

## The transport bar (`transport_bar`)

| Control | Place |
| --- | --- |

| `Play`, `Stop`, `Position` | Transport. [frame 1] |
| `Stop all sound` | Red, with round ends, beside *Stop*. [frame 1] |
| `Tempo`: typed, stepped, dragged | The large number after the position. [frame 1] |
| `Beats in a bar`, `Beat length` | *Signature*. [frame 1] |
| `Next Actions` (`Next`) | *Next Actions*, a switch that says On or Off. [frame 1] |
| `Metronome`, `Metronome volume` | *Metronome*, with its volume beside it. [frame 1] |
| `Launch quantization` | *Launch*. [frame 1] |
| `Dropouts`, `CPU load` | Status bar. [frame 1] |

## The Grid (`grid_view`)

| Control | Place |
| --- | --- |

| `Add...`, `Add Audio Track`, `Add MIDI Track`; a track's menu: `Rename track...`, `Colour`, `Default`, `Move left`, `Move right`, `Duplicate track`, `Delete track` | *+ Track* at the end of the strip of all tracks; the rest in the right-click menu of a track's name. [frame 1] |
| `Add Group`; a Group's Slots | In the menu of *+ Track*. A Group's Slots count its clips. [frame 1] |
| `Add Return`; a Return dragged, not grouped, and deleted with its Sends | In the menu of *+ Track*. Returns stand at the right, beside Main. [frame 1], [frame 5] |
| `Clear sound` | Right-click menu of the name of a track, Group or Return; in Perform also in *Devices* and *Still sounding*. [perform 2], [perform 3] |
| `Group tracks`, `Ungroup tracks`, `Duplicate tracks`, `Delete tracks`; tracks clicked with Ctrl and Shift; tracks dragged into a Group and out of it | Right-click menu of a track's name; tracks are dragged by their name |
| `Fold <Group>`, `Unfold <Group>`, `Fold Group`, `Unfold Group`; `Launch` and the launch edge of a Group's Slot, `Stop <Group>` | The triangle before a Group's name, and the Group's own Slots and stop button. [frame 1] |
| `Capture playing clips` | Scene tab, and the right-click menu of a Scene. [lower 8] |
| `Add Scene`, `Rename Scene...`, `Move up`, `Move down`, `Duplicate Scene`, `Delete Scene` | *+* over the Scenes; name and colour in the Scene tab; the rest in the right-click menu. [frame 1], [lower 8] |
| `New MIDI clip`, `Rename clip...`, `Duplicate clip`, `Delete clip`, `Name`; a clip dragged, and copied by a drag with Ctrl or Alt | Right-click menu of a Slot; the name is also in the Clip tab. [lower 6] |
| `Stop mark` of an empty Slot and the mark itself; `Cancel launch` of a Slot and of a Scene | The small square in an empty Slot; *Cancel launch* in the menu of a waiting Slot or Scene. [frame 1], [states 5] |
| `Launch mode` of a clip (`Trigger`, `Gate`, `Toggle`, `Repeat`), and holding the launch edge of its Slot or `Return` | Clip tab, and the *Next* panel for the selected clip. The launch edge is the play sign's part of a Slot. [lower 6], [frame 1] |
| `Launch quantization` of a clip | Clip tab, and *At* in the *Next* panel. [lower 6], [frame 1] |
| `Import audio file...`, `Import MIDI file...`, files dropped, `Import an audio file into the Slot`, `Import a MIDI file into the Slot` | *File* menu and the right-click menu of a Slot; files are dropped on a Slot |
| `Launch`, `Launch Scene`, `Stop <track>`, the launch edge of a Slot and of a Scene | The play sign of a Slot and of a Scene; the square beside a track's name. [frame 1] |
| `Tracks` and `Scenes`, the scroll bars, and the wheel | Scroll bar right of the tracks for the Scenes; the strip of all tracks scrolls the tracks and shows which are in sight. [frame 1], [frame 3] |
| `Link the missing file...` | Right-click menu of the clip, and the Clip tab in place of the waveform |
| `Message`, the line under the Grid | The status bar shows the message; there is no line under the Grid any more. [frame 1] |

## The mixer (`mixer_view`)

| Control | Place |
| --- | --- |

| Sliders dragged with Shift, and long and short ones | Every slider and fader, alike |
| Volume and pan: typed, dragged, reset by a double-click | The fader and the number over it; the *Pan* row. [frame 5] |
| `Mute`, `Solo`, and Solo with Shift | **M** and **S** on every strip. [frame 1] |
| A Return's `Solo` with Ctrl | **S** on a Return; its right-click menu says *Solo safe* too. [frame 1], [states 5] |
| The meters and their clip lights | Beside the fader, with the clip light on top. [frame 5] |
| The strips' names and order | The strips are the lower ends of the Grid's columns. [frame 1] |
| `Main` | At the far right, always in sight; its name selects it. [frame 1] |
| `Clear sound` in the menu of `Main` | Right-click menu of *Main* |
| A Send's level, and its `Pre` or `Post`; `Sends`; the `Strips` scroll bar, and the wheel | *Send* rows, each with *Pre* or *Post*; the button *Hide* beside *Send A*; the rows scroll. [frame 5] |
| A strip's output (`<track> output`); `Outputs` | *Output* row and its *Hide*. [frame 5] |
| An Audio Track's input (`<track> input`), its tap point and `Mon`; `Inputs` | *Input* and *Taken at* rows; one *Hide* for both. [frame 5] |
| A plugin's further output as an input (`<track>: <output>`) | In the menu of the *Input* row. [frame 5] |
| An input or output that would close a loop (`<name> (closes a loop: ...)`) | In the menus of the *Input* and *Output* rows. [frame 5] |
| A track's delay (`<track> delay`) and its unit, `ms` or `smp` (`<track> delay unit`); `Delays` | *Delay* row and its *Hide*. [frame 5] |
| A strip's output the device lacks (`<name> (missing)`) | *Output* row, with a warning sign. [states 5] |
| `Map Send` (`Map <track> send to <Return>`) | On the *Send* rows while a Source waits for what it is to move, as on the faders. [lower 11] |
| A Macro on a strip (`<track> Macro <name>`), `Map Macro`; `Macros` | *Macro* rows and their *Hide*. [frame 5] |
| `Map volume`, `Map pan`, `Map mute`, `Map <track> volume` | On the faders, *Pan* rows and **M** while a Source waits for what it is to move. [lower 11] |

## The detail area (`detail_area`)

| Control | Place |
| --- | --- |

| `Show the chain` (`Chain`), `Show the clip` (`Clip`), `Show the Scene` (`Scene`) | Tabs of the lower area. [lower 1], [lower 6], [lower 8] |

## A Scene (`scene_view`)

| Control | Place |
| --- | --- |

| `Scene`, `Sets the tempo` (`Tempo`), `Scene tempo`; `Sets the time signature` (`Time signature`), `Scene beats in a bar`, `Scene beat length`; `Scene shown` | Scene tab. [lower 8] |
| `Scene tempo ignored` | Scene tab, under the time signature. [lower 8] |

## The chain (`chain_view`)

| Control | Place |
| --- | --- |

| An Instrument's `Choose...`, `On`, `Remove` | *+ Device* on a track without one, *Replace...* on its card; the sign at the left of the card's head switches it; *Remove* is in the card's menu (three dots). [lower 3] |
| An Instrument's and an Effect's `A` or `B` (`State A or B`), and `> B` or `> A` (`Copy to the other state`) | *A* and *B* on the card's head; the copy is in the card's menu. [lower 1] |
| `+ Effect...`; an Effect's `On`, `<`, `>`, `Remove` | *+ Device*; the sign on the card's head, open or folded; a card is dragged by its head, and the card's menu has *Move left*, *Move right* and *Remove*. [lower 1] |
| An effect of Evenflow's own, such as the Utility: its settings (`Sides`, `Phase Left`, `Width`, `Gain`) | Card. [lower 2] |
| The EQ's settings (`Low`, `Mid`, `High`, `Kill Low`, `Kill Mid`, `Kill High`, `Low Split`, `High Split`, `Slope`) | Card. [lower 2] |
| The parametric EQ's band controls (`1 On` ... `8 Sides`) and `Output` | Card: the numbers 1 to 8 choose the band whose settings are shown. [lower 2] |
| The parametric EQ's picture (`Parametric EQ graph`): its bands' handles, `Listen`, and `Spectrum` (`After`, `Before`) | Card. [lower 2] |
| An effect of Evenflow's own, such as the Delay: its settings (`Sync`, `Link`, `Left Note`, `Right Note`, `Left Time`, `Right Time`, `Offset`, `Change`, `Ping-pong`, `Feedback`, `Low Cut`, `Low Cut Freq`, `High Cut`, `High Cut Freq`, `Freeze`, `Mix`) | Card. *Left Time* and *Right Time* stand where *Left Note* and *Right Note* are while *Sync* is off. [lower 1], [lower 2] |
| The Filter: `Type`, `Slope`, `Frequency`, `Resonance`, `Drive`, `Envelope`, `Attack`, `Release`, `LFO`, `LFO Wave`, `LFO Sync`, `LFO Cycle`, `LFO Rate`, `Stereo Phase`, `Mix` | Card. [lower 1], [lower 2] |
| The Compressor's settings (`Threshold`, `Ratio`, `Ratio inf:1`, `Knee`, `Attack`, `Release`, `Auto Release`, `Detect`, `Make-up`, `Auto Make-up`, `Look Ahead`, `Mix`) and its graph (`Compressor graph`) | Card. [lower 2] |
| The Reverb: `Pre-delay`, `Size`, `Decay`, `Early`, `Density`, `Damping Low`, `Damping Low Freq`, `Damping High`, `Damping High Freq`, `Low Cut`, `High Cut`, `Width`, `Freeze`, and `Mix` | Card. [lower 2] |
| `Map here` on such a setting (`Map <setting>`) | A frame and *+ L1* on every setting while a Source waits for what it is to move. [lower 11] |
| `Looking for plugins...` | In the menu of *+ Device* |
| `No plugins of this kind found`, `Nothing to choose from` | In the menu of *+ Device* |
| `Parameters...` | Button on the card; a window of its own. [lower 3] |
| `Editor` | Button on the card. [lower 3] |
| `Outputs...`: how many are `not heard`, `Add tracks for outputs` | Button on the card, and the part *Outputs* that folds out. [lower 3] |
| A plugin's sidechain: `Source`, `No source`, `None: only what it plays`, `Tap point`, `Gain`, `Listen`, `1 block late` | The part *Sidechain* that folds out of the card; *1 block late* beside its name. [lower 3] |
| A compressor's and a filter's sidechain: the same card, and their settings `Sidechain Mix`, `Sidechain Low Cut`, `Sidechain Low Cut Freq`, `Sidechain High Cut`, `Sidechain High Cut Freq` | The part *Sidechain* that folds out of the card. [lower 2] |
| Reload, after a crash | On the card of the crashed plugin, and in the list of problems. [lower 3] |
| `Pitch and gate device (CV)`: `1 voice`, `Rotate`, `Pitch`, `Gate`, `Velocity` | Card *Pitch and gate*: *Voices*, *Next voice*, and a row for each voice. [lower 4] |
| `Map pitch`, `Added to the pitch`, `Map here`, `Level now` | Rows of the voices on the card *Pitch and gate*, and the card *CV level*. [lower 4] |
| `+ CV level`: `Level`; `+ Clock`: `Rate`, `Pulse width`, `Pulse width unit` (`%`, `ms`), `Reset`, `Reset width`, `Run`; `x` removes either | *+ Device*; cards *CV level* and *Clock*; *Remove* is in the card's menu. [lower 4] |
| `All ports`, `All ch`, `Auto`, `No port`, `Ch 1` | The card *Notes* at the start of a MIDI Track's chain. [lower 1] |
| The tracks in the menus of `All ports` and `No port` | In the menus of the card *Notes*. [lower 1] |
| A long chain scrolls | The strip of the whole chain beside the tabs, and scrolling. [lower 1] |
| `Effect Stack` in the menu of `+ Effect...`; a Stack's `On`, `<`, `>`, `Open`, `Remove`; the path's `Out` and `+ Layer`; a Layer's `Layer name`, `Show`, and its menu `...` (`Duplicate`, `Move earlier`, `Move later`, `Colour`, `Default`, `Remove`) | *+ Device*; the Stack's card with *Open*; then the path at the top with *Out* and *+ Layer*, and the rows of the Layers with their menus. [lower 5] |
| `Presets` on the card of an Instrument, an effect or a Stack | *Presets* on the card's head; for an open Stack on its path. A narrow card has it in its menu. [lower 1], [lower 5] |
| `Copy` in a Layer's menu | The three dots of a Layer's row. [lower 5] |
| An Effect Stack's `Duplicate` | The menu of the Stack's card |
| `Instrument Stack` in the Instrument's menu, and its card's `Replace...`; a click and a Shift-click on a device's card, `Stack these`, and a Stack's `Unstack` | *Instrument Stack* in the menu of *+ Device*; a click on a card's head selects it; *Stack these* beside *+ Device* while Devices are selected; *Unstack* in the menu of the Stack's card. [lower 1] |
| A Layer's strip: `Layer volume`, `Layer pan`, `M`, `S`, and its meter `Layer level` | Row of the Layer. [lower 5] |
| A Layer's zones: `Zone` (`Keys`, `Velocity`, `Selector`), `Lowest`, `Highest`, `Fade in`, `Fade out`, and a drag of each one's handle over the keyboard or the ruler | *Zones* under the Layers. [lower 5] |
| The path's `+ Macro` | At the right of the path. [lower 5] |
| The path's `Layer Selector`, `Map Layer Selector`, `Layer Selector now`, and `Spread zones` | On the path. [lower 5] |
| `Map Layer volume`, `Map Layer pan`, `Map mute`, `Layer volume now`, `Layer pan now`, `Layer mute now` | On the rows of the Layers, as on the strips; the mark of what moves a control shows where it is now. [lower 5], [lower 11] |

## Presets (`preset_menu`)

| Control | Place |
| --- | --- |

| The presets in the menu of `Presets`, `Save...`, `Save as Default`, `Forget the Default` | In the menu of *Presets*. [lower 1] |
| `Save Preset`: `Preset name`, `Save`, `Cancel`; `Replace the preset?`: `Replace`, `Cancel` | Dialog, unchanged |
| `From Preset` in the menus of `+ Effect...` and of the Instrument, with a menu for each kind | In the menu of *+ Device* |
| `Evenflow`: the presets that come with an effect, in both menus | In the menus of *Presets* and *+ Device* |
| `No presets yet` | In the menu of *Presets* |

## The clip (`clip_view`)

| Control | Place |
| --- | --- |

| Name, `Colour` (`Track's colour`), `Active`, `Declick`, `Launch mode`, `Launch quantization` (`Global`), `Legato` | Clip tab: columns *Clip* and *Launch*. [lower 6], [lower 7] |
| Start, End, `Loop`, Loop start, Loop length, `Time signature` (`Project's`) | Clip tab: column *Plays*; *Signature* in the column *Clip*. [lower 6] |
| `Gain`, `Transpose`, `Detune`, `Stretch`, `Stretch mode`, `Keep formants` | Clip tab: column *Stretch*. [lower 6] |
| Source tempo, `/2` (`Halve the tempo`), `x2` (`Double the tempo`), `Fit to bars` (`Fit to`) | Clip tab: column *Stretch*. [lower 6] |
| `Waveform`: Ctrl-clicked | Clip tab, at the right. [lower 6] |
| `Waveform`: its Anchors dragged, `Add Anchor here`, `Delete Anchor`, `Set downbeat here` | On the waveform; the three buttons over it do the same for the chosen Anchor, for the keyboard. [lower 6] |
| `Link file...`, `Search a folder...` | Clip tab, in place of the waveform while the file is missing |
| `Notes`, the note editor of a MIDI clip | Clip tab, at the right. [lower 7] |

## A Next Action (`next_action_editor`)

| Control | Place |
| --- | --- |

| `Next Action`, `Next Action A`, `Chance of A`, `Next Action B`, `Next Action time` (`Played`, `After`), `Times played`, `Time after launch` | Clip tab, column *Launch*, and Scene tab; the main ones also in the *Next* panel. [lower 6], [lower 8], [frame 1] |

## The note editor (`note_editor_view`)

| Control | Place |
| --- | --- |

| The ruler, Ctrl-clicked | Over the notes. [lower 7] |
| A double-click adds a note or deletes it; Delete and Backspace | On the notes. [lower 7] |
| A click, a rectangle, Shift, Ctrl+A, Escape | On the notes. [lower 7] |
| Notes dragged, copied by a drag with Ctrl, and moved by the arrow keys | On the notes. [lower 7] |
| `Snap`, and Alt | Over the notes. [lower 7] |
| A note's edges dragged | On the notes. [lower 7] |
| `Velocity`, and the velocity lane | Over the notes, and the lane under them. [lower 7] |
| `Grid step`, and zooming with the wheel | Over the notes. [lower 7] |
| `Preview` | Over the notes. [lower 7] |

## Modulation (`modulation_view`)

| Control | Place |
| --- | --- |

| A Stack in the menu of `Move to`, and its Modulators (`<Stack>: <name>`) | *Move to* in the Source tab; the Modulators of a Stack are in the left panel under *This track*. [lower 9], [frame 5] |
| A Macro's `<name> value`, `Map <name> value`, `<name> value now` and `Remove <name>`; `Macro name`, `Macro colour`, `Set default` | The column *Macros* of an open Stack; name, colour, default and *Remove* in the Source tab. [lower 5], [lower 10] |
| `+ Project LFO`, `+ Track LFO`, `Remove <LFO>` (`x`), `Title` | *+ Add* over each group in the left panel, or *+ Source* in the Source tab; the × of the Source tab removes. [frame 5], [lower 9] |
| `Waveform`, `Sync`, `x10`, `Hold`, `Retrigger` and an LFO's other settings | Source tab. [lower 9] |
| `Map` (`Map <LFO>`), `Cancel`, `Mappings title`, `Destination <name>`, `Remove <name>` | Source tab, at the right; *Map* also in the right-click menu of a Source in the left panel. While it waits, *Cancel mapping* is beside *+ Device*. Patch view maps by cables too. [lower 9], [lower 11], [states 2] |
| `Map <mapping>`'s strength | The *+* in the column *Map* of a mapping. [lower 9] |
| `Touched parameter` | Source tab, beside *Map*. [lower 9] |
| `+ Project Envelope`, `+ Track Envelope`, `Remove <envelope>` (`x`), `<envelope> trigger`, `Envelope name`, `Mode`, `Trigger`, `Retrigger` (held), `From zero`, `Legato` and an envelope's settings | As the LFO's: left panel and Source tab. [lower 10] |
| `+ Project Sequencer`, `+ Track Sequencer`, `Remove <sequencer>` (`x`), `<sequencer> trigger`, `Steps` (a stroke draws, a click picks), `Step`, `Step value`, `<` (`Shift steps left`), `>` (`Shift steps right`), `Count`, `Step count`, `Direction`, `Length`, `Sync`, `Trigger`, `Retrigger` (held) and a step sequencer's settings | As the LFO's: left panel and Source tab. [lower 10] |
| `+ Project Random`, `+ Track Random`, `Remove <random>` (`x`), `<random> trigger`, `Algorithm`, `Length`, `Sync`, `Trigger`, `Retrigger` (held), `Reseed` and a random Modulator's settings | As the LFO's: left panel and Source tab. [lower 10] |
| `+ Project Follower`, `+ Track Follower`, `Remove <follower>` (`x`), `<follower> trigger`, `Follows`, `Tap point`, `Detect`, `Scale`, `Cut lows`, `Cut highs`, `Sync`, `Delay Note` and a follower's settings | As the LFO's: left panel and Source tab. [lower 10] |
| `Per voice`, `Note velocity`, `Note pitch`, `Note random`, `<mapping> voices` | *Per voice* in the Source tab; N1 to N3 in the left panel; the column *Voices* of a mapping. [lower 10], [frame 5] |
| `<mapping> lateness` | The column *Voices* of a mapping. [lower 10] |
| `LFO name`, `On`, `Colour` (`Default` and the colours), `Duplicate` (`With Its Mappings`, `Without Mappings`), `Move to` (the owners), `Output` | Head of the Source tab. [lower 9] |
| `Presets` in a Modulator's panel | Head of the Source tab. [lower 9] |
| `Map <setting>` and `<setting> now` of an LFO's panel | On every setting of a Source while another waits for what it is to move, as in the chain; the mark on the control shows where it is now. [lower 11] |

## A plugin's parameters (`parameter_panel`)

| Control | Place |
| --- | --- |

| `Parameters`, `Search`, `Refresh`, `Name`, `Value`, `Value now`, `Map` (`Map here`), `Message` | A window of its own, opened by *Parameters...* [lower 3] |
| `In the panel` (a parameter's tick), `Show all`, `Add touched`, `^` (`Move up`), `v` (`Move down`) | The same window; the ticked ones are the settings on the plugin's card. [lower 3] |

## The history (`history_window`)

| Control | Place |
| --- | --- |

| The steps, and `Note` | A window of its own, opened from the *Edit* menu |

## The status area (`status_area`)

| Control | Place |
| --- | --- |

| A click, or a right-click, dismisses a message | The list that the problems' button opens; × dismisses. [states 3] |
| The wheel, and which messages are shown | The same list; the status bar shows the worst one. [states 3] |
| A click on a plugin's crash | The same list, and the plugin's card. [states 3], [lower 3] |

## Missing media (`media_link_actions`)

| Control | Place |
| --- | --- |

| `Link "<file>"...`, `Choose the file for "<file>"` | Button on the problem in the list, right-click menu of the clip, and Clip tab. [states 3] |
| `Search a folder for missing media...`, `Choose a folder to search for the missing files`, `Choose a file for "<file>"` | The same places |
| `Stop searching for missing media` | On the problem in the list, while it searches |

## Settings: audio (`audio_settings_page`)

| Control | Place |
| --- | --- |

| Channel counts, names and pairs, Main's and the metronome's outputs (`Into Main`, `Default (<pair>)`), `Reset to defaults` | Settings, unchanged: a window of its own |
| Device (`System default`), rate, buffer, threads, MIDI ports, `Apply`, `Note` | Settings, unchanged |
| `Calibrate <output>`, `Meter reading` | Settings, unchanged |

## Settings: MIDI (`midi_port_settings_page`)

| Control | Place |
| --- | --- |

| A port's switches and offset, `Note` | Settings, unchanged |

## Settings: plugins (`plugin_settings_page`)

| Control | Place |
| --- | --- |

| `Add folder...`, `Add a plugin folder`, `Remove <folder>`, `Rescan`, `Clean rescan`, `Scan`, `Note` | Settings, unchanged |
| `Scanning` | Settings, unchanged |
| `Run plugins in`: `One shared process`, `A process for each vendor`, `A process for each plugin`; a plugin alone | Settings, unchanged |
| `Enable <plugin file>` | Settings, unchanged |

## Settings: general (`general_settings_page`)

| Control | Place |
| --- | --- |

| Autosave interval, Stretch mode, launch quantization, imported files, launching the selected Scene | Settings, unchanged |

[frame 1]: frame-1-build-1440x800.png
[frame 2]: frame-2-perform-1440x800.png
[frame 3]: frame-3-forty-tracks-1440x800.png
[frame 5]: frame-5-large-screen-2560x1440.png
[frame 7]: frame-7-smallest-1280x720.png
[frame 10]: frame-10-what-gives-way.png
[lower 1]: lower-1-chain-of-eight-1440x800.png
[lower 2]: lower-2-every-effect-1920x1080.png
[lower 3]: lower-3-plugins-1440x800.png
[lower 4]: lower-4-cv-devices-1440x800.png
[lower 5]: lower-5-instrument-stack-1440x800.png
[lower 6]: lower-6-audio-clip-1440x800.png
[lower 7]: lower-7-notes-1440x800.png
[lower 8]: lower-8-scene-1440x800.png
[lower 9]: lower-9-source-1440x800.png
[lower 10]: lower-10-other-sources.png
[lower 11]: lower-11-while-mapping-1440x800.png
[perform 2]: perform-2-devices-1440x800.png
[perform 3]: perform-3-still-sounding-1440x800.png
[states 2]: states-2-dragging-a-cable-1440x800.png
[states 3]: states-3-problems-1440x800.png
[states 5]: states-5-every-state.png

## The Timeline (milestone 3)

Every control of [the window's file](../spec/m3/09-window.md). The drawings are proposed, not approved.

| Control | Place |
| --- | --- |
| *Grid \| Timeline* | Above the Scenes, and above the heads of the rows. [timeline 1], [timeline 7] |
| *All back to Timeline* | Beside that switch, while there is something to bring back. [timeline 1] |
| *Back to Timeline* | At the right in the head of a row; in the Grid, under the track's name. [timeline 2], [timeline 7] |
| Name, level, volume, Mute, Solo, voltages of a track | The head of its row. [timeline 1] |
| Height of the rows | Slider under the heads for all; the lower edge of a head for one. [timeline 1] |
| Position | A line through all rows; typed in the transport; a click on the ruler. [timeline 1] |
| Bars and beats, or minutes and seconds | The menu left of the ruler. [timeline 1] |
| Loop range, its ends and its switch | Above the ruler; *Loop* left of it. [timeline 5] |
| Changes of tempo and time signature | Two rows above the loop range, shown with *Tempo*; *+* adds one. [timeline 5] |
| Zoom, *Show all*, show the selection | Ctrl+wheel; the button left of the ruler; *View* menu |
| *Follow* | Left of the ruler. [timeline 1] |
| Lanes of a track | The bent line in the head of its row. [timeline 4] |
| *+ Lane*, *Show all with automation* | Under the lanes of a track. [timeline 5] |
| *Release* of a lane, of a control, of the tempo | In the lane's head, on the control, beside the tempo. [timeline 10] |
| The sign of an automated control | Beside its name. [timeline 10] |
| Position, length and fades of a clip | The Clip tab, in place of the part for launching. [timeline 6] |
| Curves of Clip Automation and Clip Modulation | Under the waveform or the notes in the Clip tab. [timeline 6], [timeline 8] |
| *Record* | Left of Play. [timeline 1], [timeline 10] |
| *Export...* | *File* menu; a window of its own. [timeline 9] |
| Split, Consolidate, Cut, Copy, Paste, Duplicate, Delete, the loop range to the selection | *Edit* menu, and the right-click menu of a clip or a time selection |

## What recording adds

| Control | Place |
| --- | --- |
| *Arm* | A round button beside Mute and Solo, in the head of a row and in a strip. [recording 1], [recording 4] |
| The level of an input | Beside *Arm* in a row, beside the meter in a strip. [recording 1], [recording 4] |
| The menu of *Record*: *Count-in*, *Record length*, *Punch*, *Add notes*, *Disarm all* | The arrow beside *Record*. [recording 2] |
| The length of what is recorded | On the red head of the clip that grows. [recording 1] |
| How long the disk has room | Status bar, before *Clock out*. [recording 1] |
| *Dismiss Dropout Marks* | *Edit > Clips and Time* |
| *Restore the unsaved Project?*, *Delete the recordings?* | Dialogs, at the start and when a Project never saved is given up |
| *Put on new tracks*, *Leave them* | The list of problems, at the recordings found after a crash |

[timeline 1]: timeline-1-build-1440x800.png
[timeline 2]: timeline-2-perform-1440x800.png
[timeline 4]: timeline-4-lanes-1440x800.png
[timeline 5]: timeline-5-tempo-and-lanes-1920x1080.png
[timeline 6]: timeline-6-clip-of-the-timeline-1440x800.png
[timeline 7]: timeline-7-grid-1440x800.png
[timeline 8]: timeline-8-clip-automation-1440x800.png
[timeline 9]: timeline-9-export.png
[timeline 10]: timeline-10-every-state.png
[recording 1]: recording-1-timeline-1440x800.png
[recording 2]: recording-2-record-menu-1440x800.png
[recording 4]: recording-4-grid-1440x800.png
