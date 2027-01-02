# Third-party dependencies: git submodules under third_party/, each pinned to
# an exact release commit (see THIRD_PARTY_NOTICES.md). Built without our
# warnings and included as system headers, so they never trip -Werror.
#
# Targets defined here:
#   juce::juce_core, ...            JUCE modules (app only, ADR 0004)
#   evenflow::third_party::clap      CLAP headers (header-only)
#   evenflow::third_party::vst3      VST3 SDK: base library plus the parts of
#                                    public.sdk that plugin hosting needs
#   evenflow::third_party::vst3_hosting  Loads VST3 modules and implements the
#                                    host-side helper classes
#   evenflow::third_party::vst3_plugin   Plugin-side helper classes (test plugins only)
#   evenflow::third_party::rubberband  Rubber Band, single compilation unit
#   evenflow::third_party::audio_decoders  dr_flac, dr_mp3 and stb_vorbis (ADR 0012)
#   evenflow::third_party::samplerate  libsamplerate (ADR 0012)
#   evenflow::third_party::link      Ableton Link, headers only (ADR 0025)
#
# The engine links audio_decoders, samplerate, rubberband and link. JUCE must never reach it.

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

# Plugin modules link this library, so it has to be position independent and
# must not export the SDK's symbols from them.
set_target_properties(evenflow_third_party_vst3 PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden)

# The hosting half of public.sdk: loads a module and its factory, and implements
# the host-side event list, parameter changes and process data.
if(WIN32)
    set(vst3_module_source "${vst3_root}/public.sdk/source/vst/hosting/module_win32.cpp")
    # The SDK passes path::u8string() as a std::string, which C++20's char8_t breaks.
    set_source_files_properties("${vst3_module_source}" PROPERTIES
        COMPILE_OPTIONS "/Zc:char8_t-")
