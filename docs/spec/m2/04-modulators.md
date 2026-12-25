# Modulators and per-voice modulation

This adds to [Modulation and the LFO](../m1/09-modulation.md): four more Modulators, what all Modulators share, and modulation that differs from note to note.

## Every Modulator

- **MOD-17** A Modulator belongs to a track of any kind, Groups, Returns and Main included, to a Stack, or to the Project. It has a name, a colour and an on/off switch. Switched off, its Amounts add nothing and fade away in a few milliseconds; a Range mapping then leaves its Destination at the control's value *(proposed)*.
- **MOD-18** A Modulator can be duplicated, with or without its Amounts, and moved to another owner with them.
- **MOD-19** Every continuous setting of a Modulator is a Destination, rates and times included, as are switches and lists ([MOD-8](../m1/09-modulation.md)).
- **MOD-20** *Level* and *Bias* work for every Modulator as they do for the LFO ([LFO-6](../m1/09-modulation.md)). A unipolar Modulator's output stops at 0 and +1.
- **MOD-21** *(From milestone 4 on a gate in a cable: [TOOL-47](../m4/11-cv-tools.md).)* A Modulator that something starts (an envelope, a free LFO, a free step sequencer) has a *trigger*, one of:
  - *Notes* of a MIDI Track: each note starts it, and it is held until the note ends;
  - *Launches* on a track: each start of a clip starts it, and it is held until the clip stops. A loop coming round is not a start;
  - *Transport*: the transport starting, held while it runs;
  - *By hand* only, held while its Retrigger control is held.

  The track is the one the Modulator is on unless the user picks another. The Retrigger control ([LFO-8](../m1/09-modulation.md)) works with any of them. An envelope's default is Notes on a MIDI Track and Launches elsewhere; on the Project it is Transport. An LFO's and a step sequencer's is Transport, which is what milestone 1 did *(proposed)*.
- **MOD-22** A Modulator starts on the sample its trigger falls on, notes and launches inside a block included.

## Envelope

- **ENV-1** The envelope is unipolar. It has the stages *delay*, *attack*, *hold*, *decay*, *sustain* and *release*: it waits, rises to its peak, stays there, falls to the sustain level, stays there while it is held, and falls to 0 after.
- **ENV-2** Delay, attack, hold, decay and release are 0 to 60 s each; defaults 0, 5 ms, 0, 300 ms and 200 ms. Sustain is 0–100 %, default 70 % *(proposed)*.
- **ENV-3** Attack, decay and release each have a *curve*, −100 % to +100 %, with the bend of [MOD-4](../m1/09-modulation.md). The default is 0 for the attack and +50 % for the others, so that they fall fast and then slowly *(proposed)*.
- **ENV-4** *Mode*: *Held* (default) works as above. *Once* plays every stage but sustain through to the end, however long it is held. *Loop* goes round attack, hold and decay while it is held, then releases. Milestone 4 has other modes in their place, and Loop as a switch ([TOOL-67](../m4/11-cv-tools.md)).
- **ENV-5** An envelope started again before it has ended goes on from the value it has, so it never jumps. A switch, *From zero*, makes it start from 0 instead.
- **ENV-6** *Velocity*, 0–100 %, default 0, is how much the note's velocity scales the peak: at 100 % a velocity of 1 gives nearly nothing and 127 the whole. Other triggers count as 127 *(proposed)*.
- **ENV-7** If it is shared by several notes (it is not per voice, VOX-1), a new note starts it again unless *Legato* is on; with Legato, it starts with the first note and is released with the last.

## Follower

