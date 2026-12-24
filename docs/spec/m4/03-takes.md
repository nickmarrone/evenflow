# Takes

A *take* is one recording of a place on a track, kept beside the others. Takes are for choosing: the best of five passes, or a line from each.

## Where they are

- **TAKE-1** An Audio Track or MIDI Track may have *take rows* under its row in the Timeline. A take lies there at the place in time where it was played. Each recording on the Timeline is a take, and so is what gives way to one, clips that were never recorded included ([Q1](open-points.md#q1)).
- **TAKE-2** The track plays its own clips and nothing else; take rows are silent. What is on the track is made of ordinary clips, so every edit of [milestone 3](../m3/03-editing.md) works on it and changes no take.
- **TAKE-3** While a loop range goes round, each pass is a take ([REC-22](02-recording.md)). The last pass that is complete is put on the track. One that was broken off is a take only. A pass in which a MIDI Track got no notes makes none.
- **TAKE-4** The newest take is in the uppermost row. Takes that do not overlap share a row where the older rows stay in order. There is no limit to their number, and audio takes share the file of their recording.

## Choosing

- **TAKE-5** *Use* puts a take, or the part of it in a time selection, on the track at its own time, where it replaces what is there ([TED-4](../m3/03-editing.md)). Dragging over a take with *Use* chosen as the tool does it in one movement. It is one undo step and is heard while playing.
- **TAKE-6** Where two parts of audio meet after *Use*, they get a crossfade of 10 ms, *Equal power*, or one as long as both have sound ([TED-13](../m3/03-editing.md)). It can be changed like any other. Notes are cut where the parts meet ([TLN-7](../m3/01-timeline.md)) *(proposed)*.
- **TAKE-7** *Next take* and *Previous take* change the selected clip, or the time selected, to the take above or below at that place, with the same edges. So takes can be compared with two keys while a loop goes round.
- **TAKE-8** *Listen* on a take row plays it in place of the track's clips, through the track's chain. It is on for one row of a track at a time, is not saved and not an undo step, and is not in an export.
- **TAKE-9** Each take shows which part of it the track uses. That is worked out from what the track plays, so it is right after any edit too: a part is in use where a clip of the track plays the same file or notes at the same time.

## Living with them

- **TAKE-10** A take can be named, coloured, copied to a track or a Slot, and deleted. *Delete unused takes* deletes those of which the track uses nothing, on the selected tracks. Notes and sound of a take are edited once they are on the track.
- **TAKE-11** Inserting and removing time ([TED-16](../m3/03-editing.md)) moves takes with everything else. Moving a clip of the track does not move takes *(proposed)*. A track that is copied has copies of its takes, and one that is deleted takes them along.
- **TAKE-12** Slots have no takes: each recording there is a clip in a Slot of its own ([GRID-77](02-recording.md)). A take row takes no launches and no automation.
