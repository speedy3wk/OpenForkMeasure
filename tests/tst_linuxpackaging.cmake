cmake_minimum_required(VERSION 3.24)

find_program(BASH_EXECUTABLE bash REQUIRED)
find_program(PYTHON_EXECUTABLE python3 REQUIRED)
find_program(CP_EXECUTABLE cp REQUIRED)

foreach(helper_directory bin libexec)
    set(root "${TEST_DIRECTORY}/${helper_directory}")
    set(qt "${root}/Qt")
    set(appdir "${root}/AppDir")
    file(REMOVE_RECURSE "${root}")
    file(MAKE_DIRECTORY "${root}/bin" "${root}/build" "${qt}/bin" "${qt}/${helper_directory}"
        "${qt}/lib" "${qt}/qml/QtQuick" "${qt}/plugins/sqldrivers" "${root}/openssl/lib")
    foreach(path build/OpenForkMeasure Qt/lib/libicuuc.so.1 Qt/qml/QtQuick/qmldir
            Qt/plugins/sqldrivers/libqsqlite.so openssl/lib/libssl.so.3 openssl/lib/libcrypto.so.3)
        file(WRITE "${root}/${path}" "fixture ${path}\n")
    endforeach()
    # package-linux.sh compares the OpenSSL version text of the bundled libcrypto.
    file(WRITE "${root}/openssl/lib/libcrypto.so.3" "fixture OpenSSL 3.5.4 30 Sep 2025\n")
    file(WRITE "${qt}/bin/qmake" [=[#!/bin/sh
[ "$1" = -query ] && [ "$2" = QT_INSTALL_LIBEXECS ] || exit 2
printf '%s\n' "$MOCK_QT_LIBEXECS"
]=])
    file(WRITE "${qt}/${helper_directory}/qmlimportscanner" [=[#!/bin/sh
printf '[{"path":"%s/QtQuick"}]\n' "$MOCK_QT_QML"
]=])
    file(WRITE "${root}/bin/cmake" [=[#!/bin/sh
[ "$1" = --install ] && [ "$3" = --prefix ] || exit 2
mkdir -p "$4/bin" "$4/share/applications" "$4/share/icons/hicolor/512x512/apps"
cp "$2/OpenForkMeasure" "$4/bin/"
touch "$4/share/applications/io.github.speedy3wk.OpenForkMeasure.desktop"
touch "$4/share/icons/hicolor/512x512/apps/io.github.speedy3wk.OpenForkMeasure.png"
]=])
    file(CREATE_LINK "${CP_EXECUTABLE}" "${root}/bin/cp" SYMBOLIC)
    execute_process(COMMAND uname -m OUTPUT_VARIABLE arch OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY)
    if(arch STREQUAL "arm64")
        set(arch aarch64)
    endif()
    file(WRITE "${root}/linuxdeploy-${arch}.AppImage" "#!/bin/sh\nexit 0\n")
    file(CHMOD "${qt}/bin/qmake" "${qt}/${helper_directory}/qmlimportscanner" "${root}/bin/cmake"
        "${root}/linuxdeploy-${arch}.AppImage"
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "PATH=${root}/bin:$ENV{PATH}"
        "OFM_QT_PREFIX=${qt}" "MOCK_QT_LIBEXECS=${qt}/${helper_directory}" "MOCK_QT_QML=${qt}/qml"
        "OPENSSL_ROOT_DIR=${root}/openssl" "OFM_LINUXDEPLOY_ROOT=${root}"
        "${BASH_EXECUTABLE}" "${PACKAGE_SCRIPT}" appdir "${root}/build" "${appdir}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${helper_directory} helper deployment failed (${result}):\n${output}\n${error}")
    endif()
    foreach(path usr/qml/QtQuick/qmldir usr/bin/qt.conf usr/lib/libssl.so.3 usr/lib/libcrypto.so.3)
        if(NOT EXISTS "${appdir}/${path}")
            message(FATAL_ERROR "${helper_directory} deployment omitted ${path}")
        endif()
    endforeach()

    file(REMOVE "${qt}/${helper_directory}/qmlimportscanner")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "PATH=${root}/bin:$ENV{PATH}"
        "OFM_QT_PREFIX=${qt}" "MOCK_QT_LIBEXECS=${qt}/${helper_directory}"
        "OFM_LINUXDEPLOY_ROOT=${root}"
        "${BASH_EXECUTABLE}" "${PACKAGE_SCRIPT}" appdir "${root}/build" "${appdir}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(result EQUAL 0 OR NOT error MATCHES "qmlimportscanner was not found")
        message(FATAL_ERROR "Missing scanner was not reported:\n${output}\n${error}")
    endif()
endforeach()
