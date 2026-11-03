if(NOT DEFINED BUNDLE_EXECUTABLE)
    message(FATAL_ERROR "BUNDLE_EXECUTABLE is required")
endif()

get_filename_component(executable_directory "${BUNDLE_EXECUTABLE}" DIRECTORY)
file(REAL_PATH "${executable_directory}" executable_directory)
get_filename_component(contents_directory "${executable_directory}" DIRECTORY)
set(framework_directory "${contents_directory}/Frameworks")

execute_process(
    COMMAND otool -l "${BUNDLE_EXECUTABLE}"
    OUTPUT_VARIABLE load_commands
    COMMAND_ERROR_IS_FATAL ANY
)

string(REGEX MATCHALL "path [^\n]+ \\(offset" rpath_entries "${load_commands}")
list(REMOVE_DUPLICATES rpath_entries)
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

file(GLOB_RECURSE bundle_files LIST_DIRECTORIES FALSE "${contents_directory}/*")
foreach(binary IN LISTS bundle_files)
    if(IS_SYMLINK "${binary}")
        continue()
    endif()
    file(READ "${binary}" magic LIMIT 4 HEX)
    if(NOT magic MATCHES "^(cffaedfe|cefaedfe|feedfacf|feedface|cafebabe|bebafeca|cafebabf|bfbafeca)$")
        continue()
    endif()
    execute_process(
        COMMAND otool -l "${binary}"
        OUTPUT_VARIABLE load_commands
        COMMAND_ERROR_IS_FATAL ANY
    )
    string(REGEX MATCH "cmd LC_ID_DYLIB\n[ \t]+cmdsize [0-9]+\n[ \t]+name ([^\n]+) \\(offset [0-9]+\\)"
        dylib_id_entry "${load_commands}")
    set(dylib_id "${CMAKE_MATCH_1}")
    string(REGEX MATCHALL "path [^\n]+ \\(offset" rpath_entries "${load_commands}")
    list(REMOVE_DUPLICATES rpath_entries)
    foreach(entry IN LISTS rpath_entries)
        string(REGEX REPLACE "^path (.+) \\(offset$" "\\1" rpath "${entry}")
        if(rpath MATCHES "^/")
            execute_process(
                COMMAND install_name_tool -delete_rpath "${rpath}" "${binary}"
                COMMAND_ERROR_IS_FATAL ANY
            )
        endif()
    endforeach()
    execute_process(
        COMMAND otool -L "${binary}"
        OUTPUT_VARIABLE dependencies
        COMMAND_ERROR_IS_FATAL ANY
    )
    string(REGEX MATCHALL "\n\t[^\n]+" dependency_lines "${dependencies}")
    get_filename_component(loader_directory "${binary}" DIRECTORY)
    foreach(line IN LISTS dependency_lines)
        string(REGEX REPLACE "^\n\t(.+) \\(compatibility version .*$" "\\1" dependency "${line}")
        if(dependency STREQUAL dylib_id OR dependency MATCHES "^(/System/Library/|/usr/lib/)")
            continue()
        elseif(dependency MATCHES "^@rpath/")
            string(REPLACE "@rpath/" "${framework_directory}/" resolved "${dependency}")
        elseif(dependency MATCHES "^@loader_path/")
            string(REPLACE "@loader_path/" "${loader_directory}/" resolved "${dependency}")
        elseif(dependency MATCHES "^@executable_path/")
            string(REPLACE "@executable_path/" "${executable_directory}/" resolved "${dependency}")
        else()
            message(FATAL_ERROR "External dependency in ${binary}: ${dependency}")
        endif()
        cmake_path(IS_PREFIX contents_directory "${resolved}" NORMALIZE inside_bundle)
        if(NOT inside_bundle OR NOT EXISTS "${resolved}")
            message(FATAL_ERROR "Unresolved bundle dependency in ${binary}: ${dependency}")
        endif()
        file(REAL_PATH "${resolved}" resolved_real)
        cmake_path(IS_PREFIX contents_directory "${resolved_real}" NORMALIZE inside_bundle)
        if(NOT inside_bundle)
            message(FATAL_ERROR "Dependency symlink escapes the bundle in ${binary}: ${dependency}")
        endif()
    endforeach()
endforeach()
