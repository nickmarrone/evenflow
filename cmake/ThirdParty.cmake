# Third-party dependencies: git submodules under third_party/, each pinned to
# an exact release commit (see THIRD_PARTY_NOTICES.md). Built without our
# warnings and included as system headers, so they never trip -Werror.
#
# Targets defined here:
#   juce::juce_core, ...            JUCE modules (app only, ADR 0004)
#   evenflow::third_party::clap      CLAP headers (header-only)
#   evenflow::third_party::vst3      VST3 SDK: base library plus the parts of
#                                    public.sdk that plugin hosting needs
#   evenflow::third_party::rubberband  Rubber Band, single compilation unit
#
# The engine does not link any of these yet. JUCE must never reach it.

set(EVENFLOW_THIRD_PARTY_DIR "${PROJECT_SOURCE_DIR}/third_party")

# ---- JUCE (AGPLv3) --------------------------------------------------------
# Only the module targets are built, and only when something links them.
add_subdirectory("${EVENFLOW_THIRD_PARTY_DIR}/JUCE" JUCE SYSTEM EXCLUDE_FROM_ALL)

# ---- CLAP (MIT) -----------------------------------------------------------
add_library(evenflow_third_party_clap INTERFACE)
add_library(evenflow::third_party::clap ALIAS evenflow_third_party_clap)
target_include_directories(evenflow_third_party_clap SYSTEM INTERFACE
    "${EVENFLOW_THIRD_PARTY_DIR}/clap/include")

# ---- VST3 SDK (MIT) -------------------------------------------------------
# Three component submodules share one root, so `#include <base/...>`,
# `<pluginterfaces/...>` and `<public.sdk/...>` all resolve against it.
set(vst3_root "${EVENFLOW_THIRD_PARTY_DIR}/vst3sdk")
add_library(evenflow_third_party_vst3 STATIC
    "${vst3_root}/base/source/baseiids.cpp"
    "${vst3_root}/base/source/fbuffer.cpp"
    "${vst3_root}/base/source/fdebug.cpp"
    "${vst3_root}/base/source/fobject.cpp"
    "${vst3_root}/base/source/fstreamer.cpp"
    "${vst3_root}/base/source/fstring.cpp"
    "${vst3_root}/base/source/updatehandler.cpp"
    "${vst3_root}/base/thread/source/fcondition.cpp"
    "${vst3_root}/base/thread/source/flock.cpp"
    "${vst3_root}/pluginterfaces/base/conststringtable.cpp"
    "${vst3_root}/pluginterfaces/base/coreiids.cpp"
    "${vst3_root}/pluginterfaces/base/funknown.cpp"
    "${vst3_root}/pluginterfaces/base/ustring.cpp"
    "${vst3_root}/public.sdk/source/common/commoniids.cpp"
    "${vst3_root}/public.sdk/source/common/memorystream.cpp"
    "${vst3_root}/public.sdk/source/vst/vstinitiids.cpp"
    "${vst3_root}/public.sdk/source/vst/vstparameters.cpp"
)
add_library(evenflow::third_party::vst3 ALIAS evenflow_third_party_vst3)
target_include_directories(evenflow_third_party_vst3 SYSTEM PUBLIC "${vst3_root}")
# The SDK insists on one of these being defined.
target_compile_definitions(evenflow_third_party_vst3 PUBLIC
    $<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>)
target_compile_features(evenflow_third_party_vst3 PUBLIC cxx_std_17)
# On macOS the base library makes strings and UIDs with CoreFoundation.
if(APPLE)
    target_link_libraries(evenflow_third_party_vst3 PUBLIC "-framework CoreFoundation")
endif()
unset(vst3_root)

# ---- Rubber Band (GPL-2.0-or-later) ---------------------------------------
# The single-file build: built-in FFT and resampler, except on Apple (vDSP).
add_library(evenflow_third_party_rubberband STATIC
    "${EVENFLOW_THIRD_PARTY_DIR}/rubberband/single/RubberBandSingle.cpp")
add_library(evenflow::third_party::rubberband ALIAS evenflow_third_party_rubberband)
target_include_directories(evenflow_third_party_rubberband SYSTEM PUBLIC
    "${EVENFLOW_THIRD_PARTY_DIR}/rubberband")
# The defines Rubber Band's own build uses on Windows: without NOMINMAX,
# <windows.h> turns std::min and std::max into macros and MSVC rejects them.
if(WIN32)
    target_compile_definitions(evenflow_third_party_rubberband PRIVATE
        NOMINMAX _USE_MATH_DEFINES)
endif()
# On Apple the single-file build always uses vDSP, from the Accelerate framework.
if(APPLE)
    target_link_libraries(evenflow_third_party_rubberband PUBLIC "-framework Accelerate")
endif()
