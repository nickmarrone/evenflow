# Helpers applied to Evenflow's own targets. Third-party code never gets these.

option(EVENFLOW_WARNINGS_AS_ERRORS "Treat compiler warnings in Evenflow's own code as errors" ON)

# Warnings (and -Werror) for one of our targets. MSVC's C4324 only reports
# that alignas() padded a type, which is what alignas is for (the real-time
# queues keep their counters on separate cache lines), so it is off.
function(evenflow_target_defaults target)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:
            -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
            -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wcast-qual
            -Wdouble-promotion -Wformat=2 -Wimplicit-fallthrough -Wundef>
        $<$<CXX_COMPILER_ID:MSVC>:/W4 /wd4324 /permissive- /utf-8 /Zc:__cplusplus>
    )
    # Lines for the addresses in a crash report (UI-39); they cost disk space, not time.
    target_compile_options(${target} PRIVATE
        $<$<AND:$<CONFIG:Release>,$<PLATFORM_ID:Linux>>:-g1>)
    if(EVENFLOW_WARNINGS_AS_ERRORS)
        set_target_properties(${target} PROPERTIES COMPILE_WARNING_AS_ERROR ON)
    endif()
endfunction()

# Writes everything `target` links, directly or transitively, to `file`, one
# CMake list. Call it after every target is defined.
function(evenflow_write_link_closure target file)
    set(seen "")
    set(queue ${target})
    while(queue)
        list(POP_FRONT queue item)
        string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" item "${item}")
        if(item STREQUAL "" OR item IN_LIST seen)
            continue()
        endif()
        list(APPEND seen "${item}")
        if(TARGET "${item}")
            get_target_property(aliased "${item}" ALIASED_TARGET)
            if(aliased)
                list(APPEND queue "${aliased}")
                continue()
            endif()
            foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
                get_target_property(links "${item}" ${property})
                if(links)
                    list(APPEND queue ${links})
                endif()
            endforeach()
        endif()
    endwhile()
    file(WRITE "${file}" "${seen}")
endfunction()
