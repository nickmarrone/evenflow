# Testing the window

The tests in `tests/ui/` start the Evenflow app itself, click and type into its window as its user does, and read what it shows. [The list of controls](../tests/ui/controls.md) says which test works each view, menu item, button, dialog and shortcut.

They run with the other tests, on Linux, and need no screen:

```sh
ctest --preset debug -L ui                # all of them, about five minutes
ctest --preset debug -R "The Grid scrolls"
```

## What they need

| Tool | Debian and Ubuntu package | For |
| --- | --- | --- |
| Xvfb | `xvfb` | every test; `EVENFLOW_XVFB` can name one that is not on the `PATH` |
| libXtst | `libxtst6` | every test: it moves the mouse and presses the keys |
| `pipewire` and `pw-jack` | `pipewire`, `pipewire-jack` | the tests with sound |

A test skips, and says why, where something it needs is missing.

Your own desktop, settings, plugins and sound are left alone. Each run has an X server, a home and a temporary folder of its own, only the test plugins, and either no sound device or a private PipeWire with a dummy driver.

## When one fails

It prints its last steps, and leaves a folder in `build/<preset>/ui-failures/<test>/`, one for each of the last five runs that failed, as things were when the first check failed (or, if nothing had the keys, when that was seen):

- `steps.txt`: every step, when it began, how long it took, and what a wait saw last.
- `screen.png`: the screen.
- `parts.txt`: what was on the windows, by role, name, value, place and state.
- `app.log`, and `app-2.log` after a restart: what the app wrote. Its crash reports are beside it.
- `sound-server.log`, `plugins.log`, `beside.log`: of the sound server, the test plugins and a program beside the app, where there are any.

A test that is lost before the window shows leaves the same. `lacks.txt` says what could not be kept. `tests/ui/evidence.hpp` is what keeps it. With `EVENFLOW_UI_STEPS` in the environment a test that passes prints its steps too: that shows what takes long.

In CI the folders are kept as the artifact `ui-failures-<preset>` of the job that failed.

## How it works

With `EVENFLOW_WINDOW_PROBE` set to a path, the app listens there on a socket and answers with what its windows show (`app/src/window_probe.hpp`): each component's role, name, value and place as a screen reader would hear them, and the parts that views paint themselves, such as Slots, notes and markers (`app/src/painted_parts.hpp`). The probe only tells. All that a test does goes through the X server, so a control that is covered, out of sight or disabled cannot be worked by mistake. Windows and macOS have no probe.

`AppWindow` (`tests/ui/app_window.hpp`) is the harness:

```cpp
TEST_CASE("Mute works from the strip", "[ui][MIX-3]")
{
    AppWindow app;
    app.click({"Mixer", "Audio 1 mute"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is on", is_on);
    app.pick_from_menu({"Edit", "Undo Mute Track"});
    app.wait_until({"Mixer", "Audio 1 mute"}, "is off", is_off);
}
```

- A path names a part from the outside in, and must fit one part only. A name can start with a role (`button:Play`), and a role alone (`slot:`) fits any name.
- Every step waits until its part is there, and ends when the app has dealt with it: with the input, the messages it set off and what the window does by itself after that. The next look waits until each view has looked anew. So what a step changes in the window shows at once: `app.click(mute); CHECK(app.part(mute).on);`.
- A test of the Timeline takes a `SongStage` (`tests/ui/song.hpp`): the app with a Song open in it, changed as the test wants. It knows where the bars are, as the ruler tells it: `app.click_at(ruler, song.at(ruler, 9, 20))`, `app.drag(loop, song.bars(4), 0)`. Do not write down how wide a bar is.
- What other threads do (the sound, a file that loads, a plugin) is not waited for: wait for what it should lead to (`wait_value`, `wait_until`). Never sleep.
- A step that the app does not get done with fails there, and says what the app still waited for.
- If you write a view that looks anew less than 30 times a second, say so with `set_refresh_ms`, and if it does something once a little later, with a `OneOff` (`app/src/one_off.hpp`).
- `AppWindow app({.sound = true, .test_plugins = true})` starts the app with a sound server and the test plugins. `steps.hpp` and `material.hpp` have steps and files that tests share.
- `tab_to(path)` presses Tab until a control has the keys, and fails if it never gets there. `press("f6")` goes from area to area.
- Every test also fails if the window showed a control that Tab does not reach, or one without a name for screen readers.
- Every test also fails if nothing in the focused window had the keys after a step, once something had them; if the app used memory after freeing it, which its allocator fills so that this shows; and if the app had crashed after the last step.
- Tests with sound are tagged `[sound]`: CTest counts each as two, so that fewer run at a time. Only a test that judges how long something takes is tagged `[serial]`, and runs alone. Any other must pass on a busy machine.

## Adding a control

1. Give it a name a screen reader can say: its text, or `setTitle()`. A part a view paints itself goes into the view's `painted_parts()`.
2. Write the test that works it.
3. Add it to the table of its source file in `tests/ui/controls.md`. The test "Every control of the window has a test" fails until it is there. It finds names in the source, so add gestures such as a drag by hand. "Every control is named by a test that the list says works it" fails while the named test does not say the name. Names of one control go together: `Name` (`Another name`), or a shortcut after its command.

## Working the app from a script

To see what a view does before writing its test, or to take its picture, put one step on each line of a file:

```
drop Grid > slot:Audio 1, 1
set Transport > slider:Tempo = 90
menu Edit > History...
parts window:History
picture history.png
```

```sh
EVENFLOW_UI_SCRIPT=steps.txt build/debug/tests/evenflow_tests "[.explore]"
```

| Step | Does |
| --- | --- |
| `parts [path]` | prints what is on the windows, or in the part |
| `titles` | prints the windows, the lowest first |
| `picture file.png`, `picture file.png of path` | saves the screen; with a part, also prints where on it the part is |
| `click`, `right-click`, `double-click`, `ctrl-click`, `shift-click`, `hover path` | |
| `at path by x,y`, `double-at path by x,y` | clicks, or double-clicks, that far from the part's top left corner |
| `drag path to path`, `move path by dx,dy` | drags to another part, or by so much; `drag path to path = file.png` takes a picture before it lets go |
| `scroll path by notches` | turns the wheel; above zero is up |
| `press keys`, `type text` | such as `press ctrl+shift+s` |
| `set path = text`, `enter path = text` | types into a slider, or into a field |
| `choose path = item` | picks from a box |
| `menu menu > item`, `pick item > item` | picks from the menu bar, or from the menu that is open |
| `drop path`, `drop path = file` | drops a file on the part: without one named, a tone, or notes if its path has "MIDI" in it |
| `answer title = file` | answers the file chooser with that title; the file is in the app's home |
| `close title`, `resize title to width,height` | closes a window, or sets its size |
| `wait path`, `wait path = value` | waits until the part is there, or shows that value |
| `pause ms` | |

These variables change what the app starts with: `EVENFLOW_UI_SOUND=1` (a sound server), `EVENFLOW_UI_PLUGINS=1` (the test plugins), `EVENFLOW_UI_CV=1` (outputs marked as CV), `EVENFLOW_UI_SONG=1` (a Project `Song` with clips on the Timeline, to open), `EVENFLOW_UI_EDITOR=yes` (the test plugins have windows) and `EVENFLOW_UI_SCALE=2` (a dense display).
