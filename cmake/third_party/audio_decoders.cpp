// SPDX-License-Identifier: AGPL-3.0-or-later

// Compiles the implementations of the single-header decoders dr_flac and
// dr_mp3 (public domain / MIT-0) exactly once (ADR 0012). Built by the
// evenflow::third_party::audio_decoders target, without our warning flags.

#define DR_FLAC_IMPLEMENTATION
#include <dr_flac.h>

#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>
