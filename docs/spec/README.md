# Evenflow behaviour spec

What Evenflow does, written in our own words. Code is written from this spec, not from any other product's documentation (see [ADR 0002](../adr/0002-cleanroom-from-own-spec.md)). Capitalised terms such as Slot or Base Value are defined in [GLOSSARY.md](../../GLOSSARY.md).

## Contents

- [Roadmap](roadmap.md): the milestones and what each delivers.
- [Milestone 1](m1/README.md): the first milestone, in full detail.
- [Milestone 2](m2/README.md): mixing and devices, in full detail.
- [The new look](look/README.md): the window rebuilt, with Perform, Build and Patch view, in full detail.
- [Milestone 3](m3/README.md): the Timeline, automation and export, in full detail.
- [Milestone 4](m4/README.md): recording from outside, in full detail.
- [Milestone 5](m5/README.md): controllers, notes, effects, freezing and the browser: a draft, not agreed yet.
- [Outline](outline.md): everything after milestone 1, one level of detail lower.

## Conventions

- **Requirement ids.** Each testable rule has an id such as `GRID-4`. Ids are never reused or renumbered; a dropped rule is struck through and kept. Tests name the ids they cover.
- **Must, should, may.** *Must* is required for the milestone to be done. *Should* is expected unless there is a recorded reason not to. *May* is optional.
- **Defaults.** Where a value has a default, the spec gives it. Defaults marked *(proposed)* were chosen while writing the spec and await review.
- **Open points** are listed at the end of each file, each with a recommendation, and are settled before the code that depends on them.
- **No reference names.** The spec never uses another product's names for features, devices, views or file formats, and never copies its text.
