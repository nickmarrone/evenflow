# Test-only plugins (TEST-5), built only with the tests (this directory is added
# from tests/CMakeLists.txt). They are written against the CLAP headers and the
# VST3 SDK directly, never JUCE. Nothing here is installed or shipped.

# Everything the test side needs to drive the plugins and read what they recorded.
add_library(evenflow_test_plugin_host STATIC
    host/recorder_log_reader.cpp
)
evenflow_target_defaults(evenflow_test_plugin_host)
target_include_directories(evenflow_test_plugin_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(evenflow_test_plugin_host PUBLIC cxx_std_20)
