# Settings

Open them with Ctrl+, or the button **Settings...** at the bottom right. The window stays open beside the main one. Settings belong to your computer and not to the Project. They are kept in `~/.config/Evenflow`.

## Audio

![The audio page](pictures/settings-audio.png)

Nothing here takes effect until you click **Apply**. It stops the transport and starts the audio again, after which the ports have to be [connected again](getting-started.md#connect-it-to-your-speakers).

| Setting | |
| --- | --- |
| **Device**, **Sample rate**, **Buffer size** | Only for ALSA, without PipeWire and JACK. Those two decide the rate and the buffer themselves |
| **Output latency** | How long after its time you hear a sound, with the part that plugins add. While Main is not connected it counts only Evenflow's own part |
| **MIDI outputs**, **MIDI inputs** | The names of Evenflow's MIDI ports, with commas between them, such as `Synth, Drum machine`. Only with PipeWire or JACK |
| **Render threads** | How many processor cores work on the tracks. Fewer leave more for other programs |
| **Main output** | The two outputs that Main goes to |
| **Metronome** | Into Main, to the cue output, or to an output of its own, such as a drummer's headphones |
| **Cue output** | Two outputs for your headphones, to [listen before the others do](controllers.md#cue-listen-before-the-others-do) |
| **Inputs**, **Outputs** | How many channels, and their names. They are the names of the ports. *Stereo pair* joins two channels, with a name of their own |
| The bar beside an input | What comes in now. The light at its end stays on once it was too loud; click it to clear it |
| **Correction**, **Measure round trip...** | How much later sound comes back than the device says. Join an output to an input with a cable and Evenflow measures it, so that what you record lies where you played it |
| **+ Outboard** | See [Play your gear in time](cv-and-sync.md#play-your-gear-in-time) |
| **CV**, **Span**, **Calibrate...** | See [Set up Hardware CV outs](cv-and-sync.md#set-up-hardware-cv-outs) |
| **Reset to defaults** | Puts the page back to stereo out, without CV. Click Apply to use it |

## MIDI

![The MIDI page](pictures/settings-midi.png)

| For each port | |
| --- | --- |
| **Track** | Tracks play from this input, or send to this output |
| **Sync** | Sends [clock](cv-and-sync.md#midi-clock), or follows it |
| **Remote** | The port belongs to a [controller](controllers.md), whose knobs and pads can be mapped. On an output, it gets answers for its lights |
| **MPE** | Each note of this input has its [own expression](tunings-and-expression.md#controllers-with-expression-mpe) |
| **Offset (ms)** | Moves all that goes through the port, from −100 to +100 ms |

These take effect at once.

## Plugins

- **Rescan** looks for new and changed plugins. **Clean rescan** looks at every one again.
- **Folders scanned** lists where Evenflow looks. Untick a folder to leave it out, and click **Add folder...** for one of your own.
- **Plugins disabled because they crashed or hung the scan** lists those that did so twice. **Enable** tries one again.
- **Run plugins in** says which plugins share a process, and so go silent together [when one crashes](plugins.md#when-a-plugin-crashes): *One shared process*, *A process for each vendor*, or *A process for each plugin*. More processes cost a little more power. **run alone** gives one plugin a process of its own in any case. It concerns plugins that you load from then on.

## General

| Setting | |
| --- | --- |
| **Autosave every** | How often the [recovery copy](projects.md#autosave-and-recovery) is written, from 15 seconds to 10 minutes |
| **Launch quantization of a new Project** | When launches take effect in Projects you make from then on |
| **Launching the selected Scene** | *Leaves it selected*, or *Selects the next Scene*, to step through them with Return |
| **Stretch mode of new clips** | What the audio clips you import start with |
| **MIDI files with several channels** | Whether a file is read as one with [expression for single notes](tunings-and-expression.md#to-and-from-other-gear) |
| **Imported files** | *Copy into the Project*, or *Reference in place*: see [Where audio files are kept](projects.md#where-audio-files-are-kept) |
