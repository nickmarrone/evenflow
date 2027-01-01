// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>

namespace evenflow::engine {

// What went wrong, as far as the user is concerned (UI-22).
enum class ProblemKind : std::uint32_t {
    test,           // posted on request, to check the path to the status bar
    missing_media,  // a clip's file cannot be found or used (AUD-50): subject is the id of a
                    // clip that names it, detail the MediaFault::Kind; the UI finds it
    missing_hardware, // a port or an input of a Hardware Device is not there (HWD-11): subject
                      // is the Device; the UI finds it
    missing_plugin, // a plugin is not installed
    sandbox_crash,  // a Sandbox died
    sandbox_late,   // a Sandbox missed a block's deadline: its plugins played silence
    lost_sync,      // an external clock or sync source went away
    cv_clipping,    // a CV output is driven past its range
    audio_device,   // no audio device or server could be opened (IO-1, IO-5)
    autosave,       // a recovery copy could not be written (PRJ-20)
    project_file,   // a Project could not be saved or opened (PRJ-10)
    plugin_scan,    // the scan for plugins found trouble (PLG-1, PLG-2); the UI finds it
    plugin_state,   // a plugin's state: its file could not be read or was refused when it
                    // loaded, so it is at its defaults (detail 0), or a save could not get
                    // its state, so its file is as it was (detail 1) (PRJ-13); the UI finds it
    preferences,    // the user's preferences could not be read or saved; the UI finds it
    broken_device,  // a device put out a signal that is not finite: it is silent until it
                    // puts out a good one again (SIG-5)
    broken_loop,    // a loop of Sends grew past all bounds, and began anew from silence:
                    // subject is the Return whose Send closes it, detail the one that Send
                    // goes back to (SIG-5)
    dropouts,       // blocks were late, so the sound was interrupted; the UI finds it
    slow_disk,      // a clip was silent for a while, as its sound did not come from the disk in
                    // time (DSK-5): subject is its track
    recording,      // a recording ended by itself (REC-37); the UI finds it
    recording_disk, // it is full, or nearly, or does not keep up (REC-30, REC-31); the UI finds it
    recording_found, // a crash left recordings that the document does not name (PRJ-50); the UI
                     // finds it
    unexpressed,     // what plays a track's notes takes no expression of them (MPE-5); the same
    untuned,         // what plays a track's notes takes no tunings (SCL-6); the UI finds it
};

// One problem that needs the user. Fixed size and plain bytes, so the audio
// thread can post one without allocating or formatting text (RT-1): the UI
// turns kind, subject and detail into words.
struct Problem {
    ProblemKind kind = ProblemKind::test;
    // Which thing it concerns (a track, clip, plugin or port), as its numeric
    // id; 0 when the problem is not about one thing.
    std::uint32_t subject = 0;
    // Kind-specific extra number, such as an error code.
    std::int64_t detail = 0;
};

} // namespace evenflow::engine
