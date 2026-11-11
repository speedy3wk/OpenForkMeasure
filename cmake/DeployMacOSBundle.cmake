foreach(required MACDEPLOYQT_EXECUTABLE BUNDLE_DIRECTORY BUNDLE_EXECUTABLE QML_DIRECTORY QML_IMPORT_DIRECTORY QT_LIBRARY_DIRECTORY)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()

# macdeployqt only carries *used* framework rpaths into its later plugin scans.
# Homebrew's absolute Qt install names otherwise lose the shared library directory.
execute_process(
    COMMAND otool -l "${BUNDLE_EXECUTABLE}"
    OUTPUT_VARIABLE load_commands
    COMMAND_ERROR_IS_FATAL ANY
)
string(FIND "${load_commands}" "path ${QT_LIBRARY_DIRECTORY} (offset" qt_rpath_position)
if(qt_rpath_position LESS 0)
    execute_process(
        COMMAND install_name_tool -add_rpath "${QT_LIBRARY_DIRECTORY}" "${BUNDLE_EXECUTABLE}"
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()
execute_process(
    COMMAND otool -L "${BUNDLE_EXECUTABLE}"
    OUTPUT_VARIABLE dependencies
    COMMAND_ERROR_IS_FATAL ANY
)
string(REGEX MATCHALL "\n\t/[^\n]+\\.framework/[^\n]+ \\(compatibility version [^\n]+"
    qt_dependencies "${dependencies}")
foreach(line IN LISTS qt_dependencies)
    string(REGEX REPLACE "^\n\t(.+) \\(compatibility version .*$" "\\1" dependency "${line}")
    string(REGEX REPLACE "^.*/([^/]+\\.framework/.*)$" "\\1" framework_path "${dependency}")
    set(qt_framework "${QT_LIBRARY_DIRECTORY}/${framework_path}")
    if(NOT EXISTS "${qt_framework}")
        continue()
    endif()
    file(REAL_PATH "${dependency}" dependency_real)
    file(REAL_PATH "${qt_framework}" qt_framework_real)
    if(dependency_real STREQUAL qt_framework_real)
        execute_process(
            COMMAND install_name_tool -change "${dependency}" "@rpath/${framework_path}" "${BUNDLE_EXECUTABLE}"
            COMMAND_ERROR_IS_FATAL ANY
        )
    endif()
endforeach()

execute_process(
    COMMAND "${MACDEPLOYQT_EXECUTABLE}" "${BUNDLE_DIRECTORY}"
        "-qmldir=${QML_DIRECTORY}"
        "-qmlimport=${QML_IMPORT_DIRECTORY}"
        "-libpath=${QT_LIBRARY_DIRECTORY}"
        -always-overwrite -no-codesign
    RESULT_VARIABLE deploy_result
    OUTPUT_VARIABLE deploy_output
    ERROR_VARIABLE deploy_errors
)
set(deploy_log "${deploy_output}\n${deploy_errors}")
get_filename_component(deploy_directory "${BUNDLE_DIRECTORY}" DIRECTORY)
file(WRITE "${deploy_directory}/macdeployqt.log" "${deploy_log}")
if(NOT deploy_result STREQUAL "0" OR deploy_log MATCHES "ERROR:")
    message(FATAL_ERROR "macdeployqt failed (${deploy_result}):\n${deploy_log}")
endif()
if(NOT deploy_log STREQUAL "\n")
    message(STATUS "${deploy_log}")
endif()
