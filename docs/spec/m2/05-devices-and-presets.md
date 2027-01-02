# Devices, presets and plugin panels

## Comparing and presets

- **DEV-1** Every built-in device and every plugin has two *states*, A and B. Both start out the same. A switch goes from one to the other, and *Copy to the other* makes them equal. Both are saved with the Project. Going from one to the other is an undo step, and for a built-in device is heard without a click *(proposed)*.
  - *Detail (proposed).* A plugin plays on in the state it is in until the other has loaded. Meanwhile its parameters cannot be changed, and its window, if open, closes and opens again with the other.
  - *Detail (proposed).* The states hold a device's settings or a plugin's own state. Whether the device is switched on, and what its sidechain listens to, are the same in both. Stacks and the devices for CV have no states.
  - *Detail (proposed).* *Copy to the other* is an undo step. A plugin's state B is in `state/<id>-b.bin` ([PRJ-13](../m1/08-project.md)).
- **DEV-2** Mappings belong to the device, not to a state, so they are the same in A and B *(proposed)*.
- **DEV-3** A *preset* is a file that holds the settings of one device, plugin, Stack or Modulator. The user saves one under a name, loads one onto a device of the same kind, or adds a device from it. Loading one is one undo step.
  - *Detail (proposed).* Loaded onto a device, a preset replaces its settings in the state it is in, A or B, and leaves the rest: the other state, the switch, the sidechain and the mappings from and to it. For a Stack that is all that is in it, so mappings from outside to something in it go. A Modulator also keeps its name, its colour and what it does.
  - *Detail (proposed).* A preset holds the state the device is in, A or B, not both. The devices for CV have no presets.
- **DEV-4** A plugin's preset holds its whole state and its panel (PLG-70). A Stack's holds its Layers with everything in them, its Macros, its Modulators, and the mappings that stay inside it. Mappings from or to anything outside are left out of a preset, and so are media files.
- **DEV-5** Presets are in a folder of the user's, one subfolder for each kind of device, in the same form as the Project ([ADR 0008](../../adr/0008-project-folder-json.md)): a JSON document, with each plugin state beside it as its own file. They can be renamed, copied and deleted as files. A preset that cannot be read is listed as such and changes nothing.
  - *Detail (proposed).* The folder is `Presets` in the app's settings folder. A preset is a folder with the preset's name, in the subfolder of its kind, with `preset.json` and `state/` in it. A name is one that can be a folder's on every system. Saving under a name that is taken asks first.
- **DEV-6** *Save as default* makes the present settings those a new device of this kind, or a new instance of this plugin, starts with. *Forget the default* goes back to Evenflow's or the plugin's own.
  - *Detail (proposed).* Defaults are in `Defaults`, beside `Presets`, one for each kind. One that cannot be read is passed over. What is pasted, duplicated or added from a preset does not take the default.
- **DEV-7** Evenflow comes with a few presets of its own for each built-in effect, made for it *(proposed)*. They cannot be overwritten.
  - *Detail (proposed).* They are part of the program and are listed apart from the user's, under *Evenflow*. One loaded or added leaves Mix as it is, or as it is in a new effect, since how much is wanted goes by whether the effect is on a Return ([FX-4](06-effects.md)).
- **DEV-8** A preset made by a newer Evenflow is refused with a clear message; one made by an older version opens ([PRJ-2](../m1/08-project.md)).
- **DEV-9** The user can give every Device a name of their own, which is then shown wherever the Device is named. Without one it is called what it is, and a Stack what it was called at first. The finder finds it by what it is as well. The name is saved with the Project and copied with the Device, and is not in a preset *(proposed)*.
- **DEV-10** The user can rename their own presets, tunings ([SCL-3](../m5/03-tunings-and-mpe.md)) and pitch tables ([TUN-10](../m4/07-tuner.md)) in the app, and take them away, where they are chosen. None is written over by a new name *(proposed)*.
  - *Detail (proposed).* A preset or a tuning goes to the system's trash, a tuning with its keyboard mapping. A Project that uses a tuning has its own copy and stays as it is. The voices of the open Project follow the new name of a pitch table as one undo step; those of other Projects say that the table is not there, as do all once it is taken away.

## A plugin's panel

- **PLG-70** The user can choose which of a plugin's parameters its generic panel shows, and in what order. Parameters can be added by touching them in the plugin's editor ([PLG-21](../m1/06-plugins.md)). Until the user chooses, every parameter is listed ([PLG-20](../m1/06-plugins.md)).
  - *Detail (proposed).* In the full list each parameter has a tick, which puts it at the end of the panel or takes it out. In the panel each can be moved up and down. While *Add touched* is on, what is touched in the plugin's editor is added; it goes off when the panel is opened again. With nothing ticked, every parameter is listed again.
- **PLG-71** The full, searchable list stays within reach, and a parameter left out of the panel is still a Destination. A parameter that is modulated or driven is shown even if it was left out *(proposed)*.
  - *Detail (proposed).* *Show all* goes between the panel and the full list. The parameters shown because they are modulated come after those chosen.
- **PLG-72** The choice is saved with the instance, and *Save as default* (DEV-6) makes it the choice for new instances.

## Decided in review

1. **States A and B for plugins** (DEV-1). Each switch loads the plugin's whole state, which some plugins do slowly or with a click. *Decided:* offer it, off the audio thread ([PLG-13](../m1/06-plugins.md)), with the old state playing until the new one is loaded, and do not promise that it is free of clicks.
2. **Reading presets in the plugin formats' own files.** *Decided:* with the browser in milestone 5; until then the plugin's own editor does it.
