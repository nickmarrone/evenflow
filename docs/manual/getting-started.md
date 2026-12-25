# Getting started

This chapter goes from nothing to a playing, saved Project. There are no ready-made packages yet, so the first step is to build Evenflow.

## What you need

- Linux, with a desktop that shows X11 windows. Every Wayland desktop with XWayland does.
- PipeWire (the usual sound system of a current distribution) or a JACK server. Without either, Evenflow plays straight through ALSA.
- CMake 3.25 or newer, Ninja, Git, and a recent C++ compiler: GCC 14 or newer, or Clang 21 or newer.
- An audio file to play: WAV, AIFF, FLAC, Ogg Vorbis or MP3. A drum loop is ideal.

On Debian and Ubuntu, this installs everything needed to build and run it, and the programs for connecting audio ports:

```sh
sudo apt install git cmake ninja-build g++-14 \
  libfreetype-dev libfontconfig1-dev libx11-dev libxext-dev libxrandr-dev \
  libxinerama-dev libxcursor-dev libxcomposite-dev libxrender-dev libxi-dev \
  libasound2-dev libgl-dev libjack-jackd2-dev \
  pipewire-jack pipewire-bin qpwgraph
```

## Build it

```sh
git clone --recursive https://github.com/nickmarrone/evenflow.git
cd evenflow
cmake --preset release -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14
cmake --build --preset release --target evenflow_app
```

Leave out the two `-D` options if your distribution's standard compiler is new enough (`g++ --version`). The build takes some minutes and several gigabytes of memory. If the computer runs out of memory, add `-j4` to the last line.

## Start it

Under PipeWire:

```sh
pw-jack build/release/app/evenflow_app_artefacts/Release/Evenflow
```

With a JACK server of its own, or without either, leave out `pw-jack`.

![The window of a new Project](pictures/window-new.png)

Look at the status bar, at the bottom of the window. `JACK client "Evenflow" at 48000 Hz, 256 frames`, beside **Settings...**, means that the audio runs. If it says "No audio", see [No sound](troubleshooting.md#no-sound).

## Connect it to your speakers

Under PipeWire and JACK, Evenflow does not choose where its sound goes. It appears in the audio graph as `Evenflow`, with the ports `Main L` and `Main R`, and you connect them to your speakers **each time you start it, and after you apply new audio settings**.

With a patchbay such as qpwgraph: start it, find the box `Evenflow`, and drag from `Main L` and `Main R` to the two playback ports of your sound card. qpwgraph can keep the connections for you: save them as a patchbay and activate it, and it makes them again whenever Evenflow starts.

Or in a terminal: `pw-link -i` lists the ports you can connect to, and then

```sh
pw-link "Evenflow:Main L" "<your sound card>:playback_FL"
pw-link "Evenflow:Main R" "<your sound card>:playback_FR"
```

Through ALSA there is nothing to connect: the sound goes to the device chosen in the [settings](settings.md#audio).

## The window

From top to bottom:

| Part | What it does |
| --- | --- |
| Transport bar | [Play and stop, tempo, metronome, launch quantization](grid.md#the-transport), and at the right the layout, [Patch view](modulation.md#patch-view) and [Lock](projects.md#lock) |
| Left panel | The [CV modules](modulation.md) that move something, and the [Hardware CV outs](cv-and-sync.md). The arrows at its top open it, or fold it to a narrow strip |
| Grid | [Tracks side by side, Scenes as rows, and clips where they cross](grid.md). Over it, a thin strip shows all the tracks: click in it to go there |
| Mixer | [A strip under each track, and Main on the right](mixer.md) |
| Lower area | Four tabs: the **Chain** of the selected track or of Main ([plugins](plugins.md) and [CV devices](cv-and-sync.md)), the selected **Clip** ([audio](audio-clips.md) or [MIDI](midi-clips.md)), the selected [**Scene**](grid.md#scenes) and the selected [**CV** module](modulation.md) |
| Status bar | The worst [problem](troubleshooting.md), what Evenflow has to say, and at the right the clock it sends, dropouts, CPU, when you last saved, what it plays through, and **Settings...** |

Drag the handle beside **Fill** up or down for a taller or lower lower area. **Fill** (Ctrl+L) lets it take the whole window, and gives the Grid its place back.

Point at a control and wait: most of them say what they do.

### Perform and Build

![The same song in Perform](pictures/perform.png)

The switch **Perform | Build** in the transport bar, also in **View**, changes between two layouts of the window. Changing it never interrupts the sound, a launch that waits or what is selected. Evenflow opens in the one you used last.

**Build** reaches everything, for making tracks. **Perform** is for playing live:

- Clips, Scenes and the names of the tracks are large. The strips have the level, **M** and **S**.
- **Next Actions**, the row above the Scenes, says for each track how long it is until its [Next Action](grid.md#next-actions) and what comes then: a clip, "Stop", "Plays on", or "By chance" until the last bar, when the clip that was drawn is named.
- The panel at the right counts down to the next change on any track, large, with what plays now and what follows.
- **Still sounding**, under it, is there only while something sounds that no clip plays, such as the echoes of a stopped track. It also lists every Device that is frozen, and every Delay whose feedback is 100% or more. **Clear** ends one of them, and lets go of a frozen Device.
- The Hardware CV outs in the left panel show their voltage, and a bar for where it is within the span set for the output, with a mark at 0 V. An output that clips has a warning sign.
- The lower area has two tabs of the selected track. **Controls** has large versions of the controls you play: the [Macros](stacks.md#macros) of the track's first Stack, then those you chose. **Devices** switches each Device on and off, freezes a Delay or a Reverb, and has **Clear**, which ends what sounds in that Device alone. **Clear sound of** the track, at the right of the tabs, does it for all of them.

To choose a control, right-click it anywhere in the window, in either layout, and choose **Show in Perform**; the same again takes it out. A track shows up to 16 of them beside its Macros. They are saved with the Project. Drag the upper edge of the lower area up for more rows; each layout keeps its own height.

## Play a first clip

1. Click an empty Slot, one of the empty boxes under the track *Audio 1*, and choose your audio file. You can also drop the file on the Slot from a file manager.
2. The clip appears in the Slot under the file's name. Click the triangle at its left edge. The transport starts, and the clip plays.
3. Now choose another file for the Slot below it, and click that clip's triangle. It takes over from the first one at the next bar, because a track plays one clip at a time.
4. Press Space to stop and Space again to go on.

A short loop follows the tempo of the Project. To hear it, double-click the large number before **BPM**, type `100` and press Return. If a loop now runs at half or double speed, see [The clip's own tempo](audio-clips.md#the-clips-own-tempo).

## Add a second track

1. Click **+ Track** at the top right and choose **Add Audio Track**.
2. Put a file into the new track's first Slot.
3. Click the triangle of Scene **1**, at the left edge of the Grid. Both clips of that row start together.

To play notes instead, choose **Add MIDI Track**, and follow [MIDI clips](midi-clips.md).

## Save it

Press Ctrl+S. Evenflow asks for the name and place of a new folder; the folder is the Project, with copies of the audio files in it. The window's title shows its name. From now on, Ctrl+S saves without asking, and Ctrl+O opens a Project again: choose its folder, or the file `project.json` in it.

Save a new Project early. Only a Project with a folder gets the recovery copies that help if Evenflow or the computer stops: see [Autosave and recovery](projects.md#autosave-and-recovery).
