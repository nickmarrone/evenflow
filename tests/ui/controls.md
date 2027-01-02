# What the window's tests cover

Every view, dialog, menu item, button and shortcut of the app, and the test that
works it through the real window (see [docs/testing-the-window.md](../../docs/testing-the-window.md)).
The test "Every control of the window has a test" reads this file and the app's
sources, and fails when a control is not in the table of its source file, or when
a test named here does not exist. It finds a control by its name in the source, so
a gesture (a drag, a double-click) has to be added here by whoever adds it.

A control's names are in backticks, as they are in the source; what changes with
the Project is in angle brackets. Where no test works a control, the second column
says "None:" and why.

## The main window, its menus and dialogs (`main`)

| Control | Test |
| --- | --- |
| `Transport`, `Left panel`, `Grid`, `Mixer`, `Lower area`, `Status bar`, `Problem list` | The window has its parts where the spec says |
| `Chain`, `CV` (`CV modules`), `Clip`, `Scene` | The lower area shows what is selected |
| `Automation`, in the list of what moves a control; `Show Automation` | The list of what moves a control leads to its lane; Show Automation opens the lane of a control, whose sign leads there |
| The window's size | The window can be made smaller and larger; At every allowed size each area can be used |
| `Fill Window with Lower Area`, `Ctrl+L` | The areas of the window are folded, dragged and remembered |
| `Scope` in the menu *View*, `Ctrl+Shift+O` | The Scope compares CV of different tracks, in groups with names |
| `Perform`, `Build` in the menu *View* | Perform enlarges the Grid, and is there again after a restart |
| `Browser` in the menu *View*, `Ctrl+Alt+B` | A loop is found in the browser and put into a Slot without the mouse |
| `Tempo sync...` in the menu *File* | Tempo sync is switched on in its window, and says who is there |
| `Tuning...` in the menu *File* | The Project and a track are tuned in the window Tuning |
| `Lock` in the menu *View* | Lock holds back edits, says so, and lets playing go on |
| `All Back to Timeline` in the menu *Edit* > *Launching*, `Ctrl+Shift+B` | All tracks go back to the Timeline together, or those that are selected; The keys bring tracks back to the Timeline, the selected ones or all |
| `Arm` in the menu *Edit* > *Timeline*, `Ctrl+J` | A Slot is recorded and looped, and a take chosen, without the mouse |
| `Quantize` in the menu *Edit* > *Clips and Time*, `Ctrl+U` | Anchors are set on the transients, and the hits quantized, from the bar over the waveform |
| `Punch` in the menu *Edit* > *Timeline*, `Ctrl+Shift+P` | Bars are counted in, and Punch records the loop range alone |
| `Timeline` in the menu *Edit*; `Record`, `Ctrl+R`; `Go to Start`, `Home`; `Go to End`, `End`; `Loop`, `Ctrl+Shift+L`; `Loop Range to Selection`, `Ctrl+Alt+L` | The keys go to the ends of the Timeline, set its loop range and record |
| `Tap Tempo` in the menu *Edit* > *Timeline*, `Ctrl+Alt+Space` | A button solos a track and taps the tempo, and its notes can play as well |
| `Back to Timeline` in *Edit > Timeline*, `Ctrl+B` | The keys bring tracks back to the Timeline, the selected ones or all |
| `Release All`, `Ctrl+Shift+R`; `Lanes`, `Ctrl+Shift+A` | The keys show the lanes of the selected track, and release all |
| `Takes` in *Edit*, with `Show Takes`, `Ctrl+Shift+T`; `Delete Unused Takes` | Takes are chosen, named, copied and deleted with the keys and their menu |
| `Places` in *Edit > Timeline*: `Add Place`, `Ctrl+Alt+P`; `Go to Next Place`, `Ctrl+Alt+Page Down`; `Go to Previous Place`, `Ctrl+Alt+Page Up`; `Go to Place <number>`, of the first nine | Places are added and gone to with the keys, also while it plays |
| `Next Take`, `Ctrl+Down`; `Previous Take`, `Ctrl+Up` | The next take is put in place of a clip while the loop range goes round; Takes are chosen, named, copied and deleted with the keys and their menu |
| `Timeline` in the menu *View*, `Ctrl+T` | The switch and Ctrl+T show the Timeline or the Grid, and nothing else changes |
| `Select All`, `Ctrl+A` | Several clips are selected, dragged, coloured and deleted together; A clip of the Timeline has a menu of its own |
| `Show Selection`; the menu of a clip of the Timeline, with `Active` and `Colour` | A clip of the Timeline has a menu of its own |
| `Show Whole Timeline`; `Zoom In`, `Ctrl+=`; `Zoom Out`, `Ctrl+-` | The Timeline is zoomed and scrolled, and the Project's view is remembered |
| `Map Controllers` in the menu *View*, `Ctrl+Shift+M`; `Escape`, which ends it; `Mappings` | A block of pads is mapped by its corners, and Lock holds mapping back; Controllers are mapped without the mouse |
| `Patch View` | Patch view shows the cables of one Source or of all |
| The windows that stay above it | A click in the main window leaves the other windows above it |
| The audio status line | The device, rate, buffer, threads and MIDI ports are set |
| `Settings...` in the menu and in the window, `Ctrl+,` | The device, rate, buffer, threads and MIDI ports are set; The menus hold every command |
| The menus File, Edit and View | The menus hold every command |
| `New`, `Ctrl+N` | A new Project replaces the open one |
| `Open...`, `Ctrl+O`, `Open a Project folder` | A Project is saved as a new folder, saved again and opened; What cannot be opened is refused with a message |
| `Open Recent` in the menu *File*, with each Project and `Clear the List` | A Project is opened again from Open Recent |
| `Template` in the menu *File*: `Save as Template`, `Forget the Template` | New Projects start like the template, until it is forgotten |
| `Save`, `Ctrl+S` | A Project is saved as a new folder, saved again and opened |
| `Save As...`, `Ctrl+Shift+S`, `Save the Project as a new folder` | A Project is saved as a new folder, saved again and opened; Cancelling a chooser leaves the Project as it is |
| `CV of This Project Stops At` in the menu *File* | The limit of CV is set in the File menu |
| `Collect Files Into Project` | Files referenced in place are collected into the Project |
| `Remove Unused Files...` | Unused files are listed, ticked and moved to the trash |
| Quit, `Ctrl+Q`, and the window's close button | Quitting asks about unsaved changes |
| Saving, quitting or closing while a number is typed | A number still being typed counts when the user saves or quits |
| `Save changes?`: `Save`, `Don't save`, `Cancel` | Quitting asks about unsaved changes; A new Project replaces the open one |
| `Save over the older document?` | None: there is only one version of the document so far; "Restoring a recovery copy over an older document still asks before saving over it" tests the question without the window |
| `Restore the unsaved Project?`: `Restore`, `Not now`; `Delete the recordings?`: `Delete them`, `Cancel` | After a crash a Project never saved is offered with its recordings |
| `Recover unsaved changes?`: `Restore`, `Open saved`, `Show both`, `Cancel` | A Project is recovered after a crash |
| Undo, `Ctrl+Z`; Redo, `Ctrl+Shift+Z`, `Ctrl+Y` | Undo and Redo work from the keys and the menu |
| `Export...` | The Timeline is exported, with a word on what is missing |
| `Export Report...` | A report is exported without a crash |
| `History...` | The history list jumps to any step |
| `Find...`, `Ctrl+F`, `Find` | Something is found by part of its name, and gone to, with the keyboard alone |
| `Play / Stop`, `Space` | Space plays and stops whatever was clicked last |
| `Keep What Was Played`, `Ctrl+Shift+K` | What was played is kept from its button and the keys, as far back as the settings say |
| `Record Scene`, `Ctrl+Shift+Return`; `Record into the Next Empty Slot`; `Return` on an empty Slot of an armed track | Slots are recorded from their control, the keys and the menus |
| `Launch Selection`, `Return`, in *Edit > Launching* | Clips and Scenes are launched and stopped |
| `Nudge Clip Back`, `Ctrl+Shift+Left`; `Nudge Clip Forward`, `Ctrl+Shift+Right`, in *Edit > Clips and Time* | A clip is played from a place in it, and nudged |
| `Launching` in the menu *Edit*; `Next Scene`, `Ctrl+Page Down`; `Previous Scene`, `Ctrl+Page Up` | The next and the previous Scene are selected from the keys and the menu |
| `Stop All Sound`, `Ctrl+Shift+Space` | Stop all sound stops everything and switches Freeze off |
| `Stop All Clips`, `Ctrl+.`; `Cancel Pending Launches`, `Ctrl+Shift+.`, in *Edit > Launching* | Stop marks, cancelling what waits, and stopping everything |
| `Group`, `Ctrl+G`; `Ungroup`, `Ctrl+Shift+G` | Tracks are grouped, dragged into a Group and out of it, and ungrouped |
| `Copy`, `Ctrl+C`; `Paste`, `Ctrl+V`, named by what is pasted (`Paste Track`) | Devices, Layers, Modulators and tracks are copied and pasted; Clips are cut, copied, pasted, duplicated, split and deleted |
| `Automation Follows Clips` in *Edit > Clips and Time* | Clips take their automation along until that is switched off |
| `Clips and Time` in the menu *Edit*; `Crop`, `Ctrl+Shift+X`; `Insert Time`, `Ctrl+I`; `Remove Time`, `Ctrl+Shift+I` | Clips are cropped, and time inserted and removed, from the Edit menu |
| `Crossfade` in *Edit > Clips and Time* | Fades are dragged at a clip's corners or typed, and clips that touch crossfaded |
| `Reverse` in *Edit > Clips and Time* | A clip is reversed from the menu, and in its tab |
| `Dismiss Dropout Marks` in *Edit > Clips and Time* | The mark of a dropout says how long it was, and is dismissed |
| `Consolidate` in *Edit > Clips and Time*, `Ctrl+M` | Pieces of a clip become one with Ctrl+M, and are there again after Undo |
| `Take the Tempo from This Clip` in *Edit > Clips and Time* | The tempo is taken from a clip, by the menu |
| `Cut`, `Ctrl+X`; `Split`, `Ctrl+K` | Clips are cut, copied, pasted, duplicated, split and deleted |
| `Duplicate`, `Ctrl+D` | Clips are made, renamed, coloured, moved, copied and deleted; Tracks are added, renamed, coloured, moved, copied and deleted; Devices, Layers, Modulators and tracks are copied and pasted |
| `Delete`, `Delete` and `Backspace` on the keyboard | Clips are made, renamed, coloured, moved, copied and deleted; Scenes are added, renamed, coloured, moved, copied and deleted; Devices, Layers, Modulators and tracks are copied and pasted; The strip that was clicked is copied, duplicated and deleted, whatever its kind |
| Show and Hide Plugin Windows, `Ctrl+Shift+E` | Plugins open windows of their own, shown and hidden together |

