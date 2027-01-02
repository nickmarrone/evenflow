# Listening to the Classic Filter

The listening check of the [Classic Filter](../spec/m5/12-classic-filter.md) (TEST-32). A person goes through it once, and writes down [below](#results) how it went. The tests hold each character against its circuit for quiet sounds, and measure tuning, loudness and aliasing. What they cannot say is whether it sounds as it should when it is driven.

## You need

- Good headphones or speakers, at a level that stays the same.
- Four clips: a saw bass, a drum loop, a chord that is held, and white noise.
- Recordings of the originals where there are free ones, for the same kind of sound. Leave out the comparison where there are none, and say so.

## Check

Play each character with the four clips, with *Mix* at 100 % and *Quality* at 4x.

| | Do this | It passes if |
| --- | --- | --- |
| 1 | Turn **Frequency** slowly down and up over the bass, with **Resonance** at 0, 50 and 85 % | It moves evenly, with no steps or crackle |
| 2 | The same over the noise with **Resonance** at 100 % | Those that sing do so in tune, and do not hurt at the top |
| 3 | Turn **Drive** from 0 to 36 dB over the drums and the chord | It gets dirtier step by step, and high notes do not whistle |
| 4 | Switch through the characters while the chord is held | No click, and none is much louder than the others |
| 5 | Move **Frequency** with a fast LFO | It stays a filter: nothing blows up or sticks |
| 6 | Go through [what to listen for](#what-to-listen-for) | You would know each one without reading its name |

## What to listen for

| Character | Listen for |
| --- | --- |
| Ladder | Round and fat. The bass thins out as the resonance rises, and **Bass Compensation** brings it back without mud |
| Twin | With both resonances up and some drive, it screams, and the sound itself stays clear |
| Sweep | **Shape** goes through the notch without a jump. At 100 % resonance it rings and never whistles |
| Smooth Ladder | As *Ladder*, cleaner, and the bass stays |
| Four Stage | Smooth. With a loud bass the frequency gives way a little |
| Low Pass Gate | With a gate of 10 ms on **Open** it is plucked wood, not a click. The highs go before the level does |
| Diode Ladder | With **Peak** both ways: it squelches on a bass line with slides and accents, and is rubbery where *Ladder* is round |
| Howl | The resonance barks at loud notes and locks on to what plays. No published model was found, so trust your ears here |
| Raw | Loud highs turn dull and rough, and the resonance is hard. No published model was found here either |
| Grit | Dirty already at low levels, and never clean |

## Results

Copy this section for each run, newest first. Commit it with the version that was tested.

### (date), version

| Check | Result | What you heard |
| --- | --- | --- |
| 1 to 6 | | |

Values to change, by character:
