# Vectorised inner loops: those of time stretching, which the copy of Rubber Band
# that we build calls (ADR 0015), and that of sample-rate conversion. Nothing here
# depends on the engine.
add_library(evenflow_kernels
    src/fft.cpp
    src/median.cpp
    src/peaks.cpp
    src/phase.cpp
    src/rate_filter.cpp
)
add_library(evenflow::kernels ALIAS evenflow_kernels)
evenflow_target_defaults(evenflow_kernels)
target_include_directories(evenflow_kernels PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(NOT MSVC)
    # Square roots and comparisons that set no error state can be vectorised.
    target_compile_options(evenflow_kernels PRIVATE -fno-math-errno -fno-trapping-math
        # Debug builds too: these loops are most of the time their tests take.
        $<$<CONFIG:Debug>:-O2>)
endif()