## The browser (`browser_panel`)

| Control | Test |
| --- | --- |
| `Browser` in the menu View, `Ctrl+Alt+B`, `Search the browser`, `+ Folder` (`Add a folder with sounds to the browser`), `How many are found`, `Where the browser looks`, `Found in the browser`, `Chosen in the browser` | A loop is found in the browser and put into a Slot without the mouse |
| `Sounds`, `Devices`, `Plugins`, `Presets`, `Grooves`, `This Project` | Devices are dragged from the browser, which can be made wider |
| `Tunings` | The Project and a track are tuned in the window Tuning |
| `Put it in`, `Load`, `Apply`, `Go to it` | Sounds are swapped with the arrows, and have a star and tags; Devices are dragged from the browser, which can be made wider |
| `About it`, `Swap with the arrows`, `Tags...`, `Tags`, `Favourite`, `Clear the search`, `Folders of the browser` (`...`, `Take it out of the browser`, `No folder yet`) | Sounds are swapped with the arrows, and have a star and tags |
| `Remove...` of a groove | A groove of one's own is removed in the browser |

## What is dragged from the browser (`drag_sign`)

| Control | Test |
| --- | --- |
| `Dragged from the browser` | Devices are dragged from the browser, which can be made wider |

## The preview in the browser (`preview_controls`)

| Control | Test |
| --- | --- |
| `Preview`, `In time`, `Preview volume` | A sound is heard as it is chosen in the browser |

## Finding something (`find_panel`)

| Control | Test |
| --- | --- |
| `Name`, the field; `Found`, what has it; the arrows, `Return` and `Escape` | Something is found by part of its name, and gone to, with the keyboard alone |
| A click on what was found | A click goes to what was found, a device in a Stack too; A Source on another track is found by its tag |
| What is in the browser | What is in the browser is found too, and chosen there |

## The report window (`report_window`)

| Control | Test |
| --- | --- |
| `What were you doing?`, `What is broken?` | The report of a crash is offered at the next start and saved |
| `Report`, `About the report`, `Save report...`, `Save the report`, `Close` | The report of a crash is offered at the next start and saved |
| `Include the names of folders, files and tracks` | A report is exported without a crash |
| `Note` | None: it shows only when the file cannot be written |

## The export window (`export_window`)

| Control | Test |
| --- | --- |
| `Main`, `All tracks`, `Chosen tracks`, and the tracks to choose | The Timeline is exported, with a word on what is missing |
| `Whole Timeline`, `Loop range`, `Selection` | The Timeline is exported, with a word on what is missing |
| `File format`, `Bits`, `Sample rate`, `Dither`, `Tail`, `As a loop`, `Seconds of tail at most` | The Timeline is exported, with a word on what is missing |
| `In real time` in the export window | An export with hardware is played once and heard |
| `Do it again` after an export that was spoilt | An export with hardware that was interrupted says so and is done again |
| `Files for each place` | Each stretch between places is exported into files of its own |
| `Also the tracks inside them`; `Folder chosen`, `Choose...`, `Choose the folder`, `Choose the folder for the files` | The Timeline is exported, with a word on what is missing |
| `Files to come`, `Notes`, `Export`, `Close`; `Replace files?`: `Replace`, `Cancel` | The Timeline is exported, with a word on what is missing |
| `Done`, `Progress`, `Cancel` | While an export runs, the Project cannot be edited, and Cancel ends it |
| `Open folder` | None: it opens the system's own file manager |

## The transport bar (`transport_bar`)

| Control | Test |
| --- | --- |
| `Record`; `All back to Timeline` in the status bar | What is launched while Record is on is on the Timeline afterwards; Inputs are armed and recorded, and their clips grow in the Timeline |
| `Record settings`, the arrow beside it | Inputs are armed and recorded, and their clips grow in the Timeline |
| `Keep what was played`, `Ctrl+Shift+K` | What was played is kept from its button and the keys, as far back as the settings say |
| `Play`, `Stop`, `Position` | Play and Stop move the position |
| `Stop all sound` | Stop all sound stops everything and switches Freeze off |
| `Tempo`: typed, stepped, dragged | The tempo is typed, stepped and dragged |
| `Release` (`Release tempo`, `Release time signature`) | A tempo typed against the Timeline is held until its release |
| `Tempo source` | A MIDI port's switches and offset are set |
| `Tempo sync` (`Off`, `1 other`) | Tempo sync is switched on in its window, and says who is there |
| `Beats in a bar`, `Beat length` | The time signature is chosen, and counts the bars |
| `Next Actions` | A clip's Next Action is set and carried out |
| `Metronome`, `Metronome volume` | The metronome has a switch and a volume |
| `Perform`, `Build` | Perform enlarges the Grid, and is there again after a restart |
| `Launch quantization` | The global launch quantization is chosen, and undone |
| `Lock` | Lock holds back edits, says so, and lets playing go on |
| `Map controllers`; `Map <command>` | A knob and a pad are mapped, a range is changed and a mapping removed |
| `Patch view`, `Cables of the selected module`, `Cables of all CV` (`All`), `Cable opacity` | Patch view shows the cables of one Source or of all |
| `Position`, typed after a double-click or with Return | A click on the ruler and a typed position go there |

## The menu of Record (`record_panel`)

| Control | Test |
| --- | --- |
| `Record settings`, the panel: `Count-in` (`No count-in`, `Count-in of 1 bar`, `Count-in of 2 bars`, `Count-in of 4 bars`), `Punch` | Bars are counted in, and Punch records the loop range alone |
| `Record settings`, the panel: `Record length` (`Record length open`, `Record length 1 bar`, `Record length 2 bars`, `Record length 4 bars`, `Record length 8 bars`, `Record length 16 bars`) | Slots are recorded from their control, the keys and the menus |
| `Record settings`, the panel: `Add notes`, `Disarm all`; Esc, or a click elsewhere | Inputs are armed and recorded, and their clips grow in the Timeline |

## The Grid (`grid_view`)

| Control | Test |
| --- | --- |
| `Cue and crossfader`, the panel at the right | Cue and the crossfader are hidden, and stay in Perform |
| `+ Track`, `Add Audio Track`, `Add MIDI Track`; a track's menu: `Rename track...`, `Colour`, `Default`, `Move left`, `Move right`, `Duplicate track`, `Delete track` | Tracks are added, renamed, coloured, moved, copied and deleted |
| `Add Group`; a Group's Slots | A Group is added, with a strip and a chain and no clips |
| `Add Return`; a Return dragged, not grouped, and deleted with its Sends | A Return is added right of the tracks, with a strip and a chain and no Slots |
| `Clear sound` | Clear sound ends what goes round in the effects of a track and of Main |
| `Freeze`, `Unfreeze`, `Freeze again`, `Bounce...` in a track's menu | A Group is frozen, and one track of it unfrozen; Clips are bounced to a new track and in place |
| `Cancel ` and how far freezing is, in a track's menu | None: rendering is over before a test can reach the menu; the tests of the app without its window cancel it |
| `Bounce...` in a clip's menu | Clips are bounced to a new track and in place |
| Slots clicked with Ctrl and Shift, `Select All`, `Ctrl+A`; several clips dragged; `Colour`, `Launch mode`, `Launch quantization`, `Duplicate clips`, `Delete clips` in their menu | Several clips are selected, dragged, coloured and deleted together |
| `Group tracks`, `Ungroup tracks`, `Duplicate tracks`, `Delete tracks`; tracks clicked with Ctrl and Shift; tracks dragged into a Group and out of it | Tracks are grouped, dragged into a Group and out of it, and ungrouped |
| `Fold <Group>`, `Unfold <Group>`, `Fold Group`, `Unfold Group`; `Launch` and the launch edge of a Group's Slot, `Stop <Group>` | A Group is folded, and launches and stops the clips of its tracks |
| `Capture playing clips` | Stop marks, cancelling what waits, and stopping everything |
| `Add Scene` (`+`), `Rename Scene...`, `Move up`, `Move down`, `Duplicate Scene`, `Delete Scene` | Scenes are added, renamed, coloured, moved, copied and deleted |
| `New MIDI clip`, `Rename clip...`, `Duplicate clip`, `Delete clip`, `Name`; a clip dragged, and copied by a drag with Ctrl or Alt | Clips are made, renamed, coloured, moved, copied and deleted |
| `Stop mark` of an empty Slot and the mark itself; `Cancel launch` of a Slot and of a Scene | Stop marks, cancelling what waits, and stopping everything |
| The record control of an empty Slot of an armed track; `Record`, `Cancel recording`, `End recording`, `Then stop` in its menu; `Record Scene` in a Scene's | Slots are recorded from their control, the keys and the menus |
| The control at the right of a MIDI clip's Slot on an armed track, and `Add notes` in its menu | Notes are added to the clip of a Slot from its control and its menu |
| `Launch mode` of a clip (`Trigger`, `Gate`, `Toggle`, `Repeat`), and holding the launch edge of its Slot or `Return` | A clip's launch mode decides what holding and pressing its launch controls does |
| `Launch quantization` of a clip | A clip's name, colour and launch settings are set |
| `Import audio file...`, `Import MIDI file...`, files dropped, `Import an audio file into the Slot`, `Import a MIDI file into the Slot` | Files are imported into Slots |
| `Launch`, `Launch Scene`, `Stop <track>`, the launch edge of a Slot and of a Scene | Clips and Scenes are launched and stopped |
| `Scenes`, the scroll bar, and the wheel | The Grid scrolls |
| `All tracks`, a click and a drag in it | The strip of all tracks says what they do, and goes to one with a click |
| `Returns`, the scroll bar | The Returns scroll beside Main where there are more than fit |
| `Link the missing file...` | A clip's menu links its missing file |
| `Next`, the panel beside it | The next change is shown, with how the selected clip is launched |
| `Grid` and `Timeline`, the switch (`Show Grid`, `Show Timeline`) | The switch and Ctrl+T show the Timeline or the Grid, and nothing else changes |
| `Back`, under the name of a track (`Back to Timeline: <track>`) | A launched clip takes its track to the Grid, and Back to Timeline brings it back; All tracks go back to the Timeline together, or those that are selected |
| `All back to Timeline`; `Back to Timeline` in the menu of tracks and Groups | All tracks go back to the Timeline together, or those that are selected |

