# Milestone 1: first sound from the Grid

A plain UI on Linux, Grid only, no recording. Audio clips stretched to tempo and launched from Slots and Scenes; MIDI Tracks driving VST3 and CLAP instruments in Sandboxes; an LFO reaching any parameter, plugin parameter or CV output; polyphonic CV, gate and clock out; MIDI clock in and out. Windows and macOS build and pass the engine tests in CI but are not used.

| File | Requirement ids |
|---|---|
| [Engine and audio I/O](01-engine-and-audio-io.md) | IO, RT, SIG, LAT, PERF, PLAT |
| [Transport and the Grid](02-transport-and-grid.md) | TR, GRID |
| [Audio clips and Stretch](03-audio-clips.md) | AUD |
| [MIDI clips and the note editor](04-midi-clips.md) | MID |
| [Tracks and mixer](05-tracks-and-mixer.md) | TRK, MIX |
| [Plugins](06-plugins.md) | PLG |
| [CV and MIDI sync](07-cv-and-sync.md) | CV, SYNC |
| [Projects, saving and undo](08-project.md) | PRJ |
| [Modulation and the LFO](09-modulation.md) | MOD, LFO |
| [User interface](10-ui.md) | UI |
| [Acceptance](11-acceptance.md) | TEST, scenarios |

## Not in milestone 1

Timeline, automation, Clip Automation and Clip Modulation; recording of any kind; Groups, Returns, Sends and sidechains; Stacks and Macros; Modulators other than the LFO; built-in effects and MIDI effects; Next Actions and launch modes other than trigger; CV input; MIDI mapping; grooves, tunings, MPE, Link; freeze, bounce and export; the browser; Windows and macOS releases.

## Open points

Each file ends with its open points. In summary:

1. 64-bit summing at mix points ([03](03-audio-clips.md)). Recommendation: yes.
2. Save As copies media into a new folder ([08](08-project.md)). Recommendation: yes, with hard links where possible.
3. Per-Amount unipolar switch ([09](09-modulation.md)). Recommendation: yes.
4. Reference note for 0 V and default gate level ([07](07-cv-and-sync.md)). Recommendation: MIDI 60 and +5 V.

Values marked *(proposed)* throughout were chosen while writing and are open to change in review.
