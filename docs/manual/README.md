# Evenflow manual

This is the manual for milestone 2 of Evenflow. It is for people who make music with Evenflow; if you want to work on Evenflow itself, start with the [README](../../README.md) of the repository.

![Evenflow playing a Scene of four clips](pictures/window-song.png)

Evenflow is a digital audio workstation for Linux. You put audio and MIDI clips into a Grid, launch them in time with each other or let them follow by themselves, and shape them with effects, plugins, a mixer and Modulators. It sends notes and clock to MIDI gear, and pitch, gates, clock and modulation as control voltages (CV) to a eurorack system or to VCV Rack.

## Contents

1. [Getting started](getting-started.md): build Evenflow, start it, hear a first clip and save it
2. [Projects](projects.md): save, autosave, recover, undo, and keep files together
3. [The Grid and the transport](grid.md): tracks, Scenes, clips, launching, Next Actions and tempo
4. [Audio clips](audio-clips.md): import, loop, stretch and tune audio files
5. [MIDI clips](midi-clips.md): write notes, import MIDI files, play from a keyboard
6. [The mixer](mixer.md): volume, pan, mute, solo and meters
7. [Groups, Returns and routing](routing.md): Groups, Sends, sidechains, and tracks that feed each other
8. [Plugins and presets](plugins.md): Instruments, plugin effects, presets, and what happens when a plugin crashes
9. [Effects](effects.md): the seven that come with Evenflow
10. [Stacks](stacks.md): Layers side by side, split keyboards and Macros
11. [Modulation](modulation.md): LFOs, envelopes, followers, step sequencers and random Modulators, and what they can move
12. [CV and clock](cv-and-sync.md): eurorack, VCV Rack and MIDI clock
13. [Settings](settings.md): every page of the settings window
14. [Shortcuts and gestures](shortcuts.md): every key, and what the mouse does where
15. [When something goes wrong](troubleshooting.md)

Words with a capital letter, such as Slot, Scene and Main, are Evenflow's own terms. The [glossary](../../GLOSSARY.md) defines them.

## What is not there yet

Evenflow plays, and it saves what you make. These come [later](../spec/roadmap.md):

- recording, of audio or of MIDI
- export of a song to an audio file: until then, record Evenflow's output with another program
- the Timeline, for arranging clips in a row, and automation
- Instruments of Evenflow's own, apart from the CV devices: bring your own plugins
- MIDI effects
- CV inputs, and mapping a MIDI controller's knobs
- releases for Windows and macOS

## About the pictures

The pictures show Evenflow's test plugins, which is why their names are not ones you will find on your computer. They are taken by the scripts in [pictures](pictures/), which work the real window.