## The next change (`next_panel`)

| Control | Test |
| --- | --- |
| `Launch mode`, `Launch quantization`, `Next Action`, `Stop all clips`, `Cancel waiting` | The next change is shown, with how the selected clip is launched |
| `Still sounding` in Perform | What still sounds is listed in Perform, and cleared there |

## The places beside the Grid (`places_list`)

| Control | Test |
| --- | --- |
| `Go to`, with a flag for each place; the arrows and `Return` | Beside the Grid places are listed under the next change, and gone to from there |

## What still sounds (`sounding_list`)

| Control | Test |
| --- | --- |
| A row (`<track>`), `Clear sound of <track>` (`Clear`) | What still sounds is listed in Perform, and cleared there |

## The mixer (`mixer_view`)

| Control | Test |
| --- | --- |
| Sliders dragged with Shift, and long and short ones | Every slider is dragged alike, and finer with Shift |
| Volume and pan: typed (`Type a value...`, `Value`), dragged, reset by a double-click | A strip's volume and pan are typed, dragged and reset |
| Mute (`M`), Solo (`S`), and Solo with Shift | Mute and Solo work from the strips |
| A Return's `Solo` with Ctrl | Solo makes a Return solo safe with Ctrl |
| The meters and their clip lights | The meters show what plays, and keep a clip until it is cleared |
| The strips' names and order | The strips follow the tracks |
| `Rows`, the names beside the strips | The strips' Sends are set, made pre-fader, hidden and scrolled to |
| `Clear sound` in the menu of `Main` | Clear sound ends what goes round in the effects of a track and of Main |
| A Send's level, and its `Pre` or `Post`; `Hide ` with the kind of row (`Hide sends`), `Hidden rows` (`Sends`); `Show all rows`; the `Strips` scroll bar, and the wheel | The strips' Sends are set, made pre-fader, hidden and scrolled to |
| A strip's output (`<track> output`); `Hide outputs`, `Outputs` | A strip's output is chosen and hidden |
| An Audio Track's input (`<track> input`), its tap point and its monitor (`Auto`, `On`, `Off`); `Hide inputs`, `Inputs` | A strip's input, tap point and monitor are chosen and hidden |
| `Placed as heard` in the menu of a monitor | An Audio Track takes a hardware input, and shows it missing while the device lacks it; What a MIDI Track plays from and sends to is chosen |
| A hardware input as a track's input, and one the device lacks (`<name> (missing)`) | An Audio Track takes a hardware input, and shows it missing while the device lacks it |
| A plugin's further output as an input (`<track>: <output>`) | A plugin's further outputs go to tracks of their own, or are chosen as inputs |
| An input or output that would close a loop (`<name> (closes a loop: <loop>)`) | A track goes into an Audio Track, and what would close a loop says so |
| A track's delay (`<track> delay`) and its unit, `ms` or `smp` (`<track> delay unit`); `Hide delays`, `Delays` | A strip's delay is set in ms or samples, and hidden |
| `<track> cue` (`Cue`), `<track> side A` (`A`), `<track> side B` (`B`); `Hide crossfader`, `Cue and crossfader` | A track is cued and faded with the crossfader, without the mouse; Cue and the crossfader are hidden, and stay in Perform |
| A strip's output the device lacks (`<name> (missing)`) | A strip shows its output missing while the device lacks it |
| `Map Send` (`Map <track> send to <Return>`) | An LFO is mapped to a Send, which shows what it does |
| A Macro on a strip (`<track> Macro <name>`), `Map <track> Macro <name>` (`Map Macro`); `Hide macros`, `Macros` | Macros are mapped, set, named and removed, and shown on the strip |
| `Map <track> volume`, `Map <track> pan` (`Map pan`), `Map <track> mute` | An LFO is mapped to the mixer, and the mappings are set |

## Cue and crossfader (`crossfade_panel`)

| Control | Test |
| --- | --- |
| `Crossfader`, `Cue volume`, `Cue Mix` | A track is cued and faded with the crossfader, without the mouse |
| `Even power`, `Straight`, `Cut` in the menu of the crossfader | Cue and the crossfader are hidden, and stay in Perform |
| `Map crossfader` | Main's volume and crossfader are mapped, and show what moves them |

## Back to Timeline (`back_button`)

| Control | Test |
| --- | --- |
| `Back to Timeline: <track>` | A launched clip takes its track to the Grid, and Back to Timeline brings it back |

## Volume, Mute and Solo of a track (`level_controls`)

| Control | Test |
| --- | --- |
| `S`, `M` and the volume in a strip | Mute and Solo work from the strips; A strip's volume and pan are typed, dragged and reset |
| The same in a row of the Timeline | The switch and Ctrl+T show the Timeline or the Grid, and nothing else changes; Rows select, rename, fold and mix, and are made higher |
| `Map <track> volume` (`Map volume`), `Map <track> mute` (`Map mute`) | An LFO is mapped to the mixer, and the mappings are set |

## Arm, and what comes in (`arm_button`)

| Control | Test |
| --- | --- |
| `Arm` (`<track> arm`) in a strip and in a row; with Ctrl | Inputs are armed and recorded, and their clips grow in the Timeline; Record says when the performance is all it takes, and Ctrl-click arms one track alone |
| The level of the input (`<track> input level`) | Inputs are armed and recorded, and their clips grow in the Timeline |

## The Timeline (`timeline_view`)

| Control | Test |
| --- | --- |
| `Add place here`, in the menu of the ruler | Places are added, named, moved, coloured and deleted with the mouse |
| `Tracks`, the heads of the rows: a click, a double-click for the `Name`, a right-click, the triangle of a Group, the lower edge | Rows select, rename, fold and mix, and are made higher |
| `Row height` | Rows select, rename, fold and mix, and are made higher |
| A clip of the Timeline: dragged, by its middle or an edge, with Ctrl, Shift or Alt; Esc | Clips are dragged, copied, trimmed and slid, and Esc leaves all as it was |
| The handles of a clip's fades, at its upper corners: dragged | Fades are dragged at a clip's corners or typed, and clips that touch crossfaded |
| A clip dragged over `Show Grid` or `Show Timeline`, from the Grid or the Timeline; `Ctrl+C`, `Ctrl+X` and `Ctrl+V` between them | Clips go from the Grid to the Timeline and back, over the switch or by the clipboard |
| Files dropped on a row; a double-click on an empty place | Files are dropped on the Timeline, and a double-click makes a clip |
| Clips and time selected with the mouse; the arrows on what is selected; `Snap` | Clips and time are selected with the mouse, and clips moved with the keys |
| `Clips`, and a click in a row | The clips of the Timeline show what they are; Rows select, rename, fold and mix, and are made higher; Clips and time are selected with the mouse, and clips moved with the keys |
| `Ruler`: a click, and the arrows | A click on the ruler and a typed position go there |
| `What the ruler counts`: `Bars`, `Time` | A click on the ruler and a typed position go there |
| The arrows from clip to clip | The arrows go from clip to clip, and say which it is |
| Shift and the arrows select time; `Return` makes a clip | Shift with the arrows selects time, and Return makes a clip of it; A clip is made, moved, split and automated without the mouse |
| `Loop range`, `Start of the loop`, `End of the loop`: dragged, and with the arrows; `Loop` | The loop range is dragged, switched and undone |
| `Position`, as the ruler has it | A click on the ruler and a typed position go there |
| `Follow` | Follow keeps the position in sight, and waits while the user looks elsewhere |
| `Show all`; the wheel, with Ctrl and with Shift | The Timeline is zoomed and scrolled, and the Project's view is remembered |
| `Rows`, the scroll bar, and the wheel | In the smallest window four rows are in sight, and any is brought there |
| `Time`, the scroll bar | The Timeline is zoomed and scrolled, and the Project's view is remembered |
| `Back` in the head of a track | A launched clip takes its track to the Grid, and Back to Timeline brings it back |
| `Lanes of Main and Returns`, the scroll bar, and the wheel | All lanes with automation are opened at once, each of its own height |
| `Draw` | Automation is drawn by the grid, and with Alt as the hand goes |
| `Use` (`Use by dragging`) | Parts are chosen from three takes with the mouse |
| `Tempo`, which opens the rows | Tempo changes are added, dragged, typed, ramped and deleted with the mouse |

## Tempo and time signature along the Timeline (`tempo_rows`)

