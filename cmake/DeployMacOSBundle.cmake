foreach(required MACDEPLOYQT_EXECUTABLE BUNDLE_DIRECTORY BUNDLE_EXECUTABLE QML_DIRECTORY QML_IMPORT_DIRECTORY QT_LIBRARY_DIRECTORY QT_PLUGIN_DIRECTORY)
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
        -always-overwrite -no-codesign -appstore-compliant
    RESULT_VARIABLE deploy_result
    OUTPUT_VARIABLE deploy_output
    ERROR_VARIABLE deploy_errors
)
set(deploy_log "${deploy_output}\n${deploy_errors}")
get_filename_component(deploy_directory "${BUNDLE_DIRECTORY}" DIRECTORY)
file(WRITE "${deploy_directory}/macdeployqt.log" "${deploy_log}")

# The application only uses Qt's SQLite SQL driver. macdeployqt still probes
# every optional SQL driver in the Qt installation and reports missing external
# client libraries for drivers that will not be shipped.
set(missing_optional_sql_dependencies "")
file(GLOB optional_sql_plugins LIST_DIRECTORIES FALSE
    "${QT_PLUGIN_DIRECTORY}/sqldrivers/libqsql*.dylib")
foreach(plugin IN LISTS optional_sql_plugins)
    get_filename_component(plugin_name "${plugin}" NAME)
    if(plugin_name STREQUAL "libqsqlite.dylib")
        continue()
    endif()

    execute_process(
        COMMAND otool -L "${plugin}"
        RESULT_VARIABLE plugin_otool_result
        OUTPUT_VARIABLE plugin_dependencies
        ERROR_QUIET
    )
    if(NOT plugin_otool_result STREQUAL "0")
        continue()
    endif()

    string(REGEX MATCHALL "\n\t/[^\n]+ \\(compatibility version [^\n]+"
        absolute_dependency_lines "${plugin_dependencies}")
    foreach(line IN LISTS absolute_dependency_lines)
        string(REGEX REPLACE "^\n\t(.+) \\(compatibility version .*$" "\\1"
            dependency "${line}")
        if(NOT EXISTS "${dependency}")
            list(APPEND missing_optional_sql_dependencies "${dependency}")
        endif()
    endforeach()
endforeach()
list(REMOVE_DUPLICATES missing_optional_sql_dependencies)

file(GLOB deployed_sql_plugins LIST_DIRECTORIES FALSE
    "${BUNDLE_DIRECTORY}/Contents/PlugIns/sqldrivers/libqsql*.dylib")
foreach(plugin IN LISTS deployed_sql_plugins)
    get_filename_component(plugin_name "${plugin}" NAME)
    if(NOT plugin_name STREQUAL "libqsqlite.dylib")
        file(REMOVE "${plugin}")
    endif()
endforeach()

set(unexpected_deploy_errors "")
string(REPLACE "\n" ";" deploy_log_lines "${deploy_log}")
foreach(line IN LISTS deploy_log_lines)
    if(NOT line MATCHES "^ERROR:")
        continue()
    endif()

    set(matches_optional_sql_dependency FALSE)
    foreach(dependency IN LISTS missing_optional_sql_dependencies)
        string(FIND "${line}" "${dependency}" dependency_position)
        if(dependency_position GREATER_EQUAL 0)
            set(matches_optional_sql_dependency TRUE)
            break()
        endif()
    endforeach()
    if(NOT matches_optional_sql_dependency)
        list(APPEND unexpected_deploy_errors "${line}")
    endif()
endforeach()

if(NOT deploy_result STREQUAL "0" OR unexpected_deploy_errors)
    message(FATAL_ERROR "macdeployqt failed (${deploy_result}):\n${deploy_log}")
endif()
if(NOT deploy_log STREQUAL "\n")
    message(STATUS "${deploy_log}")
endif()
