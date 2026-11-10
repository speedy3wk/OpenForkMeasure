foreach(required BUILD_DIRECTORY INSTALL_PREFIX)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()

find_package(Perl REQUIRED)
find_program(MAKE_EXECUTABLE make REQUIRED)
set(version "3.5.9")
set(archive "${BUILD_DIRECTORY}/openssl-${version}.tar.gz")
set(source "${BUILD_DIRECTORY}/openssl-${version}")
file(MAKE_DIRECTORY "${BUILD_DIRECTORY}")
file(DOWNLOAD
    "https://github.com/openssl/openssl/releases/download/openssl-${version}/openssl-${version}.tar.gz"
    "${archive}"
    EXPECTED_HASH SHA256=603f5602e2eef00d77fbd429d34dcd5822bb301757a1bc9cdb24c670f1eb859a
    TLS_VERIFY ON
    STATUS download_status
)
list(GET download_status 0 download_result)
if(NOT download_result EQUAL 0)
    message(FATAL_ERROR "Cannot download the verified OpenSSL source: ${download_status}")
endif()
if(NOT EXISTS "${source}/Configure")
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${BUILD_DIRECTORY}")
endif()
set(options no-tests "--prefix=${INSTALL_PREFIX}" --libdir=lib)
if(DEFINED OPENSSL_TARGET AND NOT "${OPENSSL_TARGET}" STREQUAL "")
    list(PREPEND options "${OPENSSL_TARGET}")
endif()
if(OPENSSL_STATIC)
    list(APPEND options no-shared)
else()
    list(APPEND options shared)
endif()
if(OPENSSL_TARGET STREQUAL "ios64-xcrun")
    list(APPEND options -miphoneos-version-min=18.0)
elseif(OPENSSL_TARGET STREQUAL "iossimulator-arm64-xcrun")
    list(APPEND options -mios-simulator-version-min=18.0)
endif()
execute_process(
    COMMAND "${PERL_EXECUTABLE}" Configure ${options}
    WORKING_DIRECTORY "${source}"
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${MAKE_EXECUTABLE}" -j4
    WORKING_DIRECTORY "${source}"
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${MAKE_EXECUTABLE}" install_sw
    WORKING_DIRECTORY "${source}"
    COMMAND_ERROR_IS_FATAL ANY
)
file(MAKE_DIRECTORY "${INSTALL_PREFIX}/share/licenses/OpenSSL")
file(COPY_FILE "${source}/LICENSE.txt" "${INSTALL_PREFIX}/share/licenses/OpenSSL/LICENSE.txt")
