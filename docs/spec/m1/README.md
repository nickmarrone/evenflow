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

The tests that check each of them: [coverage](coverage.md).

## Not in milestone 1

Timeline, automation, Clip Automation and Clip Modulation; recording of any kind; Groups, Returns, Sends and sidechains; Stacks and Macros; Modulators other than the LFO; built-in effects and MIDI effects; Next Actions and launch modes other than trigger; CV input; MIDI mapping; grooves, tunings, MPE, Link; freeze, bounce and export; the browser; Windows and macOS releases.

## Decided in review

1. Mix points sum in 64-bit accumulators ([SIG-4](01-engine-and-audio-io.md)).
2. Save As makes a new Project folder, copying media with hard links where possible ([PRJ-11](08-project.md)).
3. Each Amount has a unipolar switch ([MOD-16](09-modulation.md)).
4. 0 V is MIDI note 60 by default, and gates are +5 V by default ([CV-11, CV-13](07-cv-and-sync.md)).

Values marked *(proposed)* throughout were chosen while writing and are open to change in review.
