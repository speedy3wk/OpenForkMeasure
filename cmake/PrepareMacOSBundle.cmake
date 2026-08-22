if(NOT DEFINED BUNDLE_EXECUTABLE)
    message(FATAL_ERROR "BUNDLE_EXECUTABLE is required")
endif()

execute_process(
    COMMAND otool -l "${BUNDLE_EXECUTABLE}"
    OUTPUT_VARIABLE load_commands
    COMMAND_ERROR_IS_FATAL ANY
)

string(REGEX MATCHALL "path [^\n]+ \\(offset" rpath_entries "${load_commands}")
set(has_bundle_framework_rpath FALSE)
foreach(entry IN LISTS rpath_entries)
    string(REGEX REPLACE "^path (.+) \\(offset$" "\\1" rpath "${entry}")
    if(rpath STREQUAL "@executable_path/../Frameworks")
        set(has_bundle_framework_rpath TRUE)
    elseif(rpath MATCHES "^/")
        execute_process(
            COMMAND install_name_tool -delete_rpath "${rpath}" "${BUNDLE_EXECUTABLE}"
            COMMAND_ERROR_IS_FATAL ANY
        )
    endif()
endforeach()

if(NOT has_bundle_framework_rpath)
    execute_process(
        COMMAND install_name_tool -add_rpath "@executable_path/../Frameworks" "${BUNDLE_EXECUTABLE}"
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()
