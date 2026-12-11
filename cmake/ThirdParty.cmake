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
#
# The engine links audio_decoders, samplerate and rubberband. JUCE must never reach it.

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
# The single-file build: built-in FFT and resampler, except on Apple (vDSP).
#
# RubberBandStretcher::reset() runs on the audio thread, when a clip launches,
# but BinClassifier::reset() frees its queue of delayed frames and allocates
# it again (RT-1). So we build a copy of the sources in which it zeroes the
# queue in place instead, which leaves the same queue. The submodule itself
# stays as released.
set(rubberband_source "${EVENFLOW_THIRD_PARTY_DIR}/rubberband")
set(rubberband_copy "${CMAKE_CURRENT_BINARY_DIR}/rubberband")
set(rubberband_classifier "src/finer/BinClassifier.h")
file(COPY "${rubberband_source}/src" "${rubberband_source}/single"
    "${rubberband_source}/rubberband" DESTINATION "${rubberband_copy}"
    PATTERN BinClassifier.h EXCLUDE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${rubberband_source}/${rubberband_classifier}")
file(READ "${rubberband_source}/${rubberband_classifier}" original)
string(REPLACE "\r\n" "\n" original "${original}")
set(reset_allocating [=[
        while (m_vfQueue.getReadSpace() > 0) {
            process_t *entry = m_vfQueue.readOne();
            deallocate(entry);
        }
        
        for (int i = 0; i < m_parameters.horizontalFilterLag; ++i) {
            process_t *entry =
                allocate_and_zero<process_t>(m_parameters.binCount);
            m_vfQueue.write(&entry, 1);
        }
]=])
set(reset_in_place [=[
        // Changed by Evenflow: the queue's entries are zeroed, not replaced.
        for (int i = 0; i < m_parameters.horizontalFilterLag; ++i) {
            process_t *entry = m_vfQueue.readOne();
            v_zero(entry, m_parameters.binCount);
            m_vfQueue.write(&entry, 1);
        }
]=])
string(REPLACE "${reset_allocating}" "${reset_in_place}" patched "${original}")
if(patched STREQUAL original)
    message(FATAL_ERROR
        "Rubber Band's BinClassifier::reset() is not the one cmake/ThirdParty.cmake changes. "
        "If it still allocates, update the change; if not, remove it.")
endif()
file(CONFIGURE OUTPUT "${rubberband_copy}/${rubberband_classifier}" CONTENT "${patched}" @ONLY)
add_library(evenflow_third_party_rubberband STATIC
    "${rubberband_copy}/single/RubberBandSingle.cpp")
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