| Control | Test |
| --- | --- |
| `Tempo changes`: a double-click on an empty place or a change, a drag; `Ramp to the Next`, `Type Tempo...` with `Tempo from here`, `Delete Tempo Change` | Tempo changes are added, dragged, typed, ramped and deleted with the mouse |
| `Time signature changes`: the arrows, with Ctrl, Return with `Time signature from here`, Delete; `Type Time Signature...`, `Delete Time Signature` | Time signatures are added, moved, typed and deleted with the keys, and the ruler counts by them |
| `Add tempo change here`, `Add time signature here`, in the menu of the ruler and the rows | Tempo changes are added, dragged, typed, ramped and deleted with the mouse; Time signatures are added, moved, typed and deleted with the keys, and the ruler counts by them |
| `+` (`Add tempo change`, `Add time signature`) | A tempo typed against the Timeline is held until its release; Time signatures are added, moved, typed and deleted with the keys, and the ruler counts by them |

## The places of the Timeline (`place_flags`)

| Control | Test |
| --- | --- |
| `Places`: a click on a flag, a drag; `Go There`, `Loop to the Next Place`, `Rename Place...` with `Place name`, `Colour`, `Stop Here`, `Delete Place` | Places are added, named, moved, coloured and deleted with the mouse |
| `Do Not Go There`; a click on a flag that waits | Places are added and gone to with the keys, also while it plays |
| `Places`: the arrows, with Ctrl, Return, F2, Delete | Places are added and gone to with the keys, also while it plays |

## The points of a lane (`curve_view`)

| Control | Test |
| --- | --- |
| `Points: <lane>`: a double-click on an empty place or a point, a drag of a point, of a line with Alt, and over an empty place | A lane is opened for any parameter of a track, and its points made with the mouse; Points are moved, bent, held, typed and deleted with the mouse |
| `Points: <lane>`: the arrows, with Ctrl and Shift, Ctrl+Return, Delete, Ctrl+A | Points are made, moved and deleted with the keys |
| `Hold`, `Straight Line`, `Type Position and Value...` with `Position of the point` and `Value of the point` | Points are moved, bent, held, typed and deleted with the mouse |
| `Delete Point`, `Delete Points`, `Select All Points`; `Copy`, `Paste`, `Duplicate` in the menu | The menu of a lane deletes a point or all of them, and copies and pastes |
| `Points: <lane>`: a drag while `Draw` is on | Automation is drawn by the grid, and with Alt as the hand goes |
| `Time selected`, and the handles of its frame: `Stretch at the start`, `Stretch at the end`, `Scale from below`, `Scale from above`, `Skew at the start`, `Skew at the end`; `Insert Shape`, with a shape and its cycles; copied, pasted and doubled with the keys | The time selected in a lane is filled, stretched, scaled, copied and simplified |
| `Simplify` | A lane is simplified from its menu |

## The lanes of the Timeline (`lane_rows`)

| Control | Test |
| --- | --- |
| `Points: <lane>` | A lane is opened for any parameter of a track, and its points made with the mouse |
| `Lanes: <track>` | A lane is opened for any parameter of a track, and its points made with the mouse; All lanes with automation are opened at once, each of its own height |
| `+ Lane` (`Add lane: <track>`) | A lane is opened for any parameter of a track, and its points made with the mouse |
| `Show all with automation` | All lanes with automation are opened at once, each of its own height |
| `Lane: <lane>`: a click, and its lower edge | Points are made, moved and deleted with the keys; All lanes with automation are opened at once, each of its own height |
| `Close Lane` in its menu | All lanes with automation are opened at once, each of its own height |
| `Close lane: <lane>` | Show Automation opens the lane of a control, whose sign leads there |
| `Delete Automation` | Show Automation opens the lane of a control, whose sign leads there |
| `Release` (`Release lane: <lane>`) | A lane says that it is held, rests or is driven |

## The colours in a menu (`colour_menu`)

| Control | Test |
| --- | --- |
| `Colour` with `Default` and the colours | Takes are chosen, named, copied and deleted with the keys and their menu; Tracks are added, renamed, coloured, moved, copied and deleted |

## The takes of a track (`take_rows`)

| Control | Test |
| --- | --- |
| `Takes: <track>` | Parts are chosen from three takes with the mouse |
| `Listen` (`Listen: <track>, <row>`), `Use` (`Use: <track>, <row>`) | Parts are chosen from three takes with the mouse |
| `Takes: <track>, <row>`: a click, a drag, a double-click, and the lower edge of its head | Parts are chosen from three takes with the mouse |
| `Takes: <track>, <row>`: the arrows, with Shift, Return, Escape, Delete | Takes are chosen, named, copied and deleted with the keys and their menu |
| `Use Take`, `Rename Take...` with `Name of the take`, `Colour` (`Default` and the colours), `Copy Take`, `Delete Take`, `Delete Unused Takes` in its menu | Takes are chosen, named, copied and deleted with the keys and their menu |

## The detail area (`detail_area`)

| Control | Test |
| --- | --- |
| `Show the mappings` (`Mappings`) | A knob and a pad are mapped, a range is changed and a mapping removed |
| `Show the chain` (`Chain`), `Show the clip` (`Clip`), `Show the Scene` (`Scene`), `Show the CV` (`CV`) | The lower area shows what is selected |
| `All modules` | The strips of the CV tab fold, move to other rows, and lead to their settings |
| `Cancel mapping` | A Source is mapped and removed from its menu in the left panel, and Esc ends the wait |
| `Release all` | What a Range sets is taken over by hand and released |
| In Perform `Show the controls` (`Controls`), `Show the Devices` (`Devices`) | Devices are switched, frozen and cleared one by one in Perform |
| `Fill the window` (`Fill`), `Height of the lower area` | The areas of the window are folded, dragged and remembered |

## The CV tab: its strips and jacks (`cv_view`)

| Control | Test |
| --- | --- |
| `+ CV module` with every kind; `Clip Modulation` is greyed out there, as it is added in a clip | Every kind of module is in the menu, and its strip has its jacks and their ranges |
| The jacks, such as `<module> Out` and `<track>: Notes in`: a drag to another, and off it | Random notes are patched with cables, from Noise to the track |
| The jacks with the keys: `Patch From` with the modules, `To <jack>` and `From <jack>` with `Invert`, `Remove Cable` | A cable is patched, turned over and removed without the mouse |
| `Patch To`, and of a cable `Strength` (`100%`, `75%`, `50%`, `25%`, `10%`), `Show in Scope`, `Go to <module>` | A cable has a strength, and its menu leads to the other end and to the Scope |
| `Carry Notes`, `Carry CV` of a cable | Random notes are patched with cables, from Noise to the track |
| `Goes To` in the menu of a strip, with `<destination> strength`, `<destination> by octaves`, `Invert <destination>` and `Remove <destination>` | Where a module goes folds out of its strip |
| `Range` (`Range <range>`) in the menu of an output, with `Usual` and the others | Every kind of module is in the menu, and its strip has its jacks and their ranges |
| `A Control...` in the menu of an output, and `A control` at the right | A control of the window is picked for an output |
| `Open <module>`, `Fold <module>`, `Go to <module>` beside the tabs, `<module> menu` with `All Settings and Mappings`, `Move Left`, `Move Right`, `Move to the Row Above`, `Move to the Row Below`, `Duplicate`, `Remove` | The strips of the CV tab fold, move to other rows, and lead to their settings |
| `CV of the track`, `CV of the Project` (`Project`) | The CV of the Project is patched into that of a track |
| `<module> on`, `<module> <setting>`, `<module> <note>` of a Quantizer | A module is set on its strip |
| `Scope` | The Scope shows an LFO and a gate, and reads a voltage while it holds |
| `Add <part>`, `Remove Last <part>` in the menu of a module | Rows of gates are drawn |
| `Record Voltage...` in the menu of an output's jack | A voltage is armed at its jack and recorded into the Lane of what it moves |
| `Per Voice` in the menu of a module | A module gets a copy for each voice, and its cable into one without says mono |

## The mappings of controllers (`controller_map_view`)

| Control | Test |
| --- | --- |
| `What to do now`, `Last moved`, `Nothing mapped` | A knob and a pad are mapped, a range is changed and a mapping removed |
| `What it moves` | None: only text, which the model's test reads ("A click and a turn of a knob map it, as one undo step") |
| `Map a block of pads` | A block of pads is mapped by its corners, and Lock holds mapping back |
| `Map a command...` | Controllers are mapped without the mouse |
| `Map a switch...`; a mapping's `<control> to <what> also plays` | A button solos a track and taps the tempo, and its notes can play as well |
| `Done`; a mapping's `<control> to <what> from`, `<control> to <what> to`, `<control> to <what> step`, `<control> to <what> mode`, `<control> to <what> now`, `Remove <control> to <what>` | A knob and a pad are mapped, a range is changed and a mapping removed |
| `<control> to <what> kept in`, `<control> to <what> moves` | Controllers are mapped without the mouse |

## Where a module goes (`mapping_list`)

| Control | Test |
| --- | --- |
| `<destination> strength`, `<destination> by octaves` (`1 V/oct`), `Invert <destination>` (`Invert`), `Remove <destination>` | Where a module goes folds out of its strip |

## The CV modules that are drawn on (`cv_editors`)

| Control | Test |
| --- | --- |
| `<module> + Segment`, `<module> Steps`, `<module> Loop`, `<module> For ever`, `<module> From zero`; the ends and the names of the segments, and the line of the loop | A curve of segments is drawn, looped and changed with the keys |
| `<module> Add keyframe`, `<module> + Channel`, `<module> channel <number> name`; the keyframes on their line, and their levels in the lanes; `Add Channel` and `Remove Last Channel` in the menu | Keyframes are made, dragged, copied and turned in their lanes |
| `<module> + Row`, `<module> Draw gates`, `Draw ties`, `Draw length`, `Draw velocity`, `Draw chance`, `Draw repeats`; the steps; `<module> row <number> name`, `steps` and `note`; `Add Row` and `Remove Last Row` in the menu | Rows of gates are drawn |

## The Scope (`scope_window`)

