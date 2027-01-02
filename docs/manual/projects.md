# Projects

Everything you make is kept in a Project. Evenflow has one Project open at a time.

| In the **File** menu | Keys | |
| --- | --- | --- |
| New | Ctrl+N | Starts an empty Project: one Audio Track, eight Scenes, 120 BPM; or a copy of your template |
| Open... | Ctrl+O | Opens a Project folder, by choosing the folder or the `project.json` in it |
| Open Recent | | The last ten Projects |
| Template | | **Save as Template** makes every new Project start as a copy of this one, with its tracks, devices and clips. **Forget the Template** goes back to an empty one |
| Save | Ctrl+S | Saves into the Project's folder; the first time, it asks for one |
| Save As... | Ctrl+Shift+S | Saves the Project into a new folder, and goes on working there |
| Collect Files Into Project | | Copies files that are used from elsewhere into the folder |
| Export... | | Writes the [Timeline](timeline.md#export) to audio files |
| Settings... | Ctrl+, | Opens the [settings](settings.md) |
| Quit | Ctrl+Q | Asks first if there are changes that are not saved |

## The Project folder

| In the folder | |
| --- | --- |
| `project.json` | The Project itself |
| `media/` | The audio files you imported |
| `state/` | The state of every plugin |
| `autosave/` | The recovery copy |

To back up a Project, or to give it to somebody, copy the whole folder. A crash or a power cut during a save leaves either the old Project or the new one, never half of one.

**Save As...** takes the audio files along, so the two folders do not depend on each other.

## Where audio files are kept

A file you import is copied into the Project, so moving or deleting the original does no harm. If you would rather keep big files where they are, choose *Reference in place* in the [general settings](settings.md#general). This concerns the files you import from then on.

A referenced file that moves is missing the next time you open the Project. Before you move a Project to another computer, choose **File > Collect Files Into Project**.

### A file is missing

The clip says "(offline)" and plays silence, but keeps all its settings. To give it its file again, either

- right-click the clip and choose **Link the missing file...**, or select the clip and click **Link file...** in the lower area. Every clip that uses the file is linked with it.
- click **Search a folder...** in the lower area. Evenflow looks through the folder and the folders in it for all the missing files. Where it finds one match it links it; where it finds several, you choose.

The [list of problems](troubleshooting.md) offers the same.

## Autosave and recovery

While there are changes that are not saved, Evenflow writes a recovery copy into the Project's `autosave` folder: once a minute, or as often as the [general settings](settings.md#general) say. It never touches the saved Project.

If Evenflow did not get to close the Project properly, it asks when you open that Project the next time:

| Button | |
| --- | --- |
| Restore | Opens the recovery copy. Save to keep it |
| Open saved | Opens the Project as you last saved it |
| Show both | Opens the saved Project, and shows the folder with the recovery copy |
| Cancel | Opens nothing |

A Project that you never saved has no folder and gets no recovery copy, so save a new Project early.

## Undo

Ctrl+Z takes back the last change, and Ctrl+Shift+Z or Ctrl+Y makes it again. There is no limit, and dragging a control counts as one step however long it took. The **Edit** menu names the step that each would take.

**Edit > History...** lists every step. Click one to go to it. The step that you last saved is marked.

What you look at and what plays are not steps: undo does not change the selection, stop the transport or launch a clip. The history is forgotten when you close the Project.

## Lock

Turn on **Lock**, at the right of the top bar or in **View**, when you play a set, so that a stray click or key changes nothing in it. Nothing can then be added, moved, deleted, renamed, copied, imported, grouped or mapped, no clip, note or zone changes, the inputs and outputs of the strips stay as they are, and **Undo** and **Redo** do nothing. The status bar says so whenever Lock holds something back.

Playing goes on as always: launching and stopping, tempo, volumes, pan, Sends, Mute, Solo and monitoring, every setting of a Device or a CV module, Macros, **Release**, **Clear sound** and **Stop all sound**. So do saving, selecting and finding.

Lock also holds back arming, **Record**, **Punch**, **Add notes**, the choice of takes and putting what was played into the Timeline. A track that you armed before still records into its empty Slots, since that changes nothing that is there, and it can be disarmed.

Lock is off each time Evenflow starts, and is not part of the Project.
