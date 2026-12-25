# When something goes wrong

Look at the status bar, at the bottom of the window. At its left it names the worst problem and says how many there are. Click there for the list of them all, the worst first. Where Evenflow can help, a problem has a button, such as **Reload** or **Link file...**; the cross dismisses it. Nothing opens by itself.

![The list of problems, opened](pictures/trouble-problems.png)

At the right, beside **Settings...**, it says what Evenflow plays through.

## No window opens

**The terminal says "Evenflow found no screen to open its window on"**. The terminal does not know your desktop, usually because it was opened through SSH, or is a tmux session that was last used through SSH. Start Evenflow from a terminal opened on the desktop itself. To go on in the same one, set `DISPLAY` and `XAUTHORITY` to what `echo $DISPLAY $XAUTHORITY` prints in a terminal on the desktop.

## No sound

**The status bar says "No audio: ..."**. Evenflow found nothing to play through, and the message says why.

- "No JACK server is running": under PipeWire, start Evenflow with `pw-jack` in front, as in [Start it](getting-started.md#start-it).
- With ALSA, another program may be using the sound card. Close it, or choose another device in **Settings... > Audio**, and click **Apply**.

**The status bar says what Evenflow plays through**, such as a JACK client. Follow the sound:

1. Does Main's meter move? If it does, the sound leaves Evenflow but does not reach the speakers. Connect `Main L` and `Main R`: see [Connect it to your speakers](getting-started.md#connect-it-to-your-speakers). You have to do this after every start, and after **Apply** in the audio settings.
2. Does the track's meter move, but Main's does not? Look for **M** (mute) on the track, **S** (solo) on another track, and Main's volume.
3. Does no meter move? Is the transport running, and is the clip bright? Does the clip say "(offline)"? Then [its file is missing](projects.md#a-file-is-missing). Is **Active** on in the clip's settings? Does the MIDI Track have an Instrument that is **On** and has not crashed?

## Crackles and dropouts

**Dropouts** in the status bar counts them. They mean that the computer did not finish in time.

- Make the buffer larger. With PipeWire, for example: `pw-metadata -n settings 0 clock.force-quantum 512` (0 goes back to normal). With ALSA, set the buffer size in **Settings... > Audio**.
- Set **Stretch** to *Tape*, or off, for clips where you do not hear the difference.
- Close other programs, and switch off plugins that you do not need.

Make sure that you run the `release` build. A `debug` build is many times slower.

## A clip plays at the wrong speed

Evenflow guessed its tempo wrong. Try **/2**, **x2** or **Fit to bars**: see [The clip's own tempo](audio-clips.md#the-clips-own-tempo).

## A plugin is not in the list

- Is it a VST3 or CLAP plugin for Linux? Evenflow does not load VST2, LV2 or Windows plugins.
- Is its folder listed in **Settings... > Plugins**? Add it, and click **Rescan**.
- Is it on the same page under those that crashed the scan? Click **Enable**.
- Effects are offered under **+ Device** on every track, and instruments only on a MIDI Track. If it has one already, use **Replace...** on its card.

## A plugin went silent

It crashed. Click **Reload** on its card, or beside its message in the list of problems. See [When a plugin crashes](plugins.md#when-a-plugin-crashes).

## A control moves by itself

A mapping moves it. Click the tag beside it, such as *L1*, for the list of what does. One in **Range** mode sets it from end to end: move the control to [take it over](modulation.md#taking-a-control-over).

## A mapping does nothing

You may be holding the control: click **Release** on it, or **Release all** at the right of the tabs.

## The tempo cannot be changed

The tempo cannot be changed while Evenflow [follows a MIDI clock](cv-and-sync.md#midi-clock).

## A launched clip does not start

It waits for the next bar, or whatever **Launch** in the transport bar says. While Evenflow follows a MIDI clock and the other device is stopped, it waits for that. Press Play to start without it.

## A Hardware CV out

- **0 V, whatever you do**: the port is not connected, or the interface's own mixer does not send it on.
- **It falls back to 0 V within seconds**: the output is not DC-coupled.
- **The pitch is out of tune**: [calibrate](cv-and-sync.md#calibrate-with-a-voltmeter) the output, and tune the oscillator to 0 V.
- **A message says that it is clipping**: you asked for more volts than the output can give. Check its **Span**.

## Evenflow or the computer crashed

Start Evenflow again and open the Project. It offers the [recovery copy](projects.md#autosave-and-recovery).

After a crash of Evenflow, the next start also shows a report of it. **Save report...** writes it to a file that you can [attach to an issue](#report-a-fault). Evenflow never sends it anywhere. The report leaves out every line that can name your folders, files or tracks, unless you tick **Include the names of folders, files and tracks**. Under **What were you doing?** and **What is broken?** you can write down what the report cannot know; it is saved at the top of the file. Read the report before you share it: what the window shows is exactly what is saved.

The report is offered once. The last ten stay in `~/.config/Evenflow/reports`, with those names in them.

## Start afresh

The settings are in `~/.config/Evenflow`. If Evenflow does not start properly, close it, rename that folder, and start again with the defaults. Your Projects are not touched, but calibrations of Hardware CV outs are kept there too, and have to be made again.

## Report a fault

Please open an [issue](https://github.com/nickmarrone/evenflow/issues). Say what you did, what you expected and what happened, and copy what the status bar and the list of problems say. **File > Export Report...** saves these and more as a file to attach. If Evenflow crashed, attach the [report of the crash](#evenflow-or-the-computer-crashed) instead.