| Control | Test |
| --- | --- |
| `Scope` in the CV tab; a jack dragged into it, and `Show in Scope` in the menu of a jack or a cable | The Scope shows an LFO and a gate, and reads a voltage while it holds |
| `Scope time`, `Scope volts`, `Scope starts`, and the mark of the start voltage | The Scope shows an LFO and a gate, and reads a voltage while it holds |
| `Hold the Scope` (`Hold`), and the pointer over the `Scope picture`, which gives the `Scope reading` | The Scope shows an LFO and a gate, and reads a voltage while it holds |
| `Trace <number>` with `Follow What Is Selected`, `Hardware CV Out`, `Read as Notes`, `Remove Trace` | The Scope shows an LFO and a gate, and reads a voltage while it holds |
| `Show` in the menu of a trace, with the outputs of each track (`Project`) | The Scope compares CV of different tracks, in groups with names |
| `Scope group`, `New group` (`+`), `Name of the group`; `Group menu` with `Rename Group`, `Duplicate Group`, `Remove Group` | The Scope compares CV of different tracks, in groups with names |

## The lower area in Perform (`perform_view`)

| Control | Test |
| --- | --- |
| A tile of a control (`<name>`), its choices, `Map <name>` | Controls are chosen for Perform with a right-click, and played there |
| `More in Perform` | The Macros of the first Stack are in Perform, and more rows as it is made taller |
| `<Device> on`, `<Device> Freeze` (`Freeze`), `<Device> Clear` (`Clear`, `Clear sound`), `Clear sound of <track>` (`Clear sound of the track`) | Devices are switched, frozen and cleared one by one in Perform |

## The left panel (`left_panel`)

| Control | Test |
| --- | --- |
| `left panel` (`Open left panel`, `Fold left panel`) | The areas of the window are folded, dragged and remembered |
| `<module>`, `This track`, `Notes and voices`, `Project`, `Add to this track` (`+ Add`), `Add to the Project` | The left panel lists the Sources in groups that fold, and adds to them; The lower area shows what is selected |
| `Map` and `Remove` in a module's menu | A Source is mapped and removed from its menu in the left panel, and Esc ends the wait |
| `CV`, `Browser`, `Open the browser`, `Width of the browser` | Devices are dragged from the browser, which can be made wider |
| `Hardware CV outs`, `CV <number> <name>` | The left panel shows the voltage at each CV output |

## Patch view (`patch_view`)

| Control | Test |
| --- | --- |
| `Patch view`: a jack of a module, of a control: dragged to one of the other | A cable is dragged from jack to jack, and its plug moved and pulled out |
| A plug: dragged to another jack, off its jack | A cable is dragged from jack to jack, and its plug moved and pulled out |
| `Which one?` | A plug for several mappings asks which one is pulled out |
| A jack: clicked | A plug for several mappings asks which one is pulled out; Patch view shows the cables of one Source or of all |
| A label of what is out of sight | A cable to what is out of sight ends in a label that leads there |
| `<number> more` | Cables to more than there is room for share a label, which lists them |

## A Scene (`scene_view`)

| Control | Test |
| --- | --- |
| `Scene`, `Sets the tempo` (`Tempo`), `Scene tempo`; `Sets the time signature` (`Time signature`), `Scene beats in a bar`, `Scene beat length`; `Scene shown` | A Scene sets the tempo and the time signature as it starts |
| `Scene name`, `Scene colour` (`Default`), `Launch` (`Launch the Scene`), `Capture playing clips`; `Launching it does this` | The Scene tab sets a Scene, launches it and says what that does |
| `Scene tempo ignored` | None: it needs a MIDI clock; "While a MIDI clock is followed a Scene's tempo is ignored" checks when it shows |

## Recording a voltage (`voltage_panel`)

| Control | Test |
| --- | --- |
| `Recording a voltage`, `Voltage that is recorded`, `Armed`; `Lane`, `Clip Modulation`, `Audio`; `Record into`, `About this way to record`; `One`, `Per voice`, `About its cables` | A voltage is armed at its jack and recorded into the Lane of what it moves |

## The chain (`chain_view`)

| Control | Test |
| --- | --- |
| `+ Device`; an Instrument's `Replace...` (`Choose`), its round switch (`Power`), and `Remove` in its menu (`Device menu`) | An Instrument is chosen, switched off, replaced and removed |
| `Show Automation of <parameter>` in the menu of a plugin | The parameter last moved in a plugin's window has its lane opened from the card |
| An Instrument's and an Effect's `A` and `B` (`State A`, `State B`), and `Copy to the other state` in its menu | A device is switched between its states A and B, which are made the same |
| An Effect's round switch (`Power`), and `Move left`, `Move right`, `Remove` in its menu (`Device menu`); its `Caption` and `State` | Effects are added, moved, switched off and removed |
| `Move to` and `Rename...` in the menu of a card (`Device menu`), and a card dragged by its `Caption` onto a track; the window `Rename Device` with its `Device name` | A card is renamed, and goes to another track by its menu and by the mouse |
| `Duplicate` in a card's menu; a card is dragged by its head | A card is dragged by its head, and copied from its menu |
| The `Picture` of the EQ, the Filter, the Delay and the Reverb | A card has its picture when the area is tall enough |
| A card is folded and opened (`Fold`, `Open`) | Cards are folded, and eight of them fit beside each other |
| The strip of the `Whole chain` in the row of the tabs (`Chain`), over the `Cards` | The strip of the whole chain goes to a Device |
| An effect of Evenflow's own, such as the Utility: its settings (`Sides`, `Phase Left`, `Width`, `Gain`) | The utility is set from its card |
| The EQ's settings (`Low`, `Mid`, `High`, `Kill Low`, `Kill Mid`, `Kill High`, `Low Split`, `High Split`, `Slope`) | The EQ is set from its card |
| The parametric EQ's numbers (`Band `1 to 8), the controls of the band chosen (`1 On` ... `8 Sides`) and `Output` | The parametric EQ is set from its card |
| The parametric EQ's picture (`Parametric EQ graph`): its bands' handles, `Listen`, and `Spectrum` (`After`, `Before`) | The parametric EQ's bands are dragged on its picture, and one is heard alone |
| An effect of Evenflow's own, such as the Delay: its settings (`Sync`, `Link`, `Left Note`, `Right Note`, `Left Time`, `Right Time`, `Offset`, `Change`, `Ping-pong`, `Feedback`, `Low Cut`, `Low Cut Freq`, `High Cut`, `High Cut Freq`, `Freeze`, `Mix`) | The delay is set from its card |
| The Filter: `Type`, `Slope`, `Frequency`, `Resonance`, `Drive`, `Envelope`, `Attack`, `Release`, `LFO`, `LFO Wave`, `LFO Sync`, `LFO Cycle`, `LFO Rate`, `Stereo Phase`, `Mix` | The filter is set from its card |
| The Classic Filter: `Character`; of its characters `Type`, `Frequency`, `Resonance`, `Peak`, `Low Cut`, `Low Cut Resonance`, `Shape`, `Band Pass`, `Open`, `Decay`, `Mode`, `Bass Compensation`; `Drive`, `Quality`, `Mix` | The Classic Filter is set from its card, which goes by its character |
| The Compressor's settings (`Threshold`, `Ratio`, `Ratio inf:1`, `Knee`, `Attack`, `Release`, `Auto Release`, `Detect`, `Make-up`, `Auto Make-up`, `Look Ahead`, `Mix`) and its graph (`Compressor graph`) | The compressor is set from its card |
| The Limiter: `Gain`, `Ceiling`, `Release`, `Auto Release`, `Between Samples`, `Look Ahead`, `Link`, and its graph (`Limiter graph`); the Gate: `Threshold`, `Hysteresis`, `Range`, `Attack`, `Hold`, `Release`, `Look Ahead`, `Turn Over`, `Mix`, and its graph (`Gate graph`) | The limiter and the gate are set from their cards, and show what they take off |
| The Saturator: `Drive`, `Colour`, `Bias`, `Curve`, `Same Loudness`, `Output`, `Quality`, `Mix` | The saturator is set from its card, and shows its curve |
| The Distortion: `Drive`, `Low Cut Freq`, `Gain 1`, `Curve 1`, `Tightness`, `Gain 2`, `Curve 2`, `Low`, `Middle`, `High`, `Crush`, `Bits`, `Rate`, `Speaker`, `Output`, `Quality`, `Mix` | The distortion is set from its card |
| The Chorus: `Voices`, `Delay`, `Depth`, `Feedback`, `Width`, `Low Dry`; the Phaser: `Stages`, `Frequency`, `Depth`, `Follow Input`, `Feedback`; the Flanger: `Delay`, `Depth`, `Feedback`, `Through Zero`; and of each `LFO Wave`, `LFO Cycle`, `LFO Sync`, `LFO Rate`, `Stereo Phase`, `Mix` | The chorus, the phaser and the flanger are set from their cards |
| The Reverb: `Pre-delay`, `Size`, `Decay`, `Early`, `Density`, `Damping Low`, `Damping Low Freq`, `Damping High`, `Damping High Freq`, `Low Cut`, `High Cut`, `Width`, `Freeze`, and `Mix` | The reverb is set from its card |
| `Map <setting>` (`Map here`) on such a setting | A setting of Evenflow's own effect is mapped in the chain |
| `Looking for plugins...` | A scan that takes long shows how far it is |
| `No plugins of this kind found`, `Nothing to choose from` | A menu with nothing to choose from says so |
| `Parameters...` | A plugin's parameters are set and mapped in a window of their own |
| `Editor` | Plugins open windows of their own, shown and hidden together; A plugin without a window says so |
| `Outputs...` folds out a part (`Outputs`): how many are not heard (`Outputs not heard`), `Add tracks for outputs` | A plugin's further outputs go to tracks of their own, or are chosen as inputs |
| A plugin's sidechain: `Track`, `No track`, `None: only what it plays`, `Tap point`, `Gain`, `Listen`, `1 block late` (`Heading`); `Sidechain` folds and opens (`Open Sidechain`) | A plugin's sidechain is set up from its card |
| A compressor's and a filter's sidechain: the same card, and their settings `Sidechain Mix`, `Sidechain Low Cut`, `Sidechain Low Cut Freq`, `Sidechain High Cut`, `Sidechain High Cut Freq` | A compressor's and a filter's sidechains are set from their cards |
| Reload, after a crash | A plugin that crashes is listed and reloaded |
| `Pitch and gate device (CV)` (`Pitch and gate`): `1 voice` (`Voices`), `Rotate` (`Voice allocation`), and for each `Voice `its `Pitch output`, `Gate output`, `Velocity output`, `Pressure output`, `Slide output` | The pitch and gate device has voices, outputs and settings |
| `Hardware Instrument`: `MIDI port`, `MIDI channel`, `Audio in`, `Measure`; and `Audio in` and `Measure` of `Pitch and gate` | A Hardware Instrument is joined to a port and an input |
| `Hardware Effect`: `Audio out`, `Audio in`, `Measure`, `Level out`, `Level in` | A Hardware Effect is joined to an output and an input |
| `Pitch table` of a `Voice `, where its output has one | A voice of the pitch and gate device takes a pitch table |
| `Tune voices...` (`Tune voices`) | A voice is tuned with the space bar alone |
| `Map pitch`, `Added to the pitch`, `Map Level`, `Level now` | A CV level and a voice's pitch are mapped in the chain |
| `CV level` in the menu of `+ Device`: `Output`, `Sound as a voltage`, `Level`; `Clock`: `Rate`, `Pulse width`, `Pulse width unit` (`%`, `ms`), `Reset output`, `Reset width`, `Run output`; `Remove` in the menu of either | CV level devices and clocks are set up |
| The card of `Notes`: `MIDI in` with `All ports`, `All ch`, `Auto` and `Placed as heard` in its menu; `MIDI out` with `No port`, `Ch 1`, or `MPE` and its zone (`MPE zone`: `Channels for notes`, `Bend range`) | What a MIDI Track plays from and sends to is chosen |
| The tracks in the menus of `All ports` and `No port` | A MIDI Track takes another's notes, and plays its Instrument |
| A long chain scrolls | A device just added is in sight |
| `MIDI effects` in the menu of `+ Device`, with `Note length` and `From Preset`; the menu of a card, with `Move left`, `Move right` and `Remove`; `Before its MIDI effects` in the menu of a `Monitor`; `Notes to Clip` in the *Transform* menu of the notes | MIDI effects are added, moved and written into a clip |
| `Chord`, `Scale` and `Random` under `MIDI effects`, with their notes on keys | Chord, Scale and Random show their notes on keys |
| `Effect Stack` in the menu of `+ Device`; a Stack's card with its switch, `Open`, and its menu `...` (`Device menu`: `Unstack`, `Move left`, `Move right`, `Duplicate`, `Remove`) | Effect Stacks are added, opened, layered and left |
| `Presets` on the card of an Instrument, an effect or a Stack | Presets are saved, loaded, added and made the default from a card |
| An Effect Stack's `Duplicate` | An LFO is moved to a Stack, which is copied with it |
| `Instrument Stack` in the Instrument's menu, and its card's `Choose` (`Replace...`); a click and a Shift-click on a device's card, `Stack these`, and a Stack's `Unstack` | Devices are selected, stacked and unstacked, and an Instrument Stack is chosen |

