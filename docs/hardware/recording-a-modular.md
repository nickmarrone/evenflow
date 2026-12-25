# An evening with the modular

The hardware check of milestone 4 ([#514](https://github.com/nickmarrone/evenflow/issues/514)): recording, tuning and playing a eurorack system, on the UltraLite mk3. A person runs it before milestone 4 closes, and writes down [below](#results) how it went. It takes an evening, and most of that is playing.

The tests measure the same through a loopback: scenarios [44 to 59 and 61 to 63](../spec/m4/10-acceptance.md#scenarios). What is left to find here is what only gear shows, and how it feels.

## You need

- The interface set up as in [ultralite-mk3.md](ultralite-mk3.md), with a pitch that is calibrated, a gate and a clock.
- An oscillator with an envelope and a VCA, whose sound goes into an input of the interface.
- A cable from an output of the interface to an input, for measuring.
- An effect with an input and an output: a filter, a delay, a pedal.
- A 13-inch laptop for the last check, if you play with one.

## Check

| | Do this | It passes if |
| --- | --- | --- |
| 1 | Join an output to an input with the cable, and **Measure round trip...** in the audio settings | It gives the same number three times. Write it down with the buffer size |
| 2 | Leave the cable in. Record the metronome's output for four bars, and look at the clip close up | Each click is within 2 samples of its beat |
| 3 | Add a pitch and gate device for the oscillator, and tune it with **Tune...** | Over the octaves that the output reaches, each note is within 3 cents of a tuner of your own |
| 4 | In the audio settings make an Outboard of the modular's outputs and inputs, set the monitor of the track it comes in on to **On**, and play it with a drum loop | The voice and the drums are together, and a keyboard on another track feels no later than without it |
| 5 | Arm the modular's track, loop four bars, and record five times round while you turn knobs | There are five takes. Choose parts of them with **Use**: no join clicks |
| 6 | Pull out the cable of a **Hardware Effect** with your filter or pedal in it, and put it back while all plays | The rest plays on, and it is there again |
| 7 | Export with **In real time** on | The file has the modular, in time with the drums |
| 8 | On the laptop, with **Perform** and **Lock** on, record the modular into empty Slots while other clips play | Each loop goes round without a gap, and you find what you need without looking for it |
| 9 | Pull the interface's plug during a recording | The clip is there up to then |
| 10 | Play and record for the rest of the evening | You would use it |

For the monitor's latency, note how it felt to play through an effect at the buffer size you use, and at which size it began to bother you.

## Results

Copy this section for each run, newest first. Commit it with the version that was tested.

### Not run yet

| | |
| --- | --- |
| Date, and who ran it | |
| Commit | |
| Interface, buffer size and modules | |
| Round trip | |
| Passed | |
| How the monitor felt | |
| What was wrong | |
