# Test-only plugins (TEST-5), built only with the tests (this directory is added
# from tests/CMakeLists.txt). They are written against the CLAP headers and the
# VST3 SDK directly, never JUCE. Nothing here is installed or shipped.
#
# Each plugin is its own bundle, so a test can load, scan or crash one without
# touching the others. They are built into
#   <build>/test_plugins/clap/evenflow-test-<slug>.clap
#   <build>/test_plugins/vst3/evenflow-test-<slug>.vst3
# (bundle layouts per platform: host/plugin_paths.hpp). Slugs and what each
# plugin does: common/plugin_spec.hpp.

set(EVENFLOW_TEST_PLUGIN_DIR "${PROJECT_BINARY_DIR}/test_plugins")

# Adds one test plugin: evenflow_add_test_plugin(<CLAP|VST3> <slug> <Kind enumerator>).
function(evenflow_add_test_plugin format slug kind)
    string(TOLOWER "${format}" lower_format)
    string(REPLACE "-" "_" target_slug "${slug}")
    set(target "evenflow_test_${lower_format}_${target_slug}")
    set(base_name "evenflow-test-${slug}")

    add_library(${target} MODULE "${CMAKE_CURRENT_SOURCE_DIR}/${lower_format}/${lower_format}_plugin.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/common/recorder_log_file.cpp")
    evenflow_target_defaults(${target})
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE
        EVENFLOW_TEST_PLUGIN_KIND=evenflow::test_plugins::Kind::${kind})
    # The CLAP and VST3 builds of a plugin share a name, so on Windows each
    # gets its own folder for the import library (.lib, .exp) the linker
    # writes; sharing one, parallel links fail to open each other's .exp.
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${base_name}"
        PREFIX ""
        ARCHIVE_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/implib/${target}>"
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    # Only the entry points are exported (hidden visibility by default), and a
    # missing symbol fails the link rather than the load.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT EVENFLOW_SANITIZER)
        target_link_options(${target} PRIVATE -Wl,--no-undefined)
    endif()
    if(format STREQUAL "CLAP")
        target_link_libraries(${target} PRIVATE evenflow::third_party::clap)
    else()
        target_link_libraries(${target} PRIVATE evenflow::third_party::vst3_plugin)
    endif()

    set(root "${EVENFLOW_TEST_PLUGIN_DIR}/${lower_format}")
    if(APPLE)
        # A macOS bundle: <name>.<ext>/Contents/{MacOS/<name>,Info.plist}.
        set_target_properties(${target} PROPERTIES
            BUNDLE TRUE
            BUNDLE_EXTENSION "${lower_format}"
            LIBRARY_OUTPUT_DIRECTORY "$<1:${root}>"
            MACOSX_BUNDLE_BUNDLE_NAME "${base_name}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "org.evenflow.test.${slug}"
            MACOSX_BUNDLE_BUNDLE_VERSION "1.0.0"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0.0")
    elseif(format STREQUAL "CLAP")
        # A plain shared library with the extension .clap.
        set_target_properties(${target} PROPERTIES
            SUFFIX ".clap"
            LIBRARY_OUTPUT_DIRECTORY "$<1:${root}>"
            RUNTIME_OUTPUT_DIRECTORY "$<1:${root}>")
    else()
        # <name>.vst3/Contents/<arch>-<os>/<name>.{so,vst3}
        if(WIN32)
            string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" arch)
            if(arch STREQUAL "amd64")
                set(arch "x86_64")
            endif()
            set(module_dir "${arch}-win")
            set(module_suffix ".vst3")
        else()
            set(module_dir "${CMAKE_SYSTEM_PROCESSOR}-linux")
            set(module_suffix ".so")
        endif()
        set(module_root "${root}/${base_name}.vst3/Contents/${module_dir}")
        set_target_properties(${target} PROPERTIES
            SUFFIX "${module_suffix}"
            LIBRARY_OUTPUT_DIRECTORY "$<1:${module_root}>"
            RUNTIME_OUTPUT_DIRECTORY "$<1:${module_root}>")
    endif()

    set_property(GLOBAL APPEND PROPERTY EVENFLOW_TEST_PLUGIN_TARGETS ${target})
endfunction()

evenflow_add_test_plugin(CLAP recorder-instrument recorder_instrument)
evenflow_add_test_plugin(CLAP recorder-effect recorder_effect)
evenflow_add_test_plugin(CLAP crash crash)
evenflow_add_test_plugin(CLAP latent-effect latent_effect)
evenflow_add_test_plugin(CLAP several-outputs several_outputs)
evenflow_add_test_plugin(CLAP sidechain sidechain)
evenflow_add_test_plugin(VST3 recorder-instrument recorder_instrument)
evenflow_add_test_plugin(VST3 recorder-effect recorder_effect)
evenflow_add_test_plugin(VST3 crash crash)
evenflow_add_test_plugin(VST3 latent-effect latent_effect)
evenflow_add_test_plugin(VST3 several-outputs several_outputs)
evenflow_add_test_plugin(VST3 sidechain sidechain)

get_property(EVENFLOW_TEST_PLUGIN_TARGETS GLOBAL PROPERTY EVENFLOW_TEST_PLUGIN_TARGETS)

# Everything the test side needs to drive the plugins and read what they recorded.
add_library(evenflow_test_plugin_host STATIC
    common/recorder_log_file.cpp
    host/clap_host.cpp
    host/plugin_paths.cpp
    host/recorder_log_reader.cpp
    host/vst3_host.cpp
)
evenflow_target_defaults(evenflow_test_plugin_host)
target_include_directories(evenflow_test_plugin_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(evenflow_test_plugin_host PUBLIC cxx_std_20)
target_compile_definitions(evenflow_test_plugin_host PRIVATE
    EVENFLOW_TEST_PLUGIN_DIR="${EVENFLOW_TEST_PLUGIN_DIR}")
target_link_libraries(evenflow_test_plugin_host PUBLIC
    evenflow::third_party::clap
    evenflow::third_party::vst3_hosting
    ${CMAKE_DL_LIBS})
# The plugins must exist before any test that loads them runs.
add_dependencies(evenflow_test_plugin_host ${EVENFLOW_TEST_PLUGIN_TARGETS})

# A tiny host in its own process, for tests that need a plugin to crash it or
# that read the recorder log across a process boundary.
add_executable(evenflow_test_plugin_probe host/probe_main.cpp)
evenflow_target_defaults(evenflow_test_plugin_probe)
target_link_libraries(evenflow_test_plugin_probe PRIVATE evenflow_test_plugin_host)
