# Plugins and presets

Evenflow plays VST3 and CLAP plugins for Linux: Instruments in MIDI Tracks, and effects in any track and on Main.

## Find your plugins

Evenflow looks for plugins when it starts, in the standard folders:

- VST3: `~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3`
- CLAP: `~/.clap`, `/usr/lib/clap`, and the folders in `CLAP_PATH`

It remembers what it found, so only the first start takes long. To add a folder of your own, or to look again after you installed something, open **Settings... > Plugins**.

## The chain

Click a track's name, and the tab **Chain** in the lower area shows its chain: the devices that the sound goes through, from left to right.

![The chain of a MIDI Track](pictures/chain.png)

- Click **+ Device** to add one: an Instrument on a MIDI Track, one of [Evenflow's own effects](effects.md), a plugin, a [Stack](stacks.md), a [CV level or a clock](cv-and-sync.md). On the Instrument's card, **Replace...** puts another one in its place.
- Drag a card by its head to move an effect. The menu **...** on the card also has **Move left** and **Move right**, **Duplicate** and **Remove**.
- Drag the card onto another track to move the device there, or choose the track, Main or a Layer under **Move to** in its menu. What is mapped to the device stays mapped.
- **Rename...** in the menu gives the device a name of your own. Leave it empty to go back to what it is.
- The round switch switches a device off without removing it. An effect that is off lets the sound through.
- The arrows at the right of the head fold a card to a narrow strip, which has its name, its switch and its level.
- **Editor** opens the plugin's own window.
- **Parameters...** opens a list of all its settings. Those that you choose [for its panel](#the-parameter-list) are on the card too.

The strip beside the tabs shows the whole chain, with a frame around what is in sight. Click a device there to go to it. When you make the lower area taller, by dragging the handle beside **+ Device** or with **Fill**, the effects show their pictures.

The chain scrolls sideways when it is longer than the window. Plugins load in the background, so a big one can take a moment to sound. Evenflow evens out the delay that some plugins add, so that all tracks stay together.

## Plugin windows

Plugins' windows stay above the main window. **View > Hide Plugin Windows** (Ctrl+Shift+E) puts them all away, and the same keys bring them back.

## The parameter list

![The parameters of a plugin](pictures/parameters.png)

It works for every plugin, also for one without a window of its own. Type a part of a name into the search field to find a parameter. Double-click a slider for the default. **Refresh** reads the values from the plugin again, should the list be out of date.

From here you can also [modulate](modulation.md) any parameter.

Some plugins have hundreds. Tick **In the panel** beside those you use, and only they are listed from then on, in the order you give them with **^** and **v**. While **Add touched** is on, every control you move in the plugin's own window is added. **Show all** brings the whole list back for the moment.

## Compare two settings

Every plugin and effect has two states, **A** and **B**. Change something, click **B**, and change it another way there; **A** goes back. **Copy to the other state** in the card's menu **...** makes the other state the same as this one. Mappings belong to both.

A plugin has to load the other state, which can take a moment.

## Presets

The button **Presets** on a card has the presets for that device, and:

- **Save...** keeps the present settings under a name
- **Save as Default** makes a new one start with them, and **Forget the Default** takes that back
- **Your Presets** renames a preset of yours, or moves it to the trash

Choose a preset to load it. To add a device with a preset at once, choose **+ Device > From Preset**. The presets under **Evenflow** come with the effects.

A preset of a Stack has everything in it, with plugins, Macros and Modulators, but no mappings to or from the outside. Presets are folders in `~/.config/Evenflow/Presets`, one for each, which you can copy, rename and delete.

## Copy devices

Click a device's card, press Ctrl+C, go to another track and press Ctrl+V. Shift+click selects several. A plugin comes with its settings.

## When a plugin crashes

Plugins run outside Evenflow, in a process called a **Sandbox**. If one crashes, Evenflow and the rest of your song play on, and only what was in that Sandbox goes silent.

![A crashed plugin in the chain](pictures/trouble-chain.png)

![The message about it](pictures/trouble-problems.png)

Click **Reload** on its card, or beside the message in the [list of problems](troubleshooting.md). The plugin comes back with the settings it had at the last save or autosave.

By default all plugins share one Sandbox, which costs the least computing power. If one plugin crashes often, give it a process of its own: in **Settings... > Plugins**, tick **run alone** beside it. Or choose *A process for each plugin* for all of them.

A plugin that crashes twice while Evenflow looks for plugins is no longer offered. It is tried again when its file changes, for example after an update, or when you click **Enable** on the same page.

## When a plugin is missing

If you open a Project on a computer that lacks one of its plugins, the plugin's place in the chain is kept, with its settings, but nothing is heard through it. To hear the rest of the chain, switch the plugin off. To get it back, install the plugin, scan again, and open the Project again.
