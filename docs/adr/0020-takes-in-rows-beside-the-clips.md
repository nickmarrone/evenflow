# Takes lie in rows beside a track's clips, which stay ordinary clips

*Proposed on 2026-12-23 with the spec of [milestone 4](../spec/m4/README.md), and not agreed yet ([Q1](../spec/m4/open-points.md#q1)).*

A track can be recorded several times at one place, and the user puts the best parts together. A track gets rows of takes, each take a clip at the time where it was played. The track plays its own clips and never the takes. Choosing a part copies it onto the track at the same time, sharing the file.

So there is one kind of thing that plays. Splitting, fades, automation, export and what gives way to what work on a chosen part without knowing where it came from. The audio thread knows nothing of takes, but for listening to one.

What it costs: a track's clip does not know its take. Which part of a take is in use is worked out by comparing file and time, and a clip that is moved no longer has its takes behind it. Changing this later would mean changing what saved Projects say.

## Rejected

- **Takes inside a clip,** which has a list of them and a choice for each stretch of time. They would move with the clip. But takes start and end at different places, a clip that is split would need its takes split, and every edit of a clip would have to say what it does to them.
- **Each take a track of its own.** Needs nothing new, but every take has a chain and a strip, and choosing means muting and cutting on many tracks.
- **A list of undo steps to go back to.** Two takes could never be joined.
