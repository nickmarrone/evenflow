# Checks that the plugin scanner and the Sandbox are beside the app's
# executable, where the app looks for them. Run as
#   cmake -DFOLDER=<the app's folder> -DSCANNER=<file> -DSANDBOX=<file> -P check_app_programs.cmake
foreach(program IN ITEMS "${SCANNER}" "${SANDBOX}")
    if(NOT EXISTS "${FOLDER}/${program}")
        message(FATAL_ERROR "${program} is not beside the app in ${FOLDER}")
    endif()
endforeach()
