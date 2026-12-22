cmake_minimum_required(VERSION 3.25)

project(Evenflow
    VERSION 0.1.0
    DESCRIPTION "A digital audio workstation for composing, performing and recording"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(EVENFLOW_BUILD_TESTS "Build the unit tests" ON)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(evenflow_jack_default ON)
else()
    set(evenflow_jack_default OFF)
endif()
option(EVENFLOW_WITH_JACK "Build the JACK client (IO-1); needs the JACK headers"
    ${evenflow_jack_default})
unset(evenflow_jack_default)
set(EVENFLOW_SANITIZER "" CACHE STRING
    "Sanitizer for the whole build: address, undefined, thread or realtime (clang only), or empty for none")
set_property(CACHE EVENFLOW_SANITIZER PROPERTY STRINGS "" address undefined thread realtime)

if(EVENFLOW_SANITIZER)
    if(NOT EVENFLOW_SANITIZER MATCHES "^(address|undefined|thread|realtime)$")
        message(FATAL_ERROR
            "EVENFLOW_SANITIZER must be address, undefined, thread or realtime, "
            "not '${EVENFLOW_SANITIZER}'")
    endif()
    if(EVENFLOW_SANITIZER STREQUAL "realtime" AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "RealtimeSanitizer needs clang 20 or newer, but the compiler is "
            "${CMAKE_CXX_COMPILER_ID}. Use the rtsan preset, or set CXX=clang++.")
    endif()
    # Applied to everything, third-party code included, so instrumented and
    # uninstrumented code never mix. Without optimisation the tests take
    # several times as long, and the signal processing is templates that only
    # -O2 inlines.
    #
    # A report needs functions and lines only (-g1, after the build type's -g): full
    # debug information makes compiling a third slower and the objects three times
    # as large.
    add_compile_options(-fsanitize=${EVENFLOW_SANITIZER} -fno-omit-frame-pointer -O2 -g1)
    add_link_options(-fsanitize=${EVENFLOW_SANITIZER})
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # With the sanitizers' checks in the code, GCC no longer sees that a
        # variant is tested before it is read. The release build still warns.
        add_compile_options(-Wno-maybe-uninitialized)
    endif()
    if(NOT EVENFLOW_SANITIZER STREQUAL "realtime")
        # A finding must fail the test run, not just print a report (UBSan
        # would otherwise carry on). RealtimeSanitizer aborts by default.
        add_compile_options(-fno-sanitize-recover=all)
        add_link_options(-fno-sanitize-recover=all)
    endif()
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(EvenflowTargets)

if(EVENFLOW_BUILD_TESTS AND NOT EXISTS "${PROJECT_SOURCE_DIR}/third_party/Catch2/CMakeLists.txt")
    message(FATAL_ERROR
        "The git submodules are missing. Run: git submodule update --init --recursive")
endif()

# Third-party code: git submodules pinned to exact commits, built without our
# warnings and included as system headers.
if(EVENFLOW_BUILD_TESTS)
    add_subdirectory(third_party/Catch2 SYSTEM EXCLUDE_FROM_ALL)
endif()

include(ThirdParty)

add_subdirectory(engine)
add_subdirectory(app)

set(EVENFLOW_ENGINE_LINK_CLOSURE_FILE "${PROJECT_BINARY_DIR}/evenflow_engine_link_closure.txt")
evenflow_write_link_closure(evenflow_engine "${EVENFLOW_ENGINE_LINK_CLOSURE_FILE}")

if(EVENFLOW_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
    add_subdirectory(benchmarks)
endif()
