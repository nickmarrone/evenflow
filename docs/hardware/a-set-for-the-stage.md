# A set for the stage

The hardware and listening check of milestone 5 ([#612](https://github.com/nickmarrone/evenflow/issues/612)): a set played with a controller, with the modular beside it. A person runs it before milestone 5 closes, and writes down [below](#results) how it went.

The tests go through the same with a controller made of messages and a modular made of numbers: scenarios [64 to 79](../spec/m5/11-acceptance.md#scenarios). What is left to find here is what only hands and ears notice.

## You need

- A controller with knobs, faders and pads. If it has a mode in which its controls send plain MIDI to any program, use that one.
- Headphones on an output of their own, which you choose as the **Cue output** in the audio settings.
- The modular, set up as in [ultralite-mk3.md](ultralite-mk3.md), with a pitch and a gate.
- For check 8 an MPE controller, if you can borrow one. Without one leave it out and say so.
- For check 9 another program that shares its tempo over the network, on this computer or another one.
- A Project with two songs in it, and a 13-inch laptop if you play with one.

## Check

| | Do this | It passes if |
| --- | --- | --- |
| 1 | Switch **Remote** on for the controller's ports, choose **Map Controllers**, click a filter's frequency and turn a knob. Map the crossfader and a Send the same way | Each is mapped at once, and nothing on the screen made you wonder what to do next |
| 2 | Turn the knob to one end, move the filter with the mouse, and turn the knob back | The filter waits for the knob and then follows, without a jump |
| 3 | Map a block of pads to a block of Slots, and play clips from them, softly and hard | Each starts when you expect it, soft hits are softer, and the pads show what waits and what plays |
| 4 | Pull the controller's cable while clips play, and put it back | The music goes on, and everything that was mapped works again |
| 5 | While one song plays, cue a track of the next one, and bring it in with the crossfader | You hear it on the headphones alone until the fader moves, and in time |
| 6 | Put each of the seven effects on something you know well, and go through [what to listen for](#what-to-listen-for) | You would use each of them |
| 7 | Give a stiff drum pattern a groove of yours, and a chord an arpeggiator. Change both while they play | It feels as you wanted it to, and no note hangs |
| 8 | Play an MPE controller into a plugin, and into four voices of the modular | Each finger bends its own note, in both |
| 9 | Switch **Tempo sync** on here and in the other program, and change the tempo in each | They stay together for ten minutes, by ear |
| 10 | Play the whole set on the laptop, with **Perform** and **Lock** on, clips from the pads, filters on the knobs and the modular beside it | You would use it |

## What to listen for

| Effect | Play | Listen for |
| --- | --- | --- |
| Limiter | A whole mix, 6 dB into it | It is louder and not smaller; the bass does not make the rest pump |
| Gate | A snare with the hi-hat in its microphone | The hi-hat is gone, and the start of the snare is not |
| Saturator | A bass, from a little drive to a lot, through all curves | It gets warmer before it gets dirty; the curves are worth choosing between |
| Distortion | A drum loop and a guitar | High notes do not whistle; each **Speaker** sounds like a box and not like a filter |
| Chorus | A pad in stereo, then in mono | It is wide, and nothing important is gone in mono |
| Phaser | A chord that is held, slowly | The notches move evenly, with no steps |
| Flanger | Drums, with **Through Zero** on | It goes through the middle as tape does |

## Results

Copy this section for each run, newest first. Commit it with the version that was tested.

### Not run yet

| | |
| --- | --- |
| Date, and who ran it | |
| Commit | |
| Controller, interface and modules | |
| Passed | |
| Left out | |
| What was wrong | |
