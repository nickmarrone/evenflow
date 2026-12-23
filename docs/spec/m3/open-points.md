# Open points of milestone 3

For the user to decide, the ones that decide most first. "Yes" to a question accepts its recommendation, which is what the files say now. What is only marked *(proposed)* in the files needs no answer; it can be changed once it can be used.

Decided already, on 2026-12-22, and not asked here: tracks are rows in the Timeline, behind a *Grid | Timeline* switch in both layouts, and automation is taken over by hand as a Range is.

### Q1

**When a track plays the Grid, does its automation rest too?** You launch a Grid clip on a track while the Timeline plays a fade-out of its volume.

- *Rest:* the track leaves the Timeline whole. Its controls go to their own values, and the lanes count again when it goes back. The clip is heard as you know it from the Grid.
- *Go on:* only the clips change, and the lanes play on. The song's shape stays, but a launched clip can fade away or be silent, and you have to take controls over to stop that.

Groups, Returns and Main always follow their lanes, since they play no clips.

**Recommendation:** rest ([AUT-9](04-automation.md)). A track is with one or the other, and what you launch sounds the same wherever the song is.

### Q2

**Does a Scene stop the Timeline on tracks where its Slot is empty?** Empty Slots have a stop mark unless you removed it.

- *Yes:* a launched Scene sounds the same whatever was playing. Launching a Scene in the middle of a song silences the tracks it has no clips for, until *Back to Timeline*.
- *No:* the Timeline plays on under the Scene. Good for adding to a song, but the stop mark would then mean two different things.

**Recommendation:** yes ([GRID-66](02-grid-and-timeline.md)). To let the song go on under a Scene, remove the stop marks of its empty Slots; that works already.

### Q3

**How is Clip Modulation connected?**

- *A Source of the track:* the track has a Source C1. You map it once, with a cable if you like, and each clip draws its own curve for it. Mappings stay in sight, and one curve can move several things. It takes a step more for a single use.
- *A curve per parameter in each clip:* you draw straight onto a parameter in a clip. Quicker for one clip, but the mappings are hidden in the clips, and each copy has its own.

**Recommendation:** a Source of the track ([CLM-1](05-clip-envelopes.md)). It fits tags, *Map* and Patch view as they are.

### Q4

**What happens when you type a tempo, or launch a Scene with one, while the Timeline has tempo changes?** Without tempo changes everything stays as it is today.

- *Take over:* your tempo holds until *Release*, as with any automated control. The song's tempo changes are safe. For that time the tempo you hear is not in the Project, which softens the rule from milestone 2 that the transport bar always shows the Project's tempo; the bar says so.
- *Change the song:* the tempo change that counts at that place is edited. Nothing is hidden, but a Scene launched on stage would rewrite the song.

**Recommendation:** take over ([TMP-11](06-tempo.md)). The time signature works the same way.

### Q5

**What does *Record* record in this milestone?** The roadmap puts audio and MIDI recording into milestone 4. The outline has recording a Grid performance in milestone 3, and the roadmap does not mention it.

- *Launches and controls:* clips, stops, nudges, tempo, and every control you move, as automation. One button gives you the whole performance. Costs one ticket more.
- *Launches only:* simpler; automation is drawn by hand until later.
- *Nothing until milestone 4.*

**Recommendation:** launches and controls ([REC-1](02-grid-and-timeline.md), [REC-4](02-grid-and-timeline.md)). Audio and MIDI inputs, arming and count-in stay in milestone 4.

### Q6

**May the document's schema version go to 2 with the first ticket that saves something of the Timeline?** You allowed no change before milestone 2 was finished.

- *Yes, 2:* today's Evenflow then refuses such a Project, with a clear message. Older Projects open as before, and saving over one asks first.
- *Stay at 1:* nothing would need converting, but an Evenflow from before would open the Project without its Timeline and automation and drop them on saving, without a word.

**Recommendation:** yes, once, for the whole milestone ([PRJ-46](08-project-and-performance.md)).

### Q7

**Does exporting with hardware in the path wait for milestone 4?** The outline has real-time export for that in milestone 3. But no audio comes back into Evenflow from a modular or a synthesizer before milestone 4 brings inputs and external instruments, so there would be nothing to write.

- *Wait:* until then the export window says which tracks play only hardware and will be missing.
- *Now:* means bringing hardware audio inputs forward from milestone 4.

**Recommendation:** wait ([EXP-15](07-export.md)).

### Q8

**"A clip as tempo leader": is a command enough?** The outline has a clip that leads the tempo; the roadmap does not mention it.

- *A command:* *Take the tempo from this clip* writes the clip's tempo into the Timeline once, where you can see and edit it.
- *A live leader:* the tempo follows the clip for as long as it is the leader, also in the Grid. More to build, and a third thing beside the Timeline and a MIDI clock that can set the tempo.
- *Neither.*

**Recommendation:** the command ([TMP-13](06-tempo.md)).

### Q9

**What value does a parameter have when its automation is deleted?** The outline left this open.

- *Its own:* the value the control had before it was automated. The same happens already when a Range mapping is removed.
- *The one heard now:* no jump, but the result depends on where the song is.
- *The default:* the same each time, but it can be far from anything you set.

**Recommendation:** its own ([AUT-19](04-automation.md)).

### Q10

**Where does Stop, pressed while stopped, go?** Today it goes to the start of the Project. On a long Timeline you will often want to hear the same place again.

- *First back to where you started playing, then to the start:* Space, Stop, Space repeats a passage. Going to the start takes one press more, or Home.
- *As today:* always to the start.

**Recommendation:** first to where you started ([TR-21](01-timeline.md)).

### Q11

**What do the modular and MIDI gear hear when the loop goes round?**

- *A jump:* the reset output sends a pulse, and MIDI gets Stop, the new position and Continue. Sequencers start their pattern with the loop. Some MIDI gear hesitates for a moment on each jump.
- *The clock just runs on:* no hesitation, but gear whose pattern is not as long as the loop drifts apart from it.

**Recommendation:** a jump, as for every other move of the position ([SYNC-14](01-timeline.md)).

### Q12

**May all audio of the Timeline be held in memory, as that of the Grid is?** Ten minutes of stereo take about 230 MB at 48 kHz, shared by all clips of a file. A song with 40 tracks of whole takes would need about 9 GB.

- *Yes, for now:* nothing waits for the disk. Playing long files from the disk comes with recording in milestone 4, which makes such files.
- *Play from the disk now:* long songs fit into memory, for about two tickets more and a new way for a dropout to happen.

**Recommendation:** yes, for now ([TLN-11](01-timeline.md)).

### Q13

**May these come in, though neither outline nor roadmap names them?** Each is small, and the Timeline is awkward without it:

- plugins are told position, tempo and bars; today they are told nothing, so their synced delays and arpeggiators run at a tempo of their own ([PLG-73](01-timeline.md));
- Main's volume can be modulated and automated, for a fade-out ([MIX-14](04-automation.md));
- time can be inserted into and removed from the whole song ([TED-16](03-editing.md)).

**Recommendation:** yes, all three.

### Q14

**Named places on the Timeline, to jump to: leave them out of this milestone?** Nothing names them so far.

- *Leave out:* use the ruler, the loop range and *Find*. They fit milestone 5, where pads could jump to them.
- *Put them in:* about one ticket more.

**Recommendation:** leave them out.
