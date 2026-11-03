file(MAKE_DIRECTORY "${TEST_DIRECTORY}")
file(WRITE "${TEST_DIRECTORY}/fixture.cpp" "int main() { return 0; }\n")
execute_process(
    COMMAND "${CXX_COMPILER}" "${TEST_DIRECTORY}/fixture.cpp" -o "${TEST_DIRECTORY}/fixture"
        -Wl,-headerpad_max_install_names
    COMMAND_ERROR_IS_FATAL ANY
)

function(check_deployment name output exit_code expect_failure)
    set(tool "${TEST_DIRECTORY}/${name}")
    file(WRITE "${tool}" "#!/bin/sh\nprintf '%s\\n' '${output}'\nexit ${exit_code}\n")
    file(CHMOD "${tool}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DMACDEPLOYQT_EXECUTABLE=${tool}"
            "-DBUNDLE_DIRECTORY=${TEST_DIRECTORY}/Fixture.app"
            "-DBUNDLE_EXECUTABLE=${TEST_DIRECTORY}/fixture"
            "-DQML_DIRECTORY=${TEST_DIRECTORY}"
            "-DQT_LIBRARY_DIRECTORY=${TEST_DIRECTORY}"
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
check_deployment(error-exit-zero "ERROR: unresolved framework" 0 TRUE)
check_deployment(error-exit-nonzero "fixture process failure" 1 TRUE)
file(REMOVE "${TEST_DIRECTORY}/fixture.cpp" "${TEST_DIRECTORY}/fixture")
