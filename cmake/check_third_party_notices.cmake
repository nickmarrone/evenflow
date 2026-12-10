# Fails if a git submodule is missing from THIRD_PARTY_NOTICES.md, or its row
# lacks a licence.
#
# Run by CTest as `third-party.notices`:
#   cmake -DSOURCE_DIR=<repo root> -P check_third_party_notices.cmake

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is not set")
endif()

file(STRINGS "${SOURCE_DIR}/.gitmodules" paths REGEX "^[ \t]*path[ \t]*=")
file(STRINGS "${SOURCE_DIR}/THIRD_PARTY_NOTICES.md" rows REGEX "^\\|")

set(problems "")
foreach(line IN LISTS paths)
    string(REGEX REPLACE "^[ \t]*path[ \t]*=[ \t]*" "" path "${line}")
    set(found FALSE)
    foreach(row IN LISTS rows)
        string(FIND "${row}" "`${path}" at)
        if(NOT at EQUAL -1 AND row MATCHES "(MIT|GPL|BSL|BSD|Apache)")
            set(found TRUE)
        endif()
    endforeach()
    if(NOT found)
        list(APPEND problems "${path}: no row with a licence in THIRD_PARTY_NOTICES.md")
    endif()
endforeach()

if(problems)
    list(JOIN problems "\n  " report)
    message(FATAL_ERROR "Third-party notice is incomplete:\n  ${report}")
endif()
message(STATUS "Every submodule is listed with a licence.")
