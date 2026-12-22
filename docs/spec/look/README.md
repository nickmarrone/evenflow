# Evenflow's own look

The main window rebuilt to the drawings that the user approved on 2026-12-22. It comes after [milestone 2](../m2/README.md) and before milestone 3. It changes how the window looks and is worked, and adds Patch view, Lock, taking over a control by hand, and two layouts, Perform and Build. The sound stays as it is.

The [design](../../design/README.md) has the pictures and says where every control is. Where a picture and a rule here differ, the rule holds. Agreed with the user on 2026-12-22. Values marked *(proposed)* were accepted as starting points, and may still change once they can be used.

| File | Requirement ids |
|---|---|
| [The window](01-window.md) | UI-50 to UI-66 |
| [Grid and mixer](02-grid-and-mixer.md) | UI-70 to UI-77 |
| [The lower area](03-lower-area.md) | UI-80 to UI-86 |
| [Sources, Patch view and taking over](04-modulation.md) | UI-90 to UI-97, MOD-23 on |
| [Perform and Lock](05-perform-and-lock.md) | UI-100 to UI-111, PRJ-43 |
| [Acceptance](06-acceptance.md) | TEST-10 on, scenarios 24 on |

[coverage.md](coverage.md) says what checks each of them, or which ticket will build it.

## Decided in review

1. Lock holds back Undo and Redo too, since a stray key on stage would change the set (UI-110). It is off at every start (UI-111).
2. Taking over a control pauses its Range only; Offsets on it go on. *Release* glides back in about 50 ms, and Stop does not release (MOD-24, MOD-25).
3. *Clear* on a frozen Device in *Still sounding* also switches *Freeze* off, as one undo step (UI-105). *Clear sound* on a track leaves *Freeze* as it is ([SIG-6](../m2/02-routing.md)).
4. A plug let go where there is no jack removes the mapping; on another jack it takes the mapping there with its settings (UI-96).

## What it changes in the milestones before

- [UI-1](../m1/10-ui.md) and [UI-38](../m2/07-project-ui-and-performance.md), the plain window, are dropped: UI-50 and UI-66 take their place.
- [UI-2](../m1/10-ui.md): dropouts, CPU load and the state of the clock are in the status bar (UI-57).
- [UI-4 and UI-5](../m1/10-ui.md): the detail area and the modulation panel become the lower area (UI-80) and the left panel (UI-90).
- [UI-22](../m1/10-ui.md): the status area becomes the status bar and the list of problems (UI-58).
- [UI-31](../m2/07-project-ui-and-performance.md): the buttons that hide the rows of the strips are beside the rows (UI-75).
- [MOD-5](../m1/09-modulation.md): a control that a Range drives can be taken over by hand (MOD-24).

Everything else holds. Until a part is built, the window has the old one.
