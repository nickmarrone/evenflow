# Fails if the engine links or includes JUCE (ADR 0004).
#
# Run by CTest as `engine.without-juce`:
#   cmake -DLINK_CLOSURE_FILE=<file> -DENGINE_DIR=<dir> -P check_engine_without_juce.cmake
# LINK_CLOSURE_FILE lists everything evenflow_engine links, directly or
# transitively; it is written at configure time by evenflow_write_link_closure().

foreach(var LINK_CLOSURE_FILE ENGINE_DIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is not set")
    endif()
endforeach()

set(problems "")

file(READ "${LINK_CLOSURE_FILE}" closure)
foreach(item IN LISTS closure)
    string(TOLOWER "${item}" lowered)
    if(lowered MATCHES "juce")
        list(APPEND problems "links ${item}")
    endif()
endforeach()

file(GLOB_RECURSE sources "${ENGINE_DIR}/*")
foreach(source IN LISTS sources)
    file(STRINGS "${source}" includes REGEX "^[ \t]*#[ \t]*include[ \t]*[<\"][^>\"]*[Jj][Uu][Cc][Ee]")
    foreach(line IN LISTS includes)
        file(RELATIVE_PATH relative "${ENGINE_DIR}" "${source}")
        list(APPEND problems "${relative}: ${line}")
    endforeach()
endforeach()

if(problems)
    list(JOIN problems "\n  " report)
    message(FATAL_ERROR "The engine must not depend on JUCE (ADR 0004):\n  ${report}")
endif()
message(STATUS "The engine neither links nor includes JUCE.")
