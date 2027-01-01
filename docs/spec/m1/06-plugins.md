# Plugins

How plugins are hosted is set by [ADR 0005](../../adr/0005-plugins-in-sandboxes-hosted-directly.md); this file says how it behaves.

## Finding plugins

- **PLG-1** Evenflow finds VST3 and CLAP plugins in the standard folders for each format (on Linux `~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3`, `~/.clap`, `/usr/lib/clap` and the folders in `CLAP_PATH`) and in folders the user adds. Each folder can be switched off.
- **PLG-2** Scanning runs in separate processes, so a plugin that crashes or hangs while being scanned fails alone. A plugin that crashes the scan twice is disabled until its file changes; the user can re-enable it.
- **PLG-3** Scan results are cached in the user's settings and refreshed for files whose modification time changed. A *clean rescan* drops the cache and scans everything again.
- **PLG-4** Instruments can be placed only in the Instrument position of a MIDI Track; effects anywhere effects go.
  - *Detail (proposed).* The menus that offer plugins give each one's name and format, since a plugin installed in both has the same name in both.

## Sandboxes

- **PLG-10** The Sandbox mode is set in the plugin settings: *Shared* (default), *By vendor* or *Each plugin alone*. Any single plugin can be set to run alone.
- **PLG-11** Each audio block, the engine hands a Sandbox its plugins' input and collects their output within the same block, so a Sandbox adds CPU time but no latency *(proposed)*.
  - *Detail (proposed).* Plugins of one Sandbox that do not hear each other play side by side, on up to four threads. One plugin is never on two threads at once. If one crashes the Sandbox, that one is named, not those that played beside it.
- **PLG-12** A Sandbox that crashes or misses its deadline repeatedly: its plugins output silence and are shown as crashed; the rest of the Project keeps playing. The user can reload them, which restores their state from the last save or autosave ([PRJ-13](08-project.md)).
  - *Detail (proposed).* "Repeatedly" means five seconds of sound: the time of every block the Sandbox misses is added up, the time of every block it makes is taken off again, down to nothing, and at five seconds the Sandbox is ended. A shorter hold-up is reported, and its plugins play again once it has caught up.
  - *Detail (proposed).* Every plugin of the Sandbox is crashed with it. A crashed plugin stays so, through edits and changed settings, until the user reloads it: on its card in the chain, that plugin alone, so that the one to blame can be found; or in the status area, all that crashed together. A reload starts a fresh Sandbox where one is needed and is no undo step. It takes the state of the last save, or of an autosave made since (or the recovery copy the Project was restored from); a Project never saved has neither, and its plugins start with their defaults. Until then a crashed plugin counts for latency as it did, so that the other tracks do not move.
- **PLG-13** Plugins are loaded off the audio thread and swapped into the render graph once ready.
  - *Detail (proposed).* A plugin also loads off the UI thread, on a loader thread, so an edit that adds one returns at once. Until it is ready, its place in the chain is a pass-through, as for a switched-off device ([TRK-3](05-tracks-and-mixer.md)), and a loading Instrument plays nothing; the other devices and tracks play on unchanged. When it is ready the Project is compiled again and the new render graph is swapped in. A plugin that then fails to load is missing ([PLG-50](#state)). Without an audio device there is no sample rate to load it at: its card says so, and its parameters and editor open once there is one.

## Parameters

- **PLG-20** Every parameter a plugin publishes is listed in a generic, searchable panel, and every one is a Destination. Parameters the plugin marks hidden or read-only are not listed.
- **PLG-21** Touching a control in the plugin's own editor (the format's begin-gesture event) makes that parameter the *touched parameter*, ready to be mapped or modulated.
  - *Detail (proposed).* The touched parameter is named at the top of the modulation panel, with its track and plugin. While a Source is picked ([MOD-10](09-modulation.md)), clicking it there maps it, whether it was touched before or after the Source was picked; touching alone never maps, so the user can try a control while mapping. It stays the touched parameter until another is touched, another Project is opened or its device is removed. Changes made in the generic panel, or by the plugin itself without a gesture, do not touch a parameter. It is not saved, and not undone.
- **PLG-22** The generic panel and the plugin's editor stay in step both ways.
  - *Detail (proposed).* The panel shows the value each parameter has in the plugin now, whoever set it last: the panel, the plugin's editor or the plugin itself; modulation does not move it (PLG-23). A parameter changed in the editor, like one changed in the panel, is saved with the plugin's state (PLG-50) but does not by itself count as an unsaved change of the Project.
- **PLG-23** Parameter changes and modulation reach a plugin sample-accurately: CLAP plugins receive parameter and modulation events at their sample offsets, and modulation uses the format's non-destructive modulation events where offered: at least one every 32 samples while it moves, each the distance from the value the user set, which stays the plugin's own *(proposed)*. VST3 plugins receive parameter changes as several points per block, at least one every 32 samples while a value moves *(proposed)*. So do CLAP plugins for a parameter that takes no modulation events. Such points take the place of the value the user set, which Evenflow keeps meanwhile: it is what the panel shows as the parameter's value, what the modulation goes around, and what the plugin gets back when the modulation ends *(proposed)*.
- **PLG-24** Notes reach a plugin at their sample offsets, with note ids where the format has them.

## Editors

- **PLG-30** A plugin's editor opens in its own floating window titled with the track and plugin names. Several editors can be open at once. A command hides or shows all of them.
  - *Detail (proposed): opening.* An **Editor** button on the device's card in the chain opens the window, or brings it to the front if it is open. The button is available while the plugin runs; a plugin without an editor says so. The title is "Track – Plugin" and follows a renamed track. The window stays above Evenflow's own window, and is the size the plugin asks for; the user can resize it where the plugin allows that. A plugin that only offers a window of its own making is given the title and the window to stay above.
  - *Detail (proposed): closing.* Closing the window closes the editor and leaves the plugin playing. The editor also closes with its plugin: when the device is removed or replaced, the Project is closed, or the Sandbox crashes; a plugin reloaded after a crash does not reopen it. Which editors are open is not saved.
  - *Detail (proposed): the command.* **Hide Plugin Windows** in the View menu (Ctrl+Shift+E, or Cmd+Shift+E on macOS) hides every open editor if any is shown; otherwise it reads **Show Plugin Windows** and shows them all where they were. A hidden editor stays open; opening one from its card shows that one.
- **PLG-31** On Linux, editors run under X11 or XWayland; a plugin whose editor needs X11 works in a Wayland session through XWayland.
  - *Detail (proposed).* Every editor's window on Linux is an X11 window, which a Wayland session shows through XWayland. Without an X11 display, opening an editor says so, and the plugin and its generic panel work as before.

## Latency

- **PLG-40** A plugin's reported latency is compensated ([LAT-1](01-engine-and-audio-io.md)). When a plugin changes its latency, compensation is recomputed ([LAT-2](01-engine-and-audio-io.md)).

## State

- **PLG-50** A plugin's state is saved to its own file in the Project ([PRJ-13](08-project.md)) and restored on open. A missing plugin keeps its state file and its place in the chain, plays silence, and is shown as missing, so the Project survives opening on a machine without it.
