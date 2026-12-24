// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

namespace evenflow::engine {

// Brings the program's own code and constants into memory, which the system otherwise reads
// from the disk when they are first used. The first Play uses much for the first time, and the
// audio thread would wait for the disk then (RT-1). Reads the disk itself, so never call it on
// the audio thread. Does nothing on systems other than Linux, and after the first call.
void bring_in_program() noexcept;

} // namespace evenflow::engine
