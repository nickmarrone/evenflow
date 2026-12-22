# Evenflow's own look

The main window rebuilt to the drawings that the user approved on 2026-12-22. It comes after [milestone 2](../m2/README.md) and before milestone 3. It changes how the window looks and is worked, and adds Patch view, Lock, taking over a control by hand, and two layouts, Perform and Build. The sound stays as it is.

The [design](../../design/README.md) has the pictures and says where every control is. Where a picture and a rule here differ, the rule holds. This is not agreed yet: what the user has not decided is marked *(proposed)*.

| File | Requirement ids |
|---|---|
| [The window](01-window.md) | UI-50 to UI-66 |
| [Grid and mixer](02-grid-and-mixer.md) | UI-70 to UI-77 |
| [The lower area](03-lower-area.md) | UI-80 to UI-86 |
| [Sources, Patch view and taking over](04-modulation.md) | UI-90 to UI-97, MOD-23 on |
| [Perform and Lock](05-perform-and-lock.md) | UI-100 to UI-111, PRJ-43 |
| [Acceptance](06-acceptance.md) | TEST-10 on, scenarios 24 on |

[coverage.md](coverage.md) says what checks each of them, or which ticket will build it.

## What it changes in the milestones before

- [UI-1](../m1/10-ui.md) and [UI-38](../m2/07-project-ui-and-performance.md), the plain window, are dropped: UI-50 and UI-66 take their place.
- [UI-2](../m1/10-ui.md): dropouts, CPU load and the state of the clock are in the status bar (UI-57).
- [UI-4 and UI-5](../m1/10-ui.md): the detail area and the modulation panel become the lower area (UI-80) and the left panel (UI-90).
- [UI-22](../m1/10-ui.md): the status area becomes the status bar and the list of problems (UI-58).
- [UI-31](../m2/07-project-ui-and-performance.md): the buttons that hide the rows of the strips are beside the rows (UI-75).
- [MOD-5](../m1/09-modulation.md): a control that a Range drives can be taken over by hand (MOD-24).

Everything else holds. Until a part is built, the window has the old one.