## An open Stack (`open_stack`)

| Control | Test |
| --- | --- |
| The `Path` with `Out` and `+ Layer`; in the list of `Layers` each `Layer `with its `Layer name`, and a click on it; its menu `...` (`Layer menu`: `Duplicate`, `Move earlier`, `Move later`, `Colour`, `Default`, `Remove`) | Effect Stacks are added, opened, layered and left |
| The steps of the path of an open Stack, `Presets` on it | A Stack in a Stack is opened, and left by the path |
| `Copy` in a Layer's menu | Devices, Layers, Modulators and tracks are copied and pasted |
| A Layer's strip: `Layer volume`, `Layer pan`, `M`, `S`, and its meter `Layer level` | A Layer's strip is set, and its meter shows what it plays |
| A click on another Layer's zone | A click on another Layer's zone shows that Layer |
| Their `Zones`: `Keys`, `Velocity`, `Selector`, `Lowest`, `Highest`, `Fade in`, `Fade out`, and a drag of each one's handle over the keyboard or the ruler | A Layer's zones are dragged over a keyboard, and typed |
| The path's `+ Macro`; in the column `Macros`, a Macro's tag (`Go to <name>`), `<name> value`, `Map <name> value` | Macros are mapped, set, named and removed, and shown on the strip |
| The path's `Layer Selector`, `Map Layer Selector`, `Layer Selector now`, and `Spread zones` | The Layer Selector is moved, mapped and spread over the Layers |
| `Map Layer volume`, `Map Layer pan`, `Map mute`, `Layer volume now`, `Layer pan now`, `Layer mute now` | A Layer's volume, pan and mute are mapped in the chain |

## Files of one's own, in a menu (`own_files_menu`)

| Control | Test |
| --- | --- |
| `Rename...`, and what takes one away | A preset of one's own is renamed and taken away from a card's menu; The Project and a track are tuned in the window Tuning |

## Presets (`preset_menu`)

| Control | Test |
| --- | --- |
| The presets in the menu of `Presets`, `Save...`, `Save as Default`, `Forget the Default` | Presets are saved, loaded, added and made the default from a card |
| `Save Preset`: `Preset name`, `Save`, `Cancel`; `Replace the preset?`: `Replace`, `Cancel` | Presets are saved, loaded, added and made the default from a card |
| `Your Presets` in the menu of `Presets`, with `Rename...` and `Move to Trash` for each; `Rename Preset`: `Preset name`, `Rename`, `Cancel` | A preset of one's own is renamed and taken away from a card's menu |
| `From Preset` in the menus of `+ Device` and of the Instrument, with a menu for each kind | Presets are saved, loaded, added and made the default from a card |
| `Evenflow`: the presets that come with an effect, in both menus | The presets that come with an effect are in its menus |
| `No presets yet` | None: a line that does nothing, where there are no presets |

## The clip (`clip_view`)

| Control | Test |
| --- | --- |
| `Reversed` | A clip is reversed from the menu, and in its tab |
| Name, `Colour` (`Track's`, `Track's colour`), `Active`, `Declick`, `Launch mode`, `Launch quantization` (`Global`), `Velocity to volume`, `Legato` | A clip's name, colour and launch settings are set |
| Start, End, `Loop`, Loop start, Loop length, `Time signature` (`Project's`) | A clip's region and loop are typed |
| Of a clip on the Timeline: `Position`, `Length`, `Fade in`, `Fade out`, their curves, `Crossfade`, `Crossfade shape` (`Equal power`, `Equal gain`) | Fades are dragged at a clip's corners or typed, and clips that touch crossfaded |
| `Gain`, `Transpose`, `Detune`, `Stretch`, `Stretch mode`, `Formants` (`Keep formants`) | A clip's gain, pitch and Stretch mode are set |
| Source tempo, `/2` (`Halve the tempo`), `x2` (`Double the tempo`), `Fit to bars` (`Fit to`) | The source tempo is typed, halved, doubled and fitted to bars |
| `Waveform`: Ctrl-clicked | A clip is played from a place in it, and nudged |
| `Waveform`: its Anchors dragged, `Add Anchor here`, `Delete Anchor`, `Set downbeat here` | Anchors are added, slid, moved and deleted on the waveform |
| `Waveform`: the wheel, with Ctrl and without; Ctrl with + and -; `Show the whole waveform` | The waveform is zoomed, scrolled and shown whole again |
| `Waveform`: `Start handle`, `End handle`, `Loop start handle`, `Loop end handle`, `Loop handle` | The start, the end and the loop are dragged over the waveform |
| `Waveform`: dragged where no Anchor is, or Shift with the arrows; `Crop` there | A part of the waveform is selected, and the clip cropped to it |
| `Add Anchor here`, `Set downbeat here`, `Delete Anchor` as buttons, for the place chosen | The Anchor chosen is worked on with the buttons over the waveform |
| `Sensitivity`; `Waveform`: the marks of its transients dragged, `Add transient here`, `Delete transient` | Transients are shown over the waveform, and added, dragged and deleted there |
| `Fit to bars` or the waveform: `Find the tempo again`, `Follow the beats` (`An Anchor on every bar`, `An Anchor on every beat`) | The tempo of a clip is found again, and its beats followed |
| `Cut at`, `Slice length`, `Fill` | A clip is cut into slices, which the waveform shows, and how they play is set |
| `Groove` of a clip in Slices, `Groove timing`, `Quantize first`, `Groove random`, `Write groove`, `Groove from this...` with its grids | A groove moves the slices of a clip, and is taken from any audio clip |
| `Anchors on all`, `Quantize`, `Quantize to`, `Quantize strength` | Anchors are set on the transients, and the hits quantized, from the bar over the waveform |
| `Link file...`, `Search a folder...` | The clip view tells why a clip is silent and links its file |
| `Notes`, the note editor of a MIDI clip | Notes are added and deleted in the note editor |

## The curves of a clip (`clip_curves`)

| Control | Test |
| --- | --- |
| `Curve` (`None`), `+ Clip Automation`, `Length` (`Length of the curve`), `Draw` (`Draw in the clip's curve`), `Points: <parameter>` | A clip's Clip Automation is chosen, drawn and given a length under the waveform |
| `Chance` (`Chance below the notes`) | The pages of a MIDI clip have its scale and the tools for its notes |
| `Velocities`, `Controller` and `Curve` (`… below the notes`), `Which controller`, `Points: <controller>` | The velocities, a controller or a curve show below the notes |
| `Note` (`Note below the notes`), `Which of the note`, `Shown` (`Range of the bend`), `Points: Bend`, `Points: Pressure`, `Points: Slide` | One note of a chord is bent, and its bend thinned and cleared |
| `Points: <parameter>` under the notes of a MIDI clip | A clip's curve is under its notes, and stays there as they are zoomed |
| `+ Clip Modulation`, `Points: <module>` in both tabs | A clip's curve for Clip Modulation is drawn under it, and in the Source tab |