- **FOL-1** The follower's output is how loud a signal is. It is unipolar. The signal is chosen as a sidechain's is ([SIDE-2](02-routing.md)): any track at any tap point. By default it is the follower's own track before its effects, so that it can drive those effects without a loop; for a follower on the Project it is Main's before its effects *(proposed)*.
- **FOL-2** *Gain*: −24 to +48 dB, default 0 dB, before measuring. *Low cut* and *high cut* filters, 20 Hz to 20 kHz, 12 dB per octave, off by default, choose the part of the spectrum that counts *(proposed)*.
- **FOL-3** *Detect*: *Peak* (default) or *RMS* over 10 ms. Both sides of a stereo signal count, the louder one leading *(proposed)*.
- **FOL-4** *Rise* and *fall*: 0 to 5 s; defaults 5 ms and 150 ms. They are the time to get 90 % of the way to a steady level *(proposed)*.
- **FOL-5** *Scale*: *Linear* (default), where 0 dBFS gives 1 and half the amplitude gives 0.5; or *Decibels*, where a range the user sets, default −48 to 0 dBFS, gives 0 to 1. Louder signals stay at 1 *(proposed)*.
- **FOL-6** *Delay*: 0 to 2 s, or synced from 1/64 note to 1 bar; default 0.
- **FOL-7** A Modulation Source made from audio is lined up with the audio it moves as long as that audio arrives there later than the source's does, which takes the place of the last sentence of [MOD-14](../m1/09-modulation.md). Where a Destination comes earlier, the modulation gets there as soon as it can, and the mapping shows how late it is *(proposed)*.
- **FOL-8** Where a follower closes a loop, by driving something ahead of its own tap point, it is one block late there ([MOD-15](../m1/09-modulation.md)).

## Step sequencer

- **SEQ-1** The step sequencer puts out one value after another from a list of *steps*, each from −100 % to +100 %, default 0. It is bipolar. It has 1 to 64 steps, default 8 *(proposed)*.
- **SEQ-2** *Rate*: the length of a step, synced from 1/64 note to 8 bars, dotted and triplet values included, default 1/16; or free from 0.01 to 40 steps a second *(proposed)*.
- **SEQ-3** Synced, its position comes from the transport, counted from the start of the song, so that it stays locked as an LFO does ([LFO-7](../m1/09-modulation.md)). Free, it starts with its trigger (MOD-21).
- **SEQ-4** *Direction*: *forward* (default), *backward*, *there and back* (the first and last step are played once each time round) or *random order* *(proposed)*.
- **SEQ-5** *Glide*: 0–100 %, default 0: the part of each step that is spent moving in a straight line from the value before *(proposed)*.
- **SEQ-6** *Randomness*: 0–100 %, default 0: how much of each step's value is, in place of its own, a random one drawn anew each time it is reached. Random values are the same each time the Project is played from the start ([LFO-2](../m1/09-modulation.md)).
- **SEQ-7** Steps are drawn with the mouse across the display, typed, or shifted left and right as a whole. One stroke is one undo step. Shortening the list keeps the steps cut off until the Project is closed *(proposed)*.

## Random

- **RND-1** The random Modulator puts out motion that never repeats. It is bipolar, and its *Character*, which milestone 4 calls its *Algorithm* and gives more of ([TOOL-71](../m4/11-cv-tools.md)), says how it moves:
  - *Drift* (default): slow and smooth. It goes on a curve, without a corner, from one random value to the next, one for each step of its Rate.
  - *Wander*: smooth, but each value lies near the one before, so it stays in one region for a while and then moves on.
  - *Turbulence*: Drift with smaller, faster motion on top: three more layers, each twice as fast and half as strong as the one before. The sum is scaled so that it stays within ±1.
  - *Hold*: a new random value at each step, held until the next.
- **RND-2** *Rate*: the length of a step, synced from 1/64 note to 8 bars, dotted and triplet values included, default 1/2 note; or free from 0.01 to 20 steps a second.
- **RND-3** *Glide*: 0–100 %, default 0, with Hold: the part of each step spent moving in a straight line from the value before, as in the step sequencer (SEQ-5). The other Characters are smooth already and don't use it.
- **RND-4** *Step Size*: 1–100 %, default 25 %, with Wander: the furthest a value may be from the one before, as a part of the whole range. A value that would pass an end is turned back from it, so that Wander does not stick there.
- **RND-5** Every random Modulator has a sequence of its own, and a copy has another than its original. The sequence belongs to the Project: it is the same each time the Project is played from the start, rendered or opened again, until it is reseeded (RND-8).
- **RND-6** Synced, Drift, Turbulence and Hold take their position from the transport, as an LFO does ([LFO-7](../m1/09-modulation.md)), so a place in the song always has the same value. Wander depends on what came before, so after a jump it goes on from the value it had. Free, it starts with its trigger (MOD-21).
- **RND-7** A change of Character, Glide or Step Size, or from a synced Rate to a free one, is heard without a click.
- **RND-8** *Reseed*: a button that gives the Modulator a new sequence, with its settings as they were. It is an edit: it is saved with the Project, and undo brings the old sequence back. It is heard without a click *(proposed)*.

## Per-voice modulation

