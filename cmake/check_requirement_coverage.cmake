# Fails if a milestone's docs/spec/<milestone>/coverage.md leaves out one of its
# requirements or acceptance scenarios, names a test file that does not exist or
# has no test tagged with it, or has a row for something the spec does not have.
#
# Run by CTest as `spec.coverage`:
#   cmake -DSOURCE_DIR=<repo root> -DMILESTONE=<m1, m2, look, m3, m4 or m5> -P check_requirement_coverage.cmake

# A script run on its own has the policies of no version unless it asks.
cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is not set")
endif()
if(NOT DEFINED MILESTONE)
    message(FATAL_ERROR "MILESTONE is not set")
endif()

# Whole files are searched as text, not split into lines: the brackets of links
# would join the lines of a CMake list.
set(spec "${SOURCE_DIR}/docs/spec/${MILESTONE}")
file(READ "${spec}/coverage.md" coverage)

# The requirement ids, each in bold where its requirement starts.
set(wanted "")
file(GLOB pages "${spec}/[0-9]*.md")
foreach(page IN LISTS pages)
    file(READ "${page}" text)
    string(REGEX MATCHALL "\n[ ]*-?[ ]*\\*\\*[A-Z]+-[0-9]+\\*\\*" found "${text}")
    foreach(match IN LISTS found)
        string(REGEX MATCH "[A-Z]+-[0-9]+" id "${match}")
        list(APPEND wanted "${id}")
    endforeach()
endforeach()
# The scenarios are the numbered list of the acceptance page.
file(GLOB acceptance "${spec}/[0-9]*-acceptance.md")
file(READ "${acceptance}" text)
string(REGEX MATCHALL "\n[0-9]+\\. \\*\\*" found "${text}")
foreach(match IN LISTS found)
    string(REGEX MATCH "[0-9]+" number "${match}")
    list(APPEND wanted "${number}")
endforeach()
list(LENGTH wanted count)
if(count LESS 100 AND NOT (MILESTONE STREQUAL "look" AND count GREATER_EQUAL 50))
    message(FATAL_ERROR "Only ${count} requirements found in ${spec}: has their form changed?")
endif()

set(problems "")
foreach(id IN LISTS wanted)
    string(REGEX MATCH "\n\\| ${id} \\|([^\n]*)\\|" row "${coverage}")
    set(checked_by "${CMAKE_MATCH_1}")
    if(NOT checked_by MATCHES "[^ ]")
        list(APPEND problems "${id}: nothing in coverage.md says what checks it")
        continue()
    endif()
    set(tag "[${id}]")
    if(id MATCHES "^[0-9]")
        set(tag "[scenario-${id}]")
    endif()
    string(REGEX MATCHALL "`[a-z0-9_/]+\\.cpp`" files "${checked_by}")
    foreach(file IN LISTS files)
        string(REPLACE "`" "" file "${file}")
        if(NOT EXISTS "${SOURCE_DIR}/tests/${file}")
            list(APPEND problems "${id}: there is no tests/${file}")
            continue()
        endif()
        file(READ "${SOURCE_DIR}/tests/${file}" tests)
        string(FIND "${tests}" "${tag}" at)
        if(at EQUAL -1)
            list(APPEND problems "${id}: tests/${file} has no test tagged with it")
        endif()
    endforeach()
endforeach()

string(REGEX MATCHALL "\n\\| ([A-Z]+-)?[0-9]+ \\|" rows "${coverage}")
foreach(row IN LISTS rows)
    string(REGEX MATCH "([A-Z]+-)?[0-9]+" id "${row}")
    if(NOT id IN_LIST wanted)
        list(APPEND problems "${id}: in coverage.md but not in the spec")
    endif()
endforeach()

if(problems)
    list(JOIN problems "\n  " report)
    message(FATAL_ERROR "docs/spec/${MILESTONE}/coverage.md is not right:\n  ${report}")
endif()
message(STATUS "Each of the ${count} requirements and scenarios names what checks it.")