## A Next Action (`next_action_editor`)

| Control | Test |
| --- | --- |
| `Next Action`, `Next Action A`, `Chance of A`, `Next Action B`, `Next Action time` (`Played`, `After`), `Times played`, `Time after launch` | A clip's Next Action is set and carried out; A Scene's Next Action is set and carried out |

## The pages of a MIDI clip (`note_tabs`)

| Control | Test |
| --- | --- |
| `Clip`, `Scale`, `Tools` (`… page`) | The pages of a MIDI clip have its scale and the tools for its notes |
| `Scale`, `None`, `Own choice`, `Root`, `C`..`B` (`… in the scale`), `Fit to scale`, `For new clips too`, `Octave up`, `Octave down`, `Step up`, `Step down` | The pages of a MIDI clip have its scale and the tools for its notes |
| `Groove` (`Groove page`; the list), `Groove timing`, `Groove velocity`, `Quantize first`, `Groove random`, `Groove amount`, `Write groove`, `From this clip...` with its grids | A groove is taken from a clip and put on another |
| `Remove one...` with the grooves of one's own (`None but those of Evenflow`), and its question | A groove of one's own is removed on the page Groove, and its clip plays without |
| `Map Groove amount`, `Groove amount now` | The amount of groove is mapped, and shows what moves it |
| `To` (`Quantize to`), `Moves` (`Quantize moves`: `Starts`, `Ends`, `Both`), `Strength` (`Quantize strength`), `Swing` (`Quantize swing`), `Leave near ones` | The pages of a MIDI clip have its scale and the tools for its notes |
| `Starts` (`Humanize starts`), `Velocities` (`Humanize velocities`), `Humanize` | The pages of a MIDI clip have its scale and the tools for its notes |
| `Split`, `Join`, `Legato`, `Lengths...` (`Lengths`), `Reverse`, `Turn over`, `Twice`, `Half`, `Switch off`, `Switch on`, `Group`, `Ungroup`, `Velocity spread` | The pages of a MIDI clip have its scale and the tools for its notes |
| `Quantize`, `Chance`, `Repeats` | Notes are quantized, folded and given a chance without the mouse |
| `Make` (`Make page`), `Make rhythm`, `Make line`, `Make chords`, their settings, `Chords on` | A rhythm, a line and chords are made, and made again |

## Removing a groove (`groove_removal`)

| Control | Test |
| --- | --- |
| `Remove`, `Keep`, where it is asked first | A groove of one's own is removed on the page Groove, and its clip plays without |

## The note editor (`note_editor_view`)

| Control | Test |
| --- | --- |
| `Fold` (`All pitches`, `Used`, `Scale`) | Notes are quantized, folded and given a chance without the mouse; A clip gets a scale, its notes are fitted, folded and transformed, from the menu |
| `Behind` | The clips that play with one are seen behind its notes |
| The ruler, Ctrl-clicked | A clip is played from a place in it, and nudged |
| A double-click adds a note or deletes it; Delete and Backspace | Notes are added and deleted in the note editor |
| A click, a rectangle, Shift, Ctrl+A, Escape | Notes are selected by clicks, a rectangle and the keys |
| Notes dragged, copied by a drag with Ctrl, and moved by the arrow keys | Notes are moved and copied |
| `Notes`: `Start handle`, `End handle`, `Loop start handle`, `Loop end handle`, `Loop handle` | The start, the end and the loop are dragged over the notes |
| `Cut`, `Copy`, `Paste`, `Duplicate` of notes, by the keys, the menu Edit and the menu of the notes | Notes are duplicated, cut and pasted, also into another clip |
| `Snap`, and Alt | Snapping is ignored for one drag, or switched off |
| A note's edges dragged | A note's edges are dragged |
| `Velocity`, and the velocity lane | Velocities are dragged, typed and changed together |
| `Grid step`, and zooming with the wheel | The grid step is chosen, or follows the zoom |
| `Preview` | Notes are heard as they are worked on, once preview is on |
| The menu of the notes: `Switch Off`, `Switch On`; `Quantize to`, `How to Quantize` with `Grid` and `Moves`; `Humanize`, `How to Humanize` with `Starts by up to` and `Velocities by up to`; `Split Here`, `Split into`, `Join`, `Delete` | Notes are quantized, humanized, split, joined and switched off, from the menu |
| `Expression` in *Transform*: `Thin within <n> %`, `Clear` | One note of a chord is bent, and its bend thinned and cleared |
| `Transform` with `Lengths` and `Velocities`, `Scale` with `Root`, `Own Choice` and `For New Clips Too`, and `Show`, in the menu of the notes | A clip gets a scale, its notes are fitted, folded and transformed, from the menu |
| `Chance`, with `Velocity Spread`, `Repeats` and the chance groups, in the menu of the notes | A note is left to chance, repeated and put in a group from the menu |

## The CV tab (`modulation_view`)

| Control | Test |
| --- | --- |
| A Stack in the menu of `Move to`, and its Modulators (`<Stack>: <name>`) | An LFO is moved to a Stack, which is copied with it |
| `+ CV module`, with `Project` in its menu, `Remove <module>` | LFOs are added to a track and to the Project, and removed |
| A Macro's `Macro name`, `Macro colour`, `Set default` | Macros are mapped, set, named and removed, and shown on the strip |
| `Retrigger` | An LFO's settings are set from its row and its panel; Envelopes are added, set and triggered from their panel |
| `Map` (`Map <module>`), `Cancel`, `Mappings title`, `Destination <name>`, `Offset` and `Range` (`<mapping> as an Offset`, `<mapping> as a Range`), `Remove <name>` | An LFO is mapped to the mixer, and the mappings are set |
| `1 V/oct` (`<mapping> by 1 V/oct`), `<mapping> moves`; on a CV level: `<module> strength`, `Invert <module>`, `Remove <module>` | A CV level and a voice's pitch are mapped in the chain |
| `Map <mapping>`'s strength | A mapping's strength is mapped to another LFO |
| `+` (`Move <mapping> strength`) | A mapping's strength is moved by a Source picked from a menu |
| `Touched parameter` | The parameter touched in a plugin's window is mapped |
| `Step value`, `<` (`Shift steps left`), `>` (`Shift steps right`), `Count`, `Step count` | Step sequencers are added, drawn and set from their panel |
| `Reseed` | Random Modulators are added, set and reseeded from their panel |
| `Per voice`, `Note <value>` (`Note velocity`, `Note pitch`, `Note random`, `Note bend`, `Note pressure`, `Note slide`, `Note release`), `<mapping> voices` | A Modulator is switched to one for each voice, and its mappings say they are mono; A plugin's parameters are set and mapped in a window of their own; A CV level and a voice's pitch are mapped in the chain |
| `<mapping> lateness` | A mapping that cannot be in time with its follower says how late it is |
| `LFO name`, `On`, `Colour` (`Default` and the colours), `Duplicate` (`With Its Mappings`, `Without Mappings`), `Move to` (the owners) | A Modulator is named, coloured, switched off, duplicated and moved |
| `Presets` | A Modulator's settings are saved as a preset and loaded onto another |
| `About this module` | None: only a line of text |
| `Clip Modulation` in the menu of `+ CV module` | Clip Modulation is added to a track, set and mapped |

## The settings of a module (`source_settings`)

| Control | Test |
| --- | --- |
| An LFO's `Sync`, `Rate`, `Hold`, `x10` and its other settings | An LFO's settings are set from its row and its panel |
| An envelope's `Mode`, `Loop`, `Trigger`, `From zero`, `Legato` and its other settings | Envelopes are added, set and triggered from their panel |
| A step sequencer's `Direction`, `Length`, `Sync`, `Trigger` and its other settings | Step sequencers are added, drawn and set from their panel |
| A random Modulator's `Algorithm`, `Length`, `Sync`, `Trigger` and its other settings | Random Modulators are added, set and reseeded from their panel |
| A follower's `Follows`, `Tap point`, `Detect`, `Scale`, `Cut lows`, `Cut highs`, `Sync`, `Delay Note` and its other settings | Followers are added and set from their panel |
| Clip Modulation's `Level`, `Bias`, and `Clip Modulation` under `+ CV module` | Clip Modulation is added to a track, set and mapped |
| A Macro's `Value`, `Map Value`, `Value now` | Macros are mapped, set, named and removed, and shown on the strip |

## The pictures of a module (`source_displays`)

| Control | Test |
| --- | --- |
| `Waveform` (`Sine`, `Triangle` and the others) | An LFO's settings are set from its row and its panel |
| `Steps` (a stroke draws, a click picks), `Step <number>` | Step sequencers are added, drawn and set from their panel |
| `Output` | A Modulator is named, coloured, switched off, duplicated and moved |
| `Envelope`, `LFO` | None: only a picture |

## The tags of the modules (`source_tags`)

| Control | Test |
| --- | --- |
| `Jack` | A cable is dragged from jack to jack, and its plug moved and pulled out |
| `Automation`, the bent line | Show Automation opens the lane of a control, whose sign leads there |
| `Moved by <tags>` | The tag at a control lists what moves it, and leads to each |
| `Release <tag>` (`Release`, or the tag where there is no room) | What a Range sets is taken over by hand and released |
| `Map <control>` (`Map here`) | An LFO is mapped to the mixer, and the mappings are set |
| `Tag` | None: only a sign before the name |

## A plugin's parameters (`parameter_panel`)

