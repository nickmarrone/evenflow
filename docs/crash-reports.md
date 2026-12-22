# Reading a crash report

When Evenflow crashes on Linux it writes a report (UI-39) to `~/.config/Evenflow/reports`, and the next start offers to save it as a file. This page says how to read one, and what the other platforms need.

## The stacks

First the thread that crashed, then the others. The first line, `at`, is where the thread was; each `by` is the call that led there:

```
Thread 4711, evenflow
  at Evenflow+0x1c2f30  evenflow::app::GridModel::launch(...)
  by Evenflow+0x1b0a17  ...
```

- **`Evenflow+0x1c2f30`** is the address in that program or library file.
- **The function** is there when the file still has its names. For Evenflow itself it is there if the report was opened by the build that crashed: the `Build id` line decides that.
- **`no answer`** is a thread that blocked signals or was stuck in the system.

## From an address to a line

A Release build has line tables (`-g1`), so any address becomes a file and a line:

```sh
addr2line -Cfipe build/release/app/evenflow_app_artefacts/Release/Evenflow 0x1c2f30
```

For a `by` line take one off the address: it is the place the call returns to.

It has to be the same build. `readelf -n <program>` shows its build id, to compare with the report's. Without that program, check out the commit in the report's `Version` line and build the `release` preset with the same compiler and in a folder of the same name; a `+` after the commit means files had been changed, and then the lines may be off.

## How it is written

`app/crash/` holds the handler. In the crashed app it only writes to one file with `write(2)`, from memory set aside at the start. The first thread keeps the text about the app's state ready, once a second and after each undo step; the audio thread does nothing for it (RT-1). The other threads are asked for their stacks one after the other by a signal, for at most 200 ms each, and an alarm ends the app after ten seconds if anything hangs. Then the app ends by the signal it crashed with. Addresses become names only at the next start.

A build with a sanitizer leaves the signals to the sanitizer, which has a report of its own.

A line that begins with `~` in the file on disk can name a folder, a file or a track. The window leaves those out unless asked.

Not covered: a crash in a Sandbox, which the app survives and lists as a problem, and the app being killed from outside, such as for want of memory.

## The other platforms

There is no app for Windows and macOS yet. The report's text and the folder of reports (`crash_report.hpp`) work there already. The handler needs:

- **Windows:** `SetUnhandledExceptionFilter`, and `MiniDumpWriteDump` called from a second process, since it is not safe in the crashed one; the build's `.pdb` file kept for the names.
- **macOS:** the same signals and `backtrace()`, but `thread_get_state` for the other threads, and the loaded images from `dyld` in place of `/proc`; the build's `.dSYM` kept for the names.
