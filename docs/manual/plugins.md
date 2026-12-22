# Plugins and presets

Evenflow plays VST3 and CLAP plugins for Linux: Instruments in MIDI Tracks, and effects in any track and on Main.

## Find your plugins

Evenflow looks for plugins when it starts, in the standard folders:

- VST3: `~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3`
- CLAP: `~/.clap`, `/usr/lib/clap`, and the folders in `CLAP_PATH`

It remembers what it found, so only the first start takes long. To add a folder of your own, or to look again after you installed something, open **Settings... > Plugins**.

## The chain

Click a track's name, and the detail area shows its chain: the devices that the sound goes through, from left to right.

![The chain of a MIDI Track](pictures/chain.png)

- On a MIDI Track, click **Choose...** on the card *Instrument*. **Replace...** puts another one in its place.
- Click **+ Effect...** to add an effect at the end: one of [Evenflow's own](effects.md) or a plugin. A MIDI Track needs an Instrument first.
- **<** and **>** move an effect earlier or later.
- **On** switches a plugin off without removing it. An effect that is off lets the sound through.
- **Editor** opens the plugin's own window.
- **Parameters...** opens a list of all its settings.

The chain scrolls sideways when it is longer than the window. Plugins load in the background, so a big one can take a moment to sound. Evenflow evens out the delay that some plugins add, so that all tracks stay together.

## Plugin windows

Plugins' windows stay above the main window. **View > Hide Plugin Windows** (Ctrl+Shift+E) puts them all away, and the same keys bring them back.

## The parameter list

![The parameters of a plugin](pictures/parameters.png)

It works for every plugin, also for one without a window of its own. Type a part of a name into the search field to find a parameter. Double-click a slider for the default. **Refresh** reads the values from the plugin again, should the list be out of date.

From here you can also [modulate](modulation.md) any parameter.

Some plugins have hundreds. Tick **In the panel** beside those you use, and only they are listed from then on, in the order you give them with **^** and **v**. While **Add touched** is on, every control you move in the plugin's own window is added. **Show all** brings the whole list back for the moment.

## Compare two settings

Every plugin and effect has two states, **A** and **B**. Change something, click **A** to go to **B**, and change it another way there: each click goes from one to the other. **> B** makes the other state the same as this one. Mappings belong to both.

A plugin has to load the other state, which can take a moment.

## Presets

The button **Presets** on a card has the presets for that device, and:

- **Save...** keeps the present settings under a name
- **Save as Default** makes a new one start with them, and **Forget the Default** takes that back

Choose a preset to load it. To add a device with a preset at once, choose **+ Effect... > From Preset**, or the same in the Instrument's menu. The presets under **Evenflow** come with the effects.

A preset of a Stack has everything in it, with plugins, Macros and Modulators, but no mappings to or from the outside. Presets are folders in `~/.config/Evenflow/Presets`, one for each, which you can copy, rename and delete.

## Copy devices

Click a device's card, press Ctrl+C, go to another track and press Ctrl+V. Shift+click selects several. A plugin comes with its settings.

## When a plugin crashes

Plugins run outside Evenflow, in a process called a **Sandbox**. If one crashes, Evenflow and the rest of your song play on, and only what was in that Sandbox goes silent.

![A crashed plugin in the chain](pictures/trouble-chain.png)

![The message about it](pictures/trouble-problems.png)

Click **Reload** on its card, or click the message. The plugin comes back with the settings it had at the last save or autosave.

By default all plugins share one Sandbox, which costs the least computing power. If one plugin crashes often, give it a process of its own: in **Settings... > Plugins**, tick **run alone** beside it. Or choose *A process for each plugin* for all of them.

A plugin that crashes twice while Evenflow looks for plugins is no longer offered. It is tried again when its file changes, for example after an update, or when you click **Enable** on the same page.

## When a plugin is missing

If you open a Project on a computer that lacks one of its plugins, the plugin's place in the chain is kept, with its settings, but nothing is heard through it. To hear the rest of the chain, switch the plugin off. To get it back, install the plugin, scan again, and open the Project again.