One *voice* is one note played by an Instrument, from its start until its sound has ended.

- **VOX-1** An envelope, LFO, step sequencer or random Modulator on a MIDI Track, or on a Stack inside one, has a *per voice* switch, off by default, and on by default for an envelope added to a MIDI Track *(proposed)*. When it is on, every voice has its own copy, which starts with its note, whatever its trigger is; one that is synced stays with the transport *(proposed)*. A follower is never per voice.
- **VOX-2** Each note's own *velocity* (unipolar), *pitch* (bipolar: 0 at note 60, ±1 five octaves away) and a *random value* drawn when it starts (bipolar) are per-voice Sources of every MIDI Track *(proposed)*. A copy of what they move hears the notes of the MIDI Track it is on *(proposed)*.
- **VOX-3** Per-voice modulation reaches, voice by voice:
  - parameters that a CLAP plugin marks as able to be modulated per note, where the plugin is the Instrument that the track plays;
  - the pitch of a voice of the pitch and gate device ([CV-17](../m1/07-cv-and-sync.md)), by the note that voice plays; after the note has ended the pitch stays, and with it what the note's modulation last added *(proposed)*;
  - settings of another per-voice Modulator on the same track, and the strength of an Amount from one.
- **VOX-4** Every other Destination has one value for all notes. A per-voice Source that drives one is heard there through the most recent note, and the mapping is marked *mono* ([ADR 0010](../../adr/0010-modulation-offset-and-range.md)). When that note ends, the modulation follows it to the end of its release and then goes back to the most recent note still held, moving over in a few milliseconds. With no note it stays at its last value *(proposed)*. A new note is moved over to in the same few milliseconds where another is heard, and at once where none is *(proposed)*.
- **VOX-5** A mapping says before and after it is made whether it works per voice or mono.
- **VOX-6** A Destination may have per-voice and ordinary Offsets at once: each voice's value is the Base Value plus the ordinary Offsets plus its own, clamped ([MOD-1](../m1/09-modulation.md)). A per-voice Range mapping on a per-voice Destination is sent as the distance from the control's value *(proposed)*. A per-voice Source of another track counts there as it does in the one value for all notes (VOX-4) *(proposed)*.
- **VOX-7** A voice ends when the plugin says it has, if its format can say so; otherwise, when the last per-voice envelope started with it has finished its release, and at the latest 30 s after its note-off *(proposed)*. A plugin's format does not tell whether the plugin reports the ends of notes, so one is taken to from its first report on *(proposed)*.
- **VOX-8** A track has up to 64 voices at once, whatever the Instrument has. A further note takes over the voice that ended its note longest ago, or else the one held longest *(proposed)*.
- **VOX-9** Per-voice modulation reaches a plugin on the sample its note starts, with the note, so the first sound already has it, and then as [PLG-23](../m1/06-plugins.md) has it. A plugin plays one note at a time at a pitch and channel; where several voices have the same, the plugin's note has the modulation of the one that started last *(proposed)*.
- **VOX-10** Notes that clips, live input and other tracks send at the same pitch at the same time are separate voices, and each keeps its own modulation.

## Decided in review

1. **Following the most recent note after it ends** (VOX-4). *Decided:* as written: an envelope's release would otherwise be cut off at each note-off, which is the part one hears.
2. **Per-note modulation in VST3.** The format has a few per-note controls (such as volume, pan and tuning), which plugins may or may not offer, and no per-note form of ordinary parameters. *Decided:* leave them for milestone 5, with MPE, which needs the same work; until then VST3 parameters are mono.
3. **Synced envelope times.** *Decided:* not now; a synced step sequencer with glide, or an LFO, does that job.
4. **One more Modulator the user draws freely.** Not in the outline. *Decided:* wait for Clip Modulation in milestone 3, whose curve editor it would share.
5. **A random Modulator** (RND) beside the LFO's *random* waveform and the sequencer's *Randomness*. *Decided:* keep both, since Projects use them, and add this one for the smooth motion that neither has.
6. **Wander after a jump** (RND-6). *Decided:* it goes on from the value it had. A value fixed to each place in the song would need the whole walk from the start to be worked out at every jump, or a walk that breaks at fixed places.
7. **A random Modulator in each voice** (VOX-1). *Decided:* yes, each note with a sequence of its own.
8. **Another sequence** (RND-8). *Decided:* there is a way to reseed.
