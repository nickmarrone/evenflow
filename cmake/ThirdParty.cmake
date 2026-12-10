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
