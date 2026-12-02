set(fixture_bundle "${TEST_DIRECTORY}/Fixture.app")
set(fixture_executable "${fixture_bundle}/Contents/MacOS/fixture")
set(fixture_library "${fixture_bundle}/Contents/Frameworks/libfixture.dylib")
file(MAKE_DIRECTORY "${fixture_bundle}/Contents/MacOS" "${fixture_bundle}/Contents/Frameworks")
file(WRITE "${TEST_DIRECTORY}/library.cpp" "int fixtureValue() { return 0; }\n")
file(WRITE "${TEST_DIRECTORY}/fixture.cpp" "int fixtureValue(); int main() { return fixtureValue(); }\n")
file(WRITE "${TEST_DIRECTORY}/plugin.cpp" "int fixtureValue(); int pluginValue() { return fixtureValue(); }\n")
execute_process(
    COMMAND "${CXX_COMPILER}" "${TEST_DIRECTORY}/library.cpp" -dynamiclib -o "${fixture_library}"
        -Wl,-install_name,@rpath/libfixture.dylib -Wl,-headerpad_max_install_names
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${CXX_COMPILER}" "${TEST_DIRECTORY}/fixture.cpp" "${fixture_library}" -o "${fixture_executable}"
        -Wl,-rpath,@executable_path/../Frameworks
        -Wl,-headerpad_max_install_names
    COMMAND_ERROR_IS_FATAL ANY
)

set(qt_plugin_directory "${TEST_DIRECTORY}/qt-plugins")
set(sql_plugin_directory "${qt_plugin_directory}/sqldrivers")
set(missing_sql_client "${TEST_DIRECTORY}/missing/liboptional-client.dylib")
file(MAKE_DIRECTORY "${sql_plugin_directory}" "${TEST_DIRECTORY}/missing-parent")
execute_process(
    COMMAND "${CXX_COMPILER}" "${TEST_DIRECTORY}/library.cpp" -dynamiclib
        -o "${TEST_DIRECTORY}/liboptional-client.dylib"
        "-Wl,-install_name,${missing_sql_client}"
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${CXX_COMPILER}" "${TEST_DIRECTORY}/plugin.cpp" -dynamiclib
        "${TEST_DIRECTORY}/liboptional-client.dylib"
        -o "${sql_plugin_directory}/libqsqloptional.dylib"
    COMMAND_ERROR_IS_FATAL ANY
)
file(REMOVE "${TEST_DIRECTORY}/liboptional-client.dylib")

function(check_deployment name output exit_code expect_failure)
    set(tool "${TEST_DIRECTORY}/${name}")
    file(WRITE "${tool}" "#!/bin/sh\nprintf '%s\\n' '${output}'\nexit ${exit_code}\n")
    file(CHMOD "${tool}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DMACDEPLOYQT_EXECUTABLE=${tool}"
            "-DBUNDLE_DIRECTORY=${fixture_bundle}"
            "-DBUNDLE_EXECUTABLE=${fixture_executable}"
            "-DQML_DIRECTORY=${TEST_DIRECTORY}"
            "-DQML_IMPORT_DIRECTORY=${TEST_DIRECTORY}"
            "-DQT_LIBRARY_DIRECTORY=${TEST_DIRECTORY}"
            "-DQT_PLUGIN_DIRECTORY=${qt_plugin_directory}"
            -P "${DEPLOY_SCRIPT}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    file(READ "${TEST_DIRECTORY}/macdeployqt.log" log)
    if(expect_failure)
        if(result STREQUAL "0" OR NOT stderr MATCHES "macdeployqt failed \\(${exit_code}\\)")
            message(FATAL_ERROR "${name}: deployment error was not rejected:\n${stdout}\n${stderr}")
        endif()
    elseif(NOT result STREQUAL "0")
        message(FATAL_ERROR "${name}: valid deployment failed:\n${stdout}\n${stderr}")
    endif()
    string(FIND "${log}" "${output}" output_position)
    if(output_position LESS 0)
        message(FATAL_ERROR "${name}: deployment diagnostics were not retained")
    endif()
    file(REMOVE "${tool}" "${TEST_DIRECTORY}/macdeployqt.log")
endfunction()

check_deployment(success "Deployment completed" 0 FALSE)
check_deployment(warning "WARNING: fixture warning" 0 FALSE)
check_deployment(optional-sql-client-not-installed
    "ERROR: no file at ${missing_sql_client}" 0 FALSE)
check_deployment(mixed-optional-sql-error
    "ERROR: no file at ${missing_sql_client};ERROR: unresolved framework" 0 TRUE)
check_deployment(error-exit-zero "ERROR: unresolved framework" 0 TRUE)
check_deployment(error-exit-nonzero "fixture process failure" 1 TRUE)

function(check_bundle expected_error)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DBUNDLE_EXECUTABLE=${fixture_executable}" -P "${PREPARE_SCRIPT}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    if(expected_error)
        if(result STREQUAL "0" OR NOT stderr MATCHES "${expected_error}")
            message(FATAL_ERROR "Invalid bundle was not rejected:\n${stdout}\n${stderr}")
        endif()
    elseif(NOT result STREQUAL "0")
        message(FATAL_ERROR "Valid bundle failed:\n${stdout}\n${stderr}")
    endif()
endfunction()

check_bundle("")
file(RENAME "${fixture_library}" "${TEST_DIRECTORY}/external.dylib")
check_bundle("Unresolved bundle dependency")
file(CREATE_LINK "${TEST_DIRECTORY}/external.dylib" "${fixture_library}" SYMBOLIC)
check_bundle("Dependency symlink escapes the bundle")
file(REMOVE "${fixture_library}")
file(RENAME "${TEST_DIRECTORY}/external.dylib" "${fixture_library}")
execute_process(
    COMMAND install_name_tool -change "@rpath/libfixture.dylib" "${fixture_library}" "${fixture_executable}"
    COMMAND_ERROR_IS_FATAL ANY
)
check_bundle("External dependency")
file(REMOVE "${TEST_DIRECTORY}/fixture.cpp" "${TEST_DIRECTORY}/library.cpp"
    "${TEST_DIRECTORY}/plugin.cpp" "${fixture_executable}" "${fixture_library}")
file(REMOVE_RECURSE "${qt_plugin_directory}" "${TEST_DIRECTORY}/missing-parent")