elseif(APPLE)
    set(vst3_module_source "${vst3_root}/public.sdk/source/vst/hosting/module_mac.mm")
    # Our projects enable only C and C++, so compile the Objective-C++ file as
    # such; the SDK requires ARC for it.
    set_source_files_properties("${vst3_module_source}" PROPERTIES
        LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++;-fobjc-arc")
else()
    set(vst3_module_source "${vst3_root}/public.sdk/source/vst/hosting/module_linux.cpp")
endif()
add_library(evenflow_third_party_vst3_hosting STATIC
    "${vst3_module_source}"
    "${vst3_root}/public.sdk/source/common/commonstringconvert.cpp"
    "${vst3_root}/public.sdk/source/vst/hosting/eventlist.cpp"
    "${vst3_root}/public.sdk/source/vst/hosting/hostclasses.cpp"
    "${vst3_root}/public.sdk/source/vst/hosting/module.cpp"
    "${vst3_root}/public.sdk/source/vst/hosting/parameterchanges.cpp"
    "${vst3_root}/public.sdk/source/vst/hosting/pluginterfacesupport.cpp"
    "${vst3_root}/public.sdk/source/vst/hosting/processdata.cpp"
    "${vst3_root}/public.sdk/source/vst/moduleinfo/moduleinfoparser.cpp"
    "${vst3_root}/public.sdk/source/vst/utility/stringconvert.cpp"
)
add_library(evenflow::third_party::vst3_hosting ALIAS evenflow_third_party_vst3_hosting)
target_link_libraries(evenflow_third_party_vst3_hosting PUBLIC evenflow::third_party::vst3)
if(APPLE)
    # CoreFoundation comes with the base library.
    target_link_libraries(evenflow_third_party_vst3_hosting PUBLIC "-framework Cocoa")
elseif(NOT WIN32)
    target_link_libraries(evenflow_third_party_vst3_hosting PUBLIC ${CMAKE_DL_LIBS})
endif()

# The plugin half of public.sdk (AudioEffect, EditController, the factory and
# the module entry points). An object library, so the exported entry points
# (GetPluginFactory, ModuleEntry, ...) are never dropped by the linker. Used by
# test plugins only.
if(WIN32)
    set(vst3_main_source "${vst3_root}/public.sdk/source/main/dllmain.cpp")
elseif(APPLE)
    set(vst3_main_source "${vst3_root}/public.sdk/source/main/macmain.cpp")
else()
    set(vst3_main_source "${vst3_root}/public.sdk/source/main/linuxmain.cpp")
endif()
add_library(evenflow_third_party_vst3_plugin OBJECT
    "${vst3_main_source}"
    "${vst3_root}/base/source/timer.cpp"
    "${vst3_root}/public.sdk/source/common/pluginview.cpp"
    "${vst3_root}/public.sdk/source/main/moduleinit.cpp"
    "${vst3_root}/public.sdk/source/main/pluginfactory.cpp"
    "${vst3_root}/public.sdk/source/vst/vstaudioeffect.cpp"
    "${vst3_root}/public.sdk/source/vst/vstbus.cpp"
    "${vst3_root}/public.sdk/source/vst/vstcomponent.cpp"
    "${vst3_root}/public.sdk/source/vst/vstcomponentbase.cpp"
    "${vst3_root}/public.sdk/source/vst/vsteditcontroller.cpp"
)
add_library(evenflow::third_party::vst3_plugin ALIAS evenflow_third_party_vst3_plugin)
set_target_properties(evenflow_third_party_vst3_plugin PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden)
target_link_libraries(evenflow_third_party_vst3_plugin PUBLIC evenflow::third_party::vst3)
if(APPLE)
    target_link_libraries(evenflow_third_party_vst3_plugin INTERFACE "-framework CoreFoundation")
    # Export only the module entry points.
    target_link_options(evenflow_third_party_vst3_plugin INTERFACE
        "LINKER:-exported_symbols_list,${vst3_root}/public.sdk/source/main/macexport.exp")
endif()
unset(vst3_root)
unset(vst3_module_source)
unset(vst3_main_source)

# ---- Rubber Band (GPL-2.0-or-later) ---------------------------------------
# The single-file build with the built-in resampler, and our own Fourier
# transform (engine/kernels).
#
# We build a copy of the sources with changes of our own (ADR 0015); the
# submodule itself stays as released. The changes:
# - Numbers are float rather than double (PROCESS_SAMPLE_TYPE, below), which
#   halves the memory that a stretcher works through.
# - The Fourier transform, conversion to and from polar, the classification of
#   bins and the advance of their phases use the vectorised kernels.
# - BinClassifier::reset() does not allocate: RubberBandStretcher::reset() runs
#   on the audio thread, when a clip launches (RT-1).
set(rubberband_source "${EVENFLOW_THIRD_PARTY_DIR}/rubberband")
set(rubberband_copy "${CMAKE_CURRENT_BINARY_DIR}/rubberband")
set(rubberband_ours "${PROJECT_SOURCE_DIR}/cmake/rubberband")
file(COPY "${rubberband_source}/src" "${rubberband_source}/single"
    "${rubberband_source}/rubberband" DESTINATION "${rubberband_copy}"
    PATTERN BinClassifier.h EXCLUDE
    PATTERN PhaseAdvance.h EXCLUDE
    PATTERN R3Stretcher.h EXCLUDE
    PATTERN R3Stretcher.cpp EXCLUDE
    PATTERN FFT.cpp EXCLUDE)

function(evenflow_read_rubberband file result)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${rubberband_source}/${file}")
    file(READ "${rubberband_source}/${file}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

# Puts our version of a file in the copy. `hash` is the SHA-256 of the original
# (with LF line ends) that ours was made from.
function(evenflow_replace_rubberband_file file hash)
    evenflow_read_rubberband("${file}" original)
    string(SHA256 actual "${original}")
    if(NOT actual STREQUAL hash)
        message(FATAL_ERROR
            "Rubber Band's ${file} is not the one that cmake/rubberband/ has a version of. "
            "Bring ours up to date with it, then set the hash here to ${actual}.")
    endif()
    get_filename_component(name "${file}" NAME)
    configure_file("${rubberband_ours}/${name}" "${rubberband_copy}/${file}" COPYONLY)
endfunction()

# Writes a file to the copy with each OLD text (found once or more) replaced by
# the NEW one after it.
function(evenflow_change_rubberband_file file)
    evenflow_read_rubberband("${file}" text)
    set(changes ${ARGN})
    while(changes)
        list(POP_FRONT changes old new)
        string(REPLACE "${${old}}" "${${new}}" changed "${text}")
        if(changed STREQUAL text)
            message(FATAL_ERROR
                "Rubber Band's ${file} no longer has the text that cmake/ThirdParty.cmake "
                "replaces (${old}). Bring the change up to date with it.")
        endif()
        set(text "${changed}")
    endwhile()
    file(CONFIGURE OUTPUT "${rubberband_copy}/${file}" CONTENT "${text}" @ONLY)
endfunction()

evenflow_replace_rubberband_file(src/finer/BinClassifier.h
    "ac46eee51c70c57288b3506a6f88b6bfaaf39a8455d5e1031cd6ac8465afeede")
evenflow_replace_rubberband_file(src/finer/PhaseAdvance.h
    "ee9c164d50cba827160480ff6eb2fa2d6c2dce30b7615e753a10e077b4032f73")

# The commonest of three classes around each bin: the library's filter counts through a ring
# buffer, whose every value it puts in and takes out. The same with the classes read from where
# they are, and its mode, which stays from one call to the next, as it was.
set(segment_of_library "        HistogramFilter::modalFilter(m_classFilter, m_numeric);")
set(segment_by_counting "        filterClasses(n); // Changed by Evenflow")
set(segmenter_of_library "    std::vector<int> m_numeric;
    HistogramFilter m_classFilter;
")
set(segmenter_counting "    std::vector<int> m_numeric;
    HistogramFilter m_classFilter;
    // Added by Evenflow
    std::vector<int> m_classes = std::vector<int>(m_numeric.size(), 0);
    int m_mode = -1;

    void filterClasses(int n) {
        m_numeric.swap(m_classes);
        const int *const in = m_classes.data();
        int *const out = m_numeric.data();
        const int length = m_classFilter.getFilterLength();
        const int half = length / 2;
        int counts[3] = { 0, 0, 0 };
        int mode = m_mode;
        for (int j = 0; j < n + half; ++j) {
            if (j < n) {
                if (j >= length) {
                    --counts[in[j - length]];
                }
                const int value = in[j];
                const int height = ++counts[value];
                if (mode >= 0) {
                    const int most = counts[mode];
                    mode = (height > most || (height == most && value < mode)) ? value : mode;
                }
            } else if (j >= length) {
                const int gone = in[j - length];
                --counts[gone];
                mode = gone == mode ? -1 : mode;
            }
            if (j >= half) {
                if (mode < 0) {
                    mode = counts[1] > counts[0] ? 1 : 0;
                    mode = counts[2] > counts[mode] ? 2 : mode;
                }
                out[j - half] = mode;
            }
        }
        m_mode = mode;
    }
")
evenflow_change_rubberband_file(src/finer/BinSegmenter.h
    segment_of_library segment_by_counting
    segmenter_of_library segmenter_counting)

set(polar_of_library "        v_cartesian_to_polar(mag + s.polarFromBin,
                             phase + s.polarFromBin,
                             real + s.polarFromBin,
                             imag + s.polarFromBin,
                             s.polarBinCount)")
set(polar_of_kernels "        // Changed by Evenflow: the vectorised kernel
        evenflow::kernels::to_polar(real + s.polarFromBin,
                                    imag + s.polarFromBin,
                                    mag + s.polarFromBin,
                                    phase + s.polarFromBin,
                                    size_t(s.polarBinCount))")
evenflow_change_rubberband_file(src/finer/R3Stretcher.h polar_of_library polar_of_kernels)

set(cartesian_of_library "        v_polar_to_cartesian(scale->real.data() + lowBin,
                             scale->imag.data() + lowBin,
                             scale->mag.data() + lowBin,
                             scale->advancedPhase.data() + lowBin,
                             highBin - lowBin)")
set(cartesian_of_kernels "        // Changed by Evenflow: the vectorised kernel
        evenflow::kernels::from_polar(scale->mag.data() + lowBin,
                                      scale->advancedPhase.data() + lowBin,
                                      scale->real.data() + lowBin,
                                      scale->imag.data() + lowBin,
                                      size_t(highBin - lowBin))")
evenflow_change_rubberband_file(src/finer/R3Stretcher.cpp
    cartesian_of_library cartesian_of_kernels)

set(fft_includes "#include \"FFT.h\"\n")
set(fft_more_includes "#include \"FFT.h\"
// Added by Evenflow
#include <evenflow/kernels/fft.hpp>
#include <memory>
#include <vector>
")
set(fft_end "#endif /* USE_BUILTIN_FFT */")
set(fft_ours "// Added by Evenflow
#include \"KernelFft.inc\"

#endif /* USE_BUILTIN_FFT */")
set(fft_make_library "new FFTs::D_Builtin(size)")
set(fft_make_ours "new FFTs::D_Kernels(size)")
evenflow_change_rubberband_file(src/common/FFT.cpp
    fft_includes fft_more_includes
    fft_end fft_ours
    fft_make_library fft_make_ours)
configure_file("${rubberband_ours}/KernelFft.inc" "${rubberband_copy}/src/common/KernelFft.inc"
    COPYONLY)

add_library(evenflow_third_party_rubberband STATIC
    "${rubberband_copy}/single/RubberBandSingle.cpp")
add_library(evenflow::third_party::rubberband ALIAS evenflow_third_party_rubberband)
target_include_directories(evenflow_third_party_rubberband SYSTEM PUBLIC
    "${EVENFLOW_THIRD_PARTY_DIR}/rubberband")
target_compile_definitions(evenflow_third_party_rubberband PRIVATE PROCESS_SAMPLE_TYPE=float)
# What the single-file build chooses for itself, except that it would take vDSP
# on Apple. With vDSP, renders that must be the same sample for sample
# sometimes were not, on some Macs (ADR 0015).
target_compile_definitions(evenflow_third_party_rubberband PRIVATE
    ALREADY_CONFIGURED USE_BQRESAMPLER=1 USE_BUILTIN_FFT=1
    NO_TIMING=1 NO_THREADING=1 NO_THREAD_CHECKS=1)
if(APPLE)
    # Its C library has no sincos().
    target_compile_definitions(evenflow_third_party_rubberband PRIVATE LACK_SINCOS)
endif()
target_link_libraries(evenflow_third_party_rubberband PRIVATE evenflow::kernels)
# Debug builds optimise it too: without, tests that play minutes of audio in
# Smooth take minutes.
if(NOT MSVC)
    target_compile_options(evenflow_third_party_rubberband PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
# The defines Rubber Band's own build uses on Windows: without NOMINMAX,
# <windows.h> turns std::min and std::max into macros and MSVC rejects them.
if(WIN32)
    target_compile_definitions(evenflow_third_party_rubberband PRIVATE
        NOMINMAX _USE_MATH_DEFINES)
endif()

# ---- Audio decoders (public domain / MIT-0) -------------------------------
# dr_flac and dr_mp3 are single headers, stb_vorbis a single C file; the
# implementations are compiled once here (the private wrapper sources), so no
# other file sees more than the plain-C++ interface of the engine.
add_library(evenflow_third_party_audio_decoders STATIC
    "${PROJECT_SOURCE_DIR}/cmake/third_party/audio_decoders.cpp"
    "${PROJECT_SOURCE_DIR}/cmake/third_party/stb_vorbis_unit.c")
add_library(evenflow::third_party::audio_decoders ALIAS evenflow_third_party_audio_decoders)
target_include_directories(evenflow_third_party_audio_decoders SYSTEM PUBLIC
    "${EVENFLOW_THIRD_PARTY_DIR}/dr_libs")
# stb_vorbis.c doubles as its own header (STB_VORBIS_HEADER_ONLY).
target_include_directories(evenflow_third_party_audio_decoders SYSTEM PUBLIC
    "${EVENFLOW_THIRD_PARTY_DIR}/stb")
target_compile_definitions(evenflow_third_party_audio_decoders PUBLIC
    DR_FLAC_NO_STDIO DR_MP3_NO_STDIO)
target_compile_features(evenflow_third_party_audio_decoders PUBLIC cxx_std_20)
set_target_properties(evenflow_third_party_audio_decoders PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_definitions(evenflow_third_party_audio_decoders PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(NOT WIN32)
    target_link_libraries(evenflow_third_party_audio_decoders PUBLIC m)
endif()

# ---- libsamplerate (BSD-2-Clause) -----------------------------------------
# Built from its four sources with the defines its generated config.h would
# hold, so its own build (tests, examples, install rules) never runs. Only
# the best sinc converter is enabled: AUD-5 asks for high quality always.
set(samplerate_root "${EVENFLOW_THIRD_PARTY_DIR}/libsamplerate")
add_library(evenflow_third_party_samplerate STATIC
    "${samplerate_root}/src/samplerate.c"
    "${samplerate_root}/src/src_linear.c"
    "${samplerate_root}/src/src_sinc.c"
    "${samplerate_root}/src/src_zoh.c")
add_library(evenflow::third_party::samplerate ALIAS evenflow_third_party_samplerate)
target_include_directories(evenflow_third_party_samplerate SYSTEM PUBLIC "${samplerate_root}/include")
target_compile_definitions(evenflow_third_party_samplerate PRIVATE
    PACKAGE="libsamplerate" VERSION="0.2.2"
    ENABLE_SINC_BEST_CONVERTER HAVE_STDBOOL_H)
if(MSVC)
    target_compile_definitions(evenflow_third_party_samplerate PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
set_target_properties(evenflow_third_party_samplerate PROPERTIES
    C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
if(NOT WIN32)
    target_link_libraries(evenflow_third_party_samplerate PRIVATE m)
endif()
unset(samplerate_root)

# ---- Link (GPL-2.0-or-later) and its Asio (BSL-1.0) -------------------------
# Headers only, described here rather than by Link's own CMake files, which do not mark them
# as system headers. Asio is a submodule of Link's.
set(link_root "${EVENFLOW_THIRD_PARTY_DIR}/link")
add_library(evenflow_third_party_link INTERFACE)
add_library(evenflow::third_party::link ALIAS evenflow_third_party_link)
target_include_directories(evenflow_third_party_link SYSTEM INTERFACE
    "${link_root}/include"
    "${link_root}/modules/asio-standalone/include")
# The namespace keeps it apart from another Asio that a plugin may bring into the process.
target_compile_definitions(evenflow_third_party_link INTERFACE
    ASIO_STANDALONE=1 ASIO_NO_TYPEID=1 ASIO_VERSION_NAMESPACE=evenflow_link_asio)
if(WIN32)
    target_compile_definitions(evenflow_third_party_link INTERFACE
        LINK_PLATFORM_WINDOWS=1 INCL_EXTRA_HTON_FUNCTIONS=1 _WIN32_WINNT=0x0A00 NOMINMAX)
    target_link_libraries(evenflow_third_party_link INTERFACE iphlpapi winmm ws2_32)
elseif(APPLE)
    target_compile_definitions(evenflow_third_party_link INTERFACE
        LINK_PLATFORM_UNIX=1 LINK_PLATFORM_MACOSX=1)
else()
    find_package(Threads REQUIRED)
    target_compile_definitions(evenflow_third_party_link INTERFACE
        LINK_PLATFORM_UNIX=1 LINK_PLATFORM_LINUX=1)
    target_link_libraries(evenflow_third_party_link INTERFACE Threads::Threads atomic)
endif()
unset(link_root)
