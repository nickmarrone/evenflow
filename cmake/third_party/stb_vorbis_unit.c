/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* Compiles stb_vorbis (public domain / MIT) as one C translation unit
   (ADR 0012). Only decoding from memory is used. */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"
