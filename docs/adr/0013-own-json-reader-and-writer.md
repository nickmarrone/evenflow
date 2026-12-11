# The Project document is read and written by our own small JSON code

`project.json` (ADR 0008) must come out byte for byte the same for an unchanged Project, with keys in a fixed order and each note, Anchor or automation point on one line, so diffs stay small (PRJ-3). Its numbers must read back exactly: 64-bit ids, and doubles such as a fader at -3.0000000000000004 dB. It must be written the same on Linux, Windows and macOS, in any locale.

We write it with about 500 lines of our own in the engine (`engine/src/json.*`): a value whose objects keep their keys in insertion order, whose numbers keep their text, and whose arrays and objects are marked as one line or one item per line; a writer that prints exactly that layout; and a strict RFC 8259 reader (UTF-8 checked, duplicate keys refused, nesting limited). Doubles are written with `std::to_chars` in the shortest form that reads back exactly, and read with `std::from_chars` (or the classic locale where the standard library lacks it). The document code converts each value itself, so the format is defined in one place, `project_file.cpp`.

## Rejected

- **nlohmann/json** (MIT). Easy to use, but its `dump()` has one indentation rule for everything: it cannot put a Scene or a note on one line inside an indented document, so we would write our own printer over its tree anyway. Its default object type sorts keys alphabetically (`ordered_json` keeps insertion order). A large header that every including file pays to compile.
- **RapidJSON** (MIT). Fast, with a SAX writer we could drive line by line, but its pretty writer has the same one-rule layout, its last release is from 2016 with fixes only on its default branch, and its double formatting is its own (Grisu) rather than the standard library's.
- **yyjson** (MIT). Fast C, keeps key order, but writes either minified or fully pretty-printed, with no per-value layout.
- **simdjson** (Apache-2.0). Parsing only.

A document of a few thousand lines is parsed in well under a millisecond by simple code, so speed does not favour a library; owning the layout does favour our own. If the document ever needs more than our reader does, a library can replace the reader alone behind `json::parse`.
