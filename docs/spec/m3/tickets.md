# Tickets of milestone 3

A split into pull requests, in the order to do them. Each is an issue in the milestone *Milestone 3*.

Useful early: after #408 the Timeline plays in the engine, after #414 it can be seen, after #418 a song can be arranged, after #425 automated, after #433 a performance can be recorded, and after #437 exported. #411, #420 and #426 to #428 can be moved. #429 can go before #421, but not after #434.

Two decisions need an ADR: the steps of a tempo ramp (#429) and how FLAC is written (#436). Every ticket puts its tests into [coverage.md](coverage.md) in place of *Not built yet*.

### #378

**One set of clip setters for audio and MIDI clips**

- *Requirements:* none of its own
- *Blocked by:* #377, and the look for duplicated and dead code after it

The ticket as it is. A refactoring: nothing changes that a user sees.

- [ ] Each setter exists once
- [ ] Projects are saved, opened and undone as before

### #404

**Clips are found by their id, wherever they are**

- *Requirements:* none of its own
- *Blocked by:* #378

A refactoring. `Project`'s setters take a track and a Scene, so they reach Slots only; `ClipModel::Target` has the id already. Let every clip edit in `Project`, `ClipModel` and `NoteEditorModel` go by `ClipId`, with one place that finds the clip.

- [ ] No clip setter of `Project` takes a Scene
- [ ] A clip that is moved while its field is being typed in still gets the edit
- [ ] No test's expectation changes

### #405

**What a track plays, apart from how it plays it**

- *Requirements:* none of its own
- *Blocked by:* #378

A refactoring of `TrackPlayer`, which both decides when a clip starts and plays it. Split the deciding (launches, stops, Next Actions) from the playing (`AudioPlayer`, `MidiPlayer`, fades, making ready), so that the Timeline can be a second thing that decides. `AudioPlayer` can make ready one clip at a time; let it hold two, as a next clip and a return of the loop can come together. Go through the design with the user first, as with the refactorings of milestone 2.

- [ ] The same samples and notes as before in every engine test
- [ ] PERF-1 and PERF-7 as before, several runs

### #406

**Clips of the Timeline in the Project**

- *Requirements:* TLN-1, TLN-2, TLN-4, PRJ-44, PRJ-45, PRJ-46
- *Blocked by:* #404

`Track` gets its Timeline clips, in order, each held shared in `ProjectSnapshot` as Slots are, so undo stays cheap. The schema version stays at 1, and nothing is migrated.

- [ ] A Project with Timeline clips is saved, opened, undone and redone
- [ ] `m3` is among the milestones whose coverage `tests/CMakeLists.txt` checks, and in `AGENTS.md`

### #407

**Timeline clips count wherever clips count**

- *Requirements:* TLN-9, TLN-11, PRJ-47
- *Blocked by:* #406

Everything that goes through Slots today: loading, offline media and relinking, *Save As*, *Collect*, copying tracks, *Find*'s list.

- [ ] A missing file used in a Slot and on the Timeline is linked in both at once
- [ ] A copied Group has copies of its Timeline clips with ids of their own

### #408

**The Timeline plays**

- *Requirements:* TLN-3, TLN-5, TLN-6, TLN-7, TLN-8, TLN-10, TLN-12, TR-16, TR-21, TEST-13
- *Blocked by:* #405, #406

The render graph gets each track's clips in order; the new decider starts them. Locating while stopped, and Stop back to where playing started. Tested without a window, against the plain reference of TEST-13.

- [ ] Clips and notes start and end on their samples at 16, 128, 441 and 4096 frames
- [ ] A clip split in the document sounds the same bit for bit
- [ ] Started in the middle of a held note, the note sounds
- [ ] RealtimeSanitizer is content

### #409

**Locate while playing**

- *Requirements:* TR-15, TR-17, SYNC-14
- *Blocked by:* #408

`Transport` gets a command to go to a tick. The hard part is TR-15: 64 stretched clips cannot be made ready in one block, so the engine makes them ready over some blocks and then goes over in one.

- [ ] No dropout in PERF-9's locates, no hanging note
- [ ] Clock and reset outputs do what SYNC-14 says, measured through the loopback
- [ ] Clips of the Grid play on

### #410

**The loop range**

- *Requirements:* TR-18, TR-19, TR-20, SYNC-14, SYNC-15
- *Blocked by:* #409

The block is split where the loop returns, as `Engine::process_block()` does already for a Scene's tempo.

- [ ] A thousand passes are as long as they should be within one sample
- [ ] Clips after the loop's start are ready when it comes round
- [ ] The shortest range works at 4096 frames and 999 BPM

### #411

**Plugins hear the transport**

- *Requirements:* PLG-73, TEST-17
- *Blocked by:* #408

The Sandbox's protocol carries it with each block; CLAP and VST3 have a structure for it, which are empty today (`clap_plugin.cpp`, `vst3_plugin.cpp`). Can be done before the Timeline too, without the loop.

- [ ] The test plugins write down the position, tempo and bar they are told, lined up behind 512 samples of latency
- [ ] Tempo and bars change on the right block when a Scene sets them

### #412

**With the Grid or with the Timeline**

- *Requirements:* GRID-60, GRID-61, GRID-62, GRID-63, GRID-64, GRID-65, GRID-66, GRID-67, GRID-68, GRID-69, GRID-70, GRID-71
- *Blocked by:* #409

Which decider a track listens to, and *Back to Timeline* as one more thing that waits for a boundary. Builds on `ScenePlayer` and the pending launch of #405.

- [ ] Scenarios 30 and 31 pass in the engine
- [ ] A Project with nothing on the Timeline does what it did in milestone 2, by the same tests

### #413

**Drawings of the Timeline**

- *Requirements:* none of its own
- *Blocked by:* nothing

Drawings in the design's file and with its scripts, as for the look: the Timeline in Build and Perform, at 1280 × 720 and 1440 × 800, lanes open, every state of a clip, a row and a lane, the curves in the Clip tab, tempo rows, and the export window. The user approves them before anything is built.

- [ ] Every control of the window's file has a place
- [ ] The check of contrast and sizes passes
- [ ] The user has approved them

### #414

**The Timeline in the window**

- *Requirements:* UI-120, UI-121, UI-122, UI-124, UI-125, UI-128, UI-135
- *Blocked by:* #410, #413

The switch, the rows from the strips' parts (`strip_layout.hpp` has the row already), clips, ruler, loop range, position, zoom and *Follow*. Read only but for locating and the loop. A model without widgets in `app/ui`, as `GridModel` is.

- [ ] The view keeps to UI-23 with 2000 clips
- [ ] Changing the view changes no sample of the sound

### #415

**Back to Timeline in the window**

- *Requirements:* UI-123, UI-128
- *Blocked by:* #412, #414

The states of tracks in both views and the two commands.

- [ ] A window test launches a clip, sees the track leave the Timeline, and brings it back
- [ ] The states differ in grey

### #416

**Move, trim, split and delete clips**

- *Requirements:* TED-1, TED-2, TED-3, TED-4, TED-5, TED-6, TED-7, TED-15, TEST-14
- *Blocked by:* #414

What `Project` needs for each edit, the rule of what gives way as one function that all edits use, then the mouse and the keys.

- [ ] TEST-14's random edits find nothing
- [ ] A split is not heard
- [ ] Esc during a drag leaves all as it was

### #417

**Time selections**

- *Requirements:* TED-1, TED-8, TED-15, TED-16
- *Blocked by:* #416

Selecting time over rows, crop, copy and paste of time, inserting and removing it. Lanes and tempo changes join in their own tickets.

- [ ] Removing time that was inserted gives the same document but for ids and splits

### #418

**Files and Grid clips onto the Timeline**

- *Requirements:* TED-18, TED-19, TLN-2
- *Blocked by:* #416

Import at a place, new MIDI clips, and clips going between Slots and the Timeline. Clips get into `clipboard.hpp`, which has none today.

- [ ] A clip taken to the Timeline and back has its launch settings
- [ ] Dropping over the switch changes the view

### #419

**Fades and crossfades**

- *Requirements:* TED-11, TED-12, TED-13, TED-14, UI-129
- *Blocked by:* #416

Two clips of a track sound at once here for the first time for longer than a declick; a track has four stretchers, which is enough. Also the Clip tab for clips of the Timeline.

- [ ] The sum of an *Equal gain* crossfade within one clip is the clip
- [ ] A crossfade is shorter where a file has no more audio

### #420

**Reverse**

- *Requirements:* TED-10
- *Blocked by:* #404

A reversed copy of the audio in memory, made and shared as the copies at another sample rate are.

- [ ] Twice reversed, the clip is equal
- [ ] It works in a Slot while the clip plays, without a click

### #421

**Automation in the Project**

- *Requirements:* AUT-1, AUT-2, AUT-4, AUT-20, MIX-14, PRJ-45
- *Blocked by:* #406

Lanes by `ModulationDestination`; `destination_kinds.cpp` already says for each kind what becomes of it on a copy, its key in the file and its range. Main's volume becomes a kind of Destination. Points are shared between snapshots.

- [ ] Lanes are saved, opened, undone, copied and removed with what they belong to, for every kind of Destination by one test

### #422

**Automation is heard**

- *Requirements:* AUT-3, AUT-5, AUT-6, AUT-7, AUT-8, AUT-9, AUT-10
- *Blocked by:* #412, #421

`DestinationValues` gets a further place the Base Value can come from. It knows how late each Destination is, and how a Range takes the control's place.

- [ ] Every step of AUT-7's order has a test
- [ ] A jump in a CV lane is on its sample
- [ ] The state file of a plugin is the same before and after playing its lane

### #423

**Take automation over by hand**

- *Requirements:* MOD-26, MOD-27
- *Blocked by:* #422, #371

The same thing that #371 builds for a Range, for one more driver.

- [ ] Scenario 36 passes
- [ ] *Release all* releases Ranges and automation

### #424

**Lanes in the window**

- *Requirements:* AUT-11, AUT-12, AUT-13, AUT-19, UI-126, UI-127
- *Blocked by:* #414, #422

Lanes under the rows, points and lines. The curve editor is a part of its own, since clips use it too.

- [ ] Points are made, moved, typed and deleted with the mouse and with the keys
- [ ] A lane that rests, is held or is kept from counting says so

### #425

**Draw, shape and simplify automation**

- *Requirements:* AUT-14, AUT-15, AUT-16, AUT-17, AUT-18, TED-15, TED-16, TED-17
- *Blocked by:* #417, #424

The commands on points, and lanes in time selections and with moved clips.

- [ ] Simplifying stays within its tolerance, by a test over random lanes
- [ ] A moved clip has its automation with it, or not, by the switch

### #426

**Clip Automation**

- *Requirements:* CLA-1, CLA-2, CLA-4, CLA-6
- *Blocked by:* #422

Envelopes in the clips of Slots and their place in the order of values.

- [ ] The value follows the loop, or a length of its own, to the sample
- [ ] Changing clips changes the envelope on the launch's sample

### #427

**Clip Modulation**

- *Requirements:* CLM-1, CLM-2, CLM-3, CLM-4, CLM-5, CLA-2
- *Blocked by:* #426

One more kind of `ModulationSource`, whose output the track's player hands over (`DestinationValues::set_output()`).

- [ ] Scenario 37 passes
- [ ] It is listed, mapped and coloured as any Source
- [ ] The letter C is given out by the rule of MOD-23

### #428

**Curves in the Clip tab**

- *Requirements:* CLA-3, CLA-5, UI-129
- *Blocked by:* #424, #427

The curve editor of #424 under the waveform and the notes, and what becomes of Clip Automation between Slots and the Timeline.

- [ ] A clip with Clip Automation sounds the same after it is copied to the Timeline

### #429

**Tempo and time signature changes play**

- *Requirements:* TMP-1, TMP-2, TMP-3, TMP-4, TMP-5, TMP-6, TMP-7, TMP-8
- *Blocked by:* #410

`Transport` gets the changes with the graph and splits a block where one falls, as for a Scene; `Meter` comes from the position. Steps of a stretcher that are begun ahead take the coming tempo. An ADR first: a ramp in steps of a 1/64 note is part of what a document means and hard to change later.

- [ ] Scenario 38 passes at every buffer size
- [ ] A High quality clip is within 1 ms through a ramp from 60 to 180 BPM in a bar
- [ ] Playing from any bar gives the bars and tempo of playing through

### #430

**Setting tempo changes**

- *Requirements:* TMP-9, TMP-10, TMP-11, TMP-12
- *Blocked by:* #414, #423, #429

The rows over the ruler, and the tempo held against the Timeline.

- [ ] A Scene's tempo in a Project without changes works as in milestone 2, by the same tests
- [ ] Held, the tempo is not saved, and the transport bar says so

### #431

**Take the tempo from a clip**

- *Requirements:* TMP-13
- *Blocked by:* #430

One command, from the clip's Anchors.

- [ ] A clip with drifting Anchors then plays each stretch at a ratio within 0.01 BPM of 1

### #432

**Record launches into the Timeline**

- *Requirements:* REC-1, REC-2, REC-3, REC-6, REC-7, REC-8, REC-9, UI-130
- *Blocked by:* #415, #416, #422

The audio thread says what starts and stops through a queue of its own (`TrackPlayer::changes()` has the starts and stops; nudges and places inside a clip have to be added); the UI thread writes the clips.

- [ ] The same clips start on the same samples when played back
- [ ] A kill during a recording loses at most the autosave interval
- [ ] A full queue ends the recording with a message

### #433

**Record controls and tempo**

- *Requirements:* REC-4, REC-5
- *Blocked by:* #423, #428, #430, #432

Moves of controls while recording become points, then are thinned.

- [ ] Scenario 32 passes
- [ ] A knob turned in a plugin's own window is recorded

### #434

**Export Main**

- *Requirements:* EXP-2, EXP-3, EXP-11, EXP-12, EXP-13, EXP-14
- *Blocked by:* #422, #429

The engine is taken off the device and driven as `OfflineRenderer` does, from a thread of its own, into a WAV file in 32-bit float. The Sandbox's wait gets no limit in time but that of EXP-14, and plugins are told.

- [ ] The file equals playing, sample for sample
- [ ] Cancelled or without room on the disk, nothing is left
- [ ] After it, everything is as before

### #435

**Export tracks, tails and loops**

- *Requirements:* EXP-1, EXP-4, EXP-5, EXP-9, EXP-10, TEST-15
- *Blocked by:* #434

Taps on the tracks in the same pass.

- [ ] The tracks add up to Main
- [ ] A loop played round has no click, with a reverb on

### #436

**File formats and dither**

- *Requirements:* EXP-6, EXP-7, EXP-8
- *Blocked by:* #434

Writers for WAV with RF64, AIFF and FLAC. We only read FLAC today, so this needs a library or a small writer of our own: an ADR, and a row in the notices for a library.

- [ ] Every format and rate is read back equal
- [ ] The dither has the level and the distribution that EXP-7 says

### #437

**The export window**

- *Requirements:* EXP-15, EXP-16, UI-136
- *Blocked by:* #413, #435, #436

Choices, warnings, progress.

- [ ] A window test exports a Project with a missing file and a track that plays only hardware, and reads the warnings

### #438

**Consolidate**

- *Requirements:* TED-9
- *Blocked by:* #419, #429, #434

Renders the clips of a track alone, before its chain, with the parts of #434, but in the background while the Project plays.

- [ ] Scenario 34 passes
- [ ] Undo brings the clips back, and playing never stops

### #439

**The Timeline in Perform, Lock, Patch view and Find**

- *Requirements:* UI-131, UI-132, UI-133, UI-134
- *Blocked by:* #424, #430, #432, #372, #373, #374

What the look built, for the new view.

- [ ] With Lock on, no control of this milestone changes the document, by a test over the list of controls
- [ ] Cables reach the heads of rows and lanes

### #440

**The Timeline from the keyboard**

- *Requirements:* UI-137, UI-138, UI-139, TEST-16
- *Blocked by:* #425, #428, #437, #438, #439

Keys and names. Each window ticket brings its own; this one closes the gaps.

- [ ] A window test makes, moves, splits and automates a clip without the mouse

### #441

**Performance**

- *Requirements:* PERF-8, PERF-9, PERF-10, PERF-11, PERF-12, PERF-13
- *Blocked by:* #425, #433, #435

Benchmarks beside those there are. Compiling the whole Project for each edit may not be fast enough for PERF-10; then the clips and points of tracks that did not change are taken from the graph before.

- [ ] All targets are met on the development machine, over several runs

### #442

**Acceptance and the manual**

- *Requirements:* PRJ-44, scenarios 29 to 43
- *Blocked by:* all others

The scenarios as tests, the hardware check for the clock and CV outputs, the manual, and `PRODUCT.md`.

- [ ] No row of the coverage list says *Not built yet*
- [ ] The user has played a song with the modular on the Timeline