| Control | Test |
| --- | --- |
| `Parameters`, `Search`, `Refresh`, `Name`, `Value`, `Value now`, `Map` (`Map here`), `Message` | A plugin's parameters are set and mapped in a window of their own |
| `In the panel` (a parameter's tick), `Show all`, `Add touched`, `^` (`Move up`), `v` (`Move down`) | What a plugin's panel shows is chosen, put in order, and added by touch |

## The history (`history_window`)

| Control | Test |
| --- | --- |
| The steps (`Steps`) | The history list jumps to any step |
| `Note` | None: it shows only when a step cannot be gone to |

## The status bar (`status_bar`)

| Control | Test |
| --- | --- |
| `Problems`, `Worst problem` | The list of problems opens when asked, and each is dismissed |
| `Disk` | None: it shows only while the disk has little room; "The room on the disk is told while a track is armed" tests that |
| `Clock out`, `Dropouts`, `CPU load` (`CPU`), `Saved`, `Audio`, `Settings...` | The status bar says how the app does |
| `Message` | Missing files are searched for in a folder |

## The list of problems (`problem_list`)

| Control | Test |
| --- | --- |
| `Close`, `Dismiss`, `Settings...`, `Heading` | The list of problems opens when asked, and each is dismissed |
| `Reload` | A plugin that crashes is listed and reloaded |
| `Put on new tracks`, `Leave them` | Recordings found are put on new tracks or left, from the list of problems |
| `Search a folder...`, `Link file...` | Missing files are searched for in a folder |
| `Stop searching` | None: a search of a test's few folders is over before it can be clicked; "A search can be cancelled" tests it without the window |
| `Reset` | None: a dropout cannot be made to order; "Resetting the dropouts counts them from none again" tests it without the window |

## Missing media (`media_link_actions`)

| Control | Test |
| --- | --- |
| `Link "<file>"...` | Missing files are searched for in a folder |
| `Choose the file for "<file>"` | Missing files are linked from the list of problems |
| `Search a folder for missing media...`, `Choose a folder to search for the missing files`, `Choose a file for "<file>"`, `Another file...` | Missing files are searched for in a folder |
| `Stop searching for missing media` | None: a search of a test's few folders is over before the menu opens; "A search can be cancelled" tests it without the window |

## Settings: audio (`audio_settings_page`)

| Control | Test |
| --- | --- |
| Channel counts, names and pairs, Main's and the metronome's outputs (`Into Main`, `To the cue output`), `Cue output` (`None`), `Reset to defaults` | The inputs and outputs are counted, named and paired |
| Device (`System default`), rate, buffer, threads (`Default (<number>)`), MIDI ports, `Apply`, `Note` | The device, rate, buffer, threads and MIDI ports are set |
| `Calibrate <output>`, `Meter reading` | A CV output is marked, spanned and calibrated |
| `In <number> level` | The audio settings show what comes in, and an Outboard is made there |
| `+ Outboard`, `<Outboard> name`, `<Outboard> in time`, `<Outboard> time`, `<Outboard> outputs`, `<Outboard> MIDI`, `<Outboard> inputs`, `Remove <Outboard>` | The audio settings show what comes in, and an Outboard is made there; What a cable brings back is measured, and an Outboard is heard over it |
| `CV clock`, `CV clock pulses`, `CV clock offset`, `CV clock reset`, `CV clock run`, `CV clock starts` | A clock of the modular is chosen among the Hardware CV ins |
| `<input> CV`, `<input> span`, `<input> passes`, `Calibrate <input>`, `Voltage plugged in`, `Test <input>`; `Steady voltages`, `Changes only` | An input is marked as a Hardware CV in, spanned, calibrated and tested |
| `Memory for Keep what was played`, `Memory taken` | What was played is kept from its button and the keys, as far back as the settings say |
| `Round trip time`, `Correction`, `Measure round trip...` | The latency is corrected, and the round trip measured |

## Measure round trip (`round_trip_window`)

| Control | Test |
| --- | --- |
| `Out of`, `Into`, `Send the sound` (`Listening`, `Try again`, `Use this`), `Cancel`, `Round trip`, `About the measurement` | The latency is corrected, and the round trip measured; What a cable brings back is measured, and an Outboard is heard over it |

## Frozen tracks (`frozen_parts`)

| Control | Test |
| --- | --- |
| `Frozen`, the card before the Devices, with `Unfreeze`, `Freeze again` and `About the frozen sound`; `<Track>: Frozen` in a row and a strip | A Group is frozen, and one track of it unfrozen |

## Bounce (`bounce_window`)

| Control | Test |
| --- | --- |
| `What`, `Taken` (`Before effects`, `After effects`, `After the strip`), `Goes` (`To a new track`, `In place`), `Tail: let it ring out`, `About the bounce`, `Bounce`, `Cancel` | Clips are bounced to a new track and in place |
| `Loop` (`With the tail of the time before`, `The first time round`) | None: it only sets what the test "The loop of a bounced Slot has no seam" goes through |

## Tuning (`tuning_window`)

| Control | Test |
| --- | --- |
| `Tuning of the Project` (`Equal`), `Tuning of the track` (`The Project's`), `Load...` (`Load a tuning`), `Reference of the tunings`, `By pitch bend`, `Bend range`, `Not in the tuning`, `About the tunings`, `Your tunings...` with `Rename...` and `Move to Trash` for each (`Rename Tuning`: `Tuning name`) | The Project and a track are tuned in the window Tuning |

## Tempo sync (`tempo_sync_window`)

| Control | Test |
| --- | --- |
| `Tempo sync` (`On`), `Who is there`, `Start and stop together`, `Starts on every`, `Tempo from the others`, `Release the tempo` (`Release`), `About Tempo sync` | Tempo sync is switched on in its window, and says who is there |

## Remove unused files (`unused_files_window`)

| Control | Test |
| --- | --- |
| `Unused files`, a row, `Tick all` (`Tick none`), `Move to trash` (`Delete for good`), `Close` (`Keep them`), `About the files` | Unused files are listed, ticked and moved to the trash |

## Tune voices (`tuner_window`)

| Control | Test |
| --- | --- |
| `Tuner`, `Now`, `About the tuning`, `Tuning`, `What it is`, `Heard`, `Lowest note`, `Highest note`, `Go on`, Space, `Voice measured`, `Note measured`, `Table name`, `Keep` | A voice is tuned with the space bar alone |
| `Voice <number>`, `Heard on`, `Notes measured` (`Every 3 semitones`, `Every semitone`), `What to do`, `Stop`, `Check`, `Close`, `Cancel`, Return, Esc | A pitch table is checked, and the tuner says when it hears nothing |
| `Try again`, `Skip this note`, `Tune again`, `Move the table` | One button goes through the tuning, and says what it does next |

## Settings: MIDI (`midi_port_settings_page`)

| Control | Test |
| --- | --- |
| A port's switches (`MPE`, `Remote`, `Track`, `Sync`) and offset, an output's answers (`Empty`, `Filled`, `Waiting`, `Playing`, `Recording`), `Note` | A MIDI port's switches and offset are set |

## Settings: plugins (`plugin_settings_page`)

| Control | Test |
| --- | --- |
| `Add folder...`, `Add a plugin folder`, `Remove <folder>`, `Rescan`, `Clean rescan`, `Scan`, `Note` | Plugin folders are added, switched off and removed, and scanned |
| `Scanning` | A scan that takes long shows how far it is |
| `Run plugins in`: `One shared process`, `A process for each vendor`, `A process for each plugin`; a plugin alone | Plugins share a process, or run alone |
| `Enable <plugin file>` | A plugin that crashes the scan twice is listed, and enabled again |

## Settings: general (`general_settings_page`)

| Control | Test |
| --- | --- |
| Autosave interval, Stretch mode, launch quantization, imported files, `MIDI files with several channels`, `Sound played from the disk`, launching the selected Scene | The general preferences are kept, and new Projects start with them |

## A setting with its slider (`control_cell`)

| Control | Test |
| --- | --- |
| `Release <setting>` (`Release`) | What a Range sets is taken over by hand and released |
| `Map <setting>`, its value, its slider | Every part says its name, role, value and state; A part of the sheet is worked as the control it is |

## A setting in its cell (`setting_cell`)

| Control | Test |
| --- | --- |
| `Map <setting>`, `<setting> now` | A setting of Evenflow's own effect is mapped in the chain; Macros are mapped, set, named and removed, and shown on the strip |

## The pictures of the MIDI effects (`midi_effect_pictures`)

| Control | Test |
| --- | --- |
| The steps of the pattern of an `Arpeggiator`, with a click, a drag and a menu: `Plays`, `Tie to the one before`, `Octave`, `Velocity` | The pattern of an arpeggiator is written without the mouse, and with it |

## The card of a Device (`device_card`)

| Control | Test |
| --- | --- |
| `Fold`, `Open`, its round switch | Every part says its name, role, value and state |
| On a card in the chain, the switch (`Power`) | Effects are added, moved, switched off and removed |

## The sheet of every state (`parts_sheet`)

It is there for the tests only.

| Control | Test |
| --- | --- |
| `Every state`, `Button, <state>`, `Switch, <state>`, `Tab, <state>`, `Field, <state>`, `Meter, <state>`, `Control, <state>`, `Device, <state>` | Every part says its name, role, value and state |
| `Field, Typed in` | The control with the keyboard focus has a yellow line around it |

## The menu of a control (`control_menu`)

| Control | Test |
| --- | --- |
| `Show Automation` | Show Automation opens the lane of a control, whose sign leads there |
| `Show in Perform` | Controls are chosen for Perform with a right-click, and played there |

## Any slider (`value_slider`)

| Control | Test |
| --- | --- |
| `Type a value...` in the menu of one without a number; the field it opens (`Value`) | A strip's volume and pan are typed, dragged and reset |

## The file chooser (`look_and_feel`)

| Control | Test |
| --- | --- |
| `Folder`, `File name` | A Project is saved as a new folder, saved again and opened |
