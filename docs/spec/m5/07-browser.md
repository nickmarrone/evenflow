# The browser

- **BRW-1** The *browser* is a panel at the left of the window ([Q9](open-points.md#q9)), closed at first, with *Sounds and files*, *Devices*, *Plugins*, *Presets*, *Grooves*, *Tunings* and *This Project*.
  - *Detail (proposed).* It shares the left panel with *CV*, behind a tab. *Sounds and files* is called *Sounds* on its button. While something is typed, each button says how many that section has.
- **BRW-2** *Sounds and files* shows folders that the user adds. Nothing outside them is looked at. Files that Evenflow can read are listed with length, tempo where it is known, sample rate and channels.
- **BRW-3** One field searches all of it by parts of names, folder names, tags, makers and kinds, as it is typed. Results come within 100 ms with 100 000 files *(proposed)*.
- **BRW-4** The list of files is made in the background, kept in the user's cache, and brought up to date when folders change, without slowing sound. A folder on a drive that is missing is shown so and keeps its entries.
- **BRW-5** The user can give anything in the browser tags of their own and mark it as a favourite. These are kept on the computer, with the file's content for sounds, so that a moved file keeps them *(proposed)*. No file is changed.
  - *Detail (proposed).* Typing *favourite* finds the favourites.
- **BRW-6** Dragging or Return puts what is chosen where it belongs: sounds and `.mid` files into Slots, on the Timeline or on a new track as [importing](../m1/03-audio-clips.md) does; Devices, plugins and presets into a chain; grooves and tunings on a clip or a track. What cannot go there says so while it is dragged.
  - *Detail (proposed).* With Return, a sound goes into the selected Slot, or on the Timeline at the play position, or on a new track where the selected one is of another kind. A Device, plugin or preset goes into the Chain that is shown. A groove goes on the selected clip, or on all clips of the selected track.
- **BRW-7** *Swap*: with a Device or a clip selected, the arrows go through presets or sounds and each is tried in its place, as one undo step at the end.
  - *Detail (proposed).* A clip on the Timeline keeps its place, and a sound that is longer is cut to its length. For a Device only its own presets are listed meanwhile. Return or Esc ends it, and what was tried last stays.
- **BRW-8** *Preview* plays a sound when it is chosen, on the cue output ([CUE-1](01-controllers.md)) if there is one and else on Main, with a volume of its own. It starts at once, or, with *In time*, on the next beat, stretched to the Project's tempo. It is never recorded or exported.
- **BRW-9** *Presets* lists Evenflow's, the user's, and those that plugins keep in the places their formats define: `.vstpreset` files and what a CLAP plugin offers by its preset discovery. Loading one is as [DEV-3](../m2/05-devices-and-presets.md) has it. Reading them happens in the scanner's processes, so a plugin that crashes there does no harm.
  - *Detail (proposed).* `.vstpreset` files say themselves which plugin they are for, and are read without it. They are looked for in the folders that VST3 defines for presets. A CLAP plugin loads its preset itself; the Project then keeps what the plugin made of it.
- **BRW-10** *This Project* lists the media, with where each is used, and goes there.
- **BRW-11** The browser never holds back sound: no file is read on the audio thread, and a folder that does not answer is left out until it does.
