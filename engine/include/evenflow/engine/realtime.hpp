// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Marks code that runs on the audio thread so that RealtimeSanitizer checks it
// (RT-1: the audio thread never allocates or frees memory, takes a lock, waits
// on another thread, performs I/O, or calls into code that might).
//
// EVENFLOW_REALTIME goes after the function's parameter list, after `noexcept`
// and any cv/ref qualifiers, and is repeated on the declaration and the
// definition:
//
//     void process(Buffer& buffer) noexcept EVENFLOW_REALTIME;
//
//     void Gain::process(Buffer& buffer) noexcept EVENFLOW_REALTIME { ... }
//
// A marked function must be `noexcept` (clang warns otherwise). In a build with
// `-fsanitize=realtime` (the `rtsan` preset) every call to a marked function
// runs in a real-time context, and the first allocation, lock, wait or I/O
// call inside it, however deeply nested, aborts the program with a report.
// With clang the marker also lets the compiler diagnose some violations
// statically.
//
// Where the compiler has no such attribute (GCC, MSVC, clang before 20) the
// macro expands to nothing and the function is an ordinary one.

#if defined(__has_cpp_attribute)
#if __has_cpp_attribute(clang::nonblocking)
#define EVENFLOW_REALTIME [[clang::nonblocking]]
#endif
#endif

#ifndef EVENFLOW_REALTIME
#define EVENFLOW_REALTIME
#endif
