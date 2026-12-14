# Settings

Open them with Ctrl+, or the button **Settings...** at the bottom right. The window stays open beside the main one. Settings belong to your computer and not to the Project. They are kept in `~/.config/Evenflow`.

## Audio

![The audio page](pictures/settings-audio.png)

Nothing here takes effect until you click **Apply**. It stops the transport and starts the audio again, after which the ports have to be [connected again](getting-started.md#connect-it-to-your-speakers).

| Setting | |
| --- | --- |
| **Device**, **Sample rate**, **Buffer size** | Only for ALSA, without PipeWire and JACK. Those two decide the rate and the buffer themselves |
| **Output latency** | How long after its time you hear a sound, with the part that plugins add. It shows nothing for the device while Main is not connected |
| **MIDI outputs**, **MIDI inputs** | The names of Evenflow's MIDI ports, with commas between them, such as `Synth, Drum machine`. Only with PipeWire or JACK |
| **Render threads** | How many processor cores work on the tracks. Fewer leave more for other programs |
| **Main output** | The two outputs that Main goes to |
| **Metronome** | Into Main, or to an output of its own, such as a drummer's headphones |
| **Inputs**, **Outputs** | How many channels, and their names. They are the names of the ports. *Stereo pair* joins two channels, with a name of their own |
| **CV**, **Span**, **Calibrate...** | See [Set up CV outputs](cv-and-sync.md#set-up-cv-outputs) |
| **Reset to defaults** | Puts the page back to stereo out, without CV. Click Apply to use it |

## MIDI

![The MIDI page](pictures/settings-midi.png)

| For each port | |
| --- | --- |
| **Track** | Tracks play from this input, or send to this output |
| **Sync** | Sends [clock](cv-and-sync.md#midi-clock), or follows it |
| **Offset (ms)** | Moves all that goes through the port, from −100 to +100 ms |

These take effect at once.

## Plugins

- **Rescan** looks for new and changed plugins. **Clean rescan** looks at every one again.
- **Folders scanned** lists where Evenflow looks. Untick a folder to leave it out, and click **Add folder...** for one of your own.
- **Plugins disabled** lists those that crashed the scan twice. **Enable** tries one again.
- **Run plugins in** says which plugins share a process, and so go silent together [when one crashes](plugins.md#when-a-plugin-crashes): *One shared process*, *A process for each vendor*, or *A process for each plugin*. More processes cost a little more power. **run alone** gives one plugin a process of its own in any case. It concerns plugins that you load from then on.

## General

| Setting | |
| --- | --- |
| Autosave | How often the [recovery copy](projects.md#autosave-and-recovery) is written, from 15 seconds to 10 minutes |
| Stretch mode | What new audio clips start with |
| Launch quantization | What a new Project starts with |
| Imported files | [Copied into the Project, or referenced in place](projects.md#where-audio-files-are-kept) |
