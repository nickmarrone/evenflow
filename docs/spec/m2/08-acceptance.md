# Milestone 2 acceptance

Milestone 2 is done when every *must* in the milestone 2 files holds, each is covered by an automated test where the behaviour can be observed without a person, all of [milestone 1's acceptance](../m1/11-acceptance.md) still passes, and the scenarios below do. A coverage list names what checks each, as in milestone 1.

## Test layers

Milestone 1's layers, [TEST-1 to TEST-5](../m1/11-acceptance.md), go on as they are. New ones:

- **TEST-6** *Effect measurements* run offline in CI: test signals go through each built-in effect, and its frequency response, levels, times, noise and aliasing are compared with the numbers in [Built-in effects](06-effects.md), at 44.1, 48 and 96 kHz.
- **TEST-7** *Window tests* go through every control this milestone adds, through the real window, as the milestone 1 suite does ([Testing the window](../../testing-the-window.md)).
- **TEST-8** The test plugins of [TEST-5](../m1/11-acceptance.md) also have a sidechain input, three outputs, an answer to each MIDI channel of its own, parameters that can be modulated per note, and report the end of each note.
- **TEST-9** *Listening checks*, by a person, with a written list of what to play: the reverb, the delay's time changes, the compressor's release, and the filter at high resonance.

## Scenarios

Numbered on from milestone 1's.

11. **Group bus.** Eight tracks in two Groups inside a third, with an effect on each Group, play into Main. The output equals the same mix rendered by hand from the single tracks, sample for sample, and stays so when one track's plugin reports 1000 samples of latency.
12. **Sends and Returns.** Three tracks send to a reverb, which sends to a delay, which sends back to the reverb. An impulse comes round the loop exactly one block late each time, and the dry tracks and the first echo are lined up.
13. **Solo through the mix.** Soloing a track inside two Groups with a Send to a Return: it is heard with its Groups' effects and its reverb, and nothing else is.
14. **Pumping bass.** A kick on one track drives a compressor on another by its sidechain. The gain falls on the sample the kick is heard, with a plugin of 512 samples of latency on either track. Muting the kick leaves the pumping.
15. **Stack of three.** An Instrument Stack splits the keyboard between two CLAP instruments and puts a VST3 instrument over the top by velocity. One Macro moves a parameter in each, and a second one the Layer Selector of an Effect Stack behind it. The test plugins receive just the notes of their zones.
16. **Note by note.** A chord held on a CLAP instrument has a per-voice envelope on a parameter: each note's value follows its own envelope from its own start. The same mapping on a VST3 instrument follows the most recent note and is marked mono.
17. **Vibrato on single voices of CV.** A four-voice pitch and gate device plays a chord in which each voice has an LFO that starts with its note. The four voltages, measured through the loopback, each match their own LFO within 0.1 % of the span.
18. **Follower to the rack.** A follower on a drum track drives a CV output device's level. The voltage follows the loudness of the drums, and is lined up with the sound of them at Main.
19. **Song that plays itself.** Four Scenes with a Next Action each, and clips with two-way Next Actions inside, play for ten minutes without a gap or a late start. Played again, they make the same choices.
20. **Tempo by Scene.** Scenes at 90 BPM in 3/4 and 120 BPM in 4/4 are launched in turn: stretched clips, synced Modulators, MIDI clock and CV clock all change over on the same downbeat.
21. **Several outputs.** A plugin with three stereo outputs feeds three tracks, one of which goes to its own hardware output, and two MIDI Tracks play it on two channels. All arrive together.
22. **Old and new Projects.** A Project from milestone 1 opens and renders as before. One that uses everything in this milestone saves, reopens identically, and comes back after a forced kill, as in scenario 9.
23. **Crash in a Layer.** The crash-on-command plugin crashes in one Layer of a Stack: that Layer goes silent and is shown as crashed, the others play on, and reloading it restores its state.
