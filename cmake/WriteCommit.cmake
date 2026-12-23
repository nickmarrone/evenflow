# Writes the commit that is being built to FILE, with "+" if files have changed since.
# Run by every build; the file changes only when the text does.
set(commit "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${SOURCE}" OUTPUT_VARIABLE found RESULT_VARIABLE failed
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT failed)
        set(commit "${found}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" diff --quiet HEAD --ignore-submodules
            WORKING_DIRECTORY "${SOURCE}" RESULT_VARIABLE changed ERROR_QUIET)
        if(changed)
            string(APPEND commit "+")
        endif()
    endif()
endif()
file(CONFIGURE OUTPUT "${FILE}" CONTENT "#pragma once\n#define EVENFLOW_COMMIT \"@commit@\"\n" @ONLY)
