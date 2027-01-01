# Evenflow manual

This is the manual for milestone 5 of Evenflow. It is for people who make music with Evenflow; if you want to work on Evenflow itself, start with the [README](../../README.md) of the repository.

![Evenflow playing a Scene of four clips](pictures/window-song.png)

Evenflow is a digital audio workstation for Linux. You put audio and MIDI clips into a Grid, launch them in time with each other or let them follow by themselves, and shape them with effects, plugins, a mixer and Modulators. It sends notes and clock to MIDI gear, and pitch, gates, clock and modulation as control voltages (CV) to a eurorack system or to VCV Rack.

## Contents

1. [Getting started](getting-started.md): build Evenflow, start it, hear a first clip and save it
2. [Projects](projects.md): save, autosave, recover, undo, and keep files together
3. [The Grid and the transport](grid.md): tracks, Scenes, clips, launching, Next Actions and tempo
4. [The Timeline](timeline.md): arrange, mark places, record a performance, automate, change the tempo, and export
5. [Recording](recording.md): sound and notes from outside, takes, and what to do when nothing was recording
6. [Audio clips](audio-clips.md): import, loop, stretch and tune audio files
7. [MIDI clips](midi-clips.md): write notes, work on them, grooves, import MIDI files, play from a keyboard
8. [MIDI effects](midi-effects.md): arpeggiator, chords, scales and chance
9. [Tunings and expression](tunings-and-expression.md): scale files, and controllers with expression for single notes (MPE)
10. [The mixer](mixer.md): volume, pan, mute, solo and meters
11. [Controllers, cue and crossfader](controllers.md): knobs, faders and pads, and listening before the others do
12. [Groups, Returns and routing](routing.md): Groups, Sends, sidechains, and tracks that feed each other
13. [The browser](browser.md): find sounds, Devices, plugins and presets, and try them
14. [Plugins and presets](plugins.md): Instruments, plugin effects, presets, and what happens when a plugin crashes
15. [Effects](effects.md): the fifteen that come with Evenflow
16. [Freeze and bounce](freeze-and-bounce.md): save computing power, and turn clips into sound
17. [Stacks](stacks.md): Layers side by side, split keyboards and Macros
18. [Modulation](modulation.md): LFOs, envelopes, followers, step sequencers and random Modulators, and what they can move
19. [CV modules and cables](cv-modules.md): build your own from noise, gates, quantizers and more, and record voltages
20. [CV and clock](cv-and-sync.md): eurorack, VCV Rack, MIDI clock, and a tempo shared over the network
21. [Settings](settings.md): every page of the settings window
22. [Shortcuts and gestures](shortcuts.md): every key, and what the mouse does where
23. [When something goes wrong](troubleshooting.md)

Words with a capital letter, such as Slot, Scene and Main, are Evenflow's own terms. The [glossary](../../GLOSSARY.md) defines them.

## What is not there yet

Evenflow plays, and it saves what you make. These come [later](../spec/roadmap.md):

- Instruments of Evenflow's own, apart from the CV devices: bring your own plugins
- releases for Windows and macOS

## About the pictures

The pictures show Evenflow's test plugins, which is why their names are not ones you will find on your computer. They are taken by the scripts in [pictures](pictures/), which work the real window.
