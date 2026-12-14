# Evenflow manual

This is the manual for milestone 1 of Evenflow, "first sound from the Grid". It is for people who make music with Evenflow; if you want to work on Evenflow itself, start with the [README](../../README.md) of the repository.

![Evenflow playing a Scene of four clips](pictures/window-song.png)

Evenflow is a digital audio workstation for Linux. You put audio and MIDI clips into a Grid, launch them in time with each other, and shape them with plugins, a mixer and LFOs. It sends notes and clock to MIDI gear, and pitch, gates, clock and modulation as control voltages (CV) to a eurorack system or to VCV Rack.

## Contents

1. [Getting started](getting-started.md): build Evenflow, start it, hear a first clip and save it
2. [Projects](projects.md): save, autosave, recover, undo, and keep files together
3. [The Grid and the transport](grid.md): tracks, Scenes, clips, launching and tempo
4. [Audio clips](audio-clips.md): import, loop, stretch and tune audio files
5. [MIDI clips](midi-clips.md): write notes, import MIDI files, play from a keyboard
6. [The mixer](mixer.md): volume, pan, mute, solo and meters
7. [Plugins](plugins.md): Instruments, effects, and what happens when one crashes
8. [Modulation](modulation.md): LFOs, and what they can move
9. [CV and clock](cv-and-sync.md): eurorack, VCV Rack and MIDI clock
10. [Settings](settings.md): every page of the settings window
11. [Shortcuts and gestures](shortcuts.md): every key, and what the mouse does where
12. [When something goes wrong](troubleshooting.md)

Words with a capital letter, such as Slot, Scene and Main, are Evenflow's own terms. The [glossary](../../GLOSSARY.md) defines them.

## What is not there yet

Milestone 1 plays, and it saves what you make. These come [later](../spec/roadmap.md):

- recording, of audio or of MIDI
- export of a song to an audio file: until then, record Evenflow's output with another program
- the Timeline, for arranging clips in a row, and automation
- Groups, Returns, Sends and sidechains
- effects and instruments of Evenflow's own, apart from the CV devices: bring your own plugins
- Modulators other than the LFO
- CV inputs, and mapping a MIDI controller's knobs
- releases for Windows and macOS

## About the pictures

The pictures show Evenflow's test plugins, which is why their names are not ones you will find on your computer. They are taken by the scripts in [pictures](pictures/), which work the real window.
