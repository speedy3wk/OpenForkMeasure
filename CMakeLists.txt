cmake_minimum_required(VERSION 3.24)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "18.0" CACHE STRING "Minimum iOS version")
    elseif(CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "18.0")
        message(FATAL_ERROR "The current Qt iOS build requires iOS 18 or newer.")
    endif()
endif()

project(OpenForkMeasure VERSION 0.1.0 LANGUAGES CXX)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()

include(GNUInstallDirs)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(APPLE)
    enable_language(OBJCXX)
endif()

option(OPENFORKMEASURE_BUILD_TESTS "Build OpenForkMeasure tests" ON)
option(OPENFORKMEASURE_ENABLE_SANITIZERS "Enable address and undefined behavior sanitizers" OFF)
if(APPLE)
    set(OPENFORKMEASURE_DEFAULT_GRAPHICS_BACKEND METAL)
else()
    set(OPENFORKMEASURE_DEFAULT_GRAPHICS_BACKEND OPENGL)
endif()
set(OPENFORKMEASURE_GRAPHICS_BACKEND "${OPENFORKMEASURE_DEFAULT_GRAPHICS_BACKEND}" CACHE STRING "Graphics backend (OPENGL or METAL)")
set(OPENFORKMEASURE_ASIO_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../asiosdk" CACHE PATH "Optional ASIO SDK root")
set_property(CACHE OPENFORKMEASURE_GRAPHICS_BACKEND PROPERTY STRINGS OPENGL METAL)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options(
    "$<$<COMPILE_LANG_AND_ID:CXX,AppleClang,Clang,GNU>:-Wall;-Wextra>"
    "$<$<COMPILE_LANG_AND_ID:OBJCXX,AppleClang,Clang,GNU>:-Wall;-Wextra>"
    "$<$<COMPILE_LANG_AND_ID:CXX,AppleClang,Clang>:-Wshorten-64-to-32>"
    "$<$<COMPILE_LANG_AND_ID:OBJCXX,AppleClang,Clang>:-Wshorten-64-to-32>"
    "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/W4;/external:anglebrackets;/external:templates-;/external:W0>"
)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(OPENFORKMEASURE_QT_COMPONENTS Core Gui Network Qml Quick QuickControls2 Widgets Sql LinguistTools)
if(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "OPENGL")
    list(APPEND OPENFORKMEASURE_QT_COMPONENTS OpenGL)
endif()
if(ANDROID)
    list(APPEND OPENFORKMEASURE_QT_COMPONENTS CorePrivate)
endif()
set(QT_NO_CREATE_VERSIONLESS_FUNCTIONS OFF)
set(CMAKE_DISABLE_FIND_PACKAGE_Qt6QmlAssetDownloaderPrivate TRUE)
set(QT_NO_QTPATHS_DEPLOYMENT_WARNING ON)
find_package(Qt6 6.12 REQUIRED COMPONENTS ${OPENFORKMEASURE_QT_COMPONENTS})
set(OPENFORKMEASURE_OPENSSL_COMPONENTS Crypto)
if(ANDROID)
    list(APPEND OPENFORKMEASURE_OPENSSL_COMPONENTS SSL)
endif()
if(ANDROID AND DEFINED ENV{OFM_OPENSSL_ANDROID_ROOT})
    list(APPEND CMAKE_FIND_ROOT_PATH "$ENV{OFM_OPENSSL_ANDROID_ROOT}")
endif()
find_package(OpenSSL 3.5 REQUIRED COMPONENTS ${OPENFORKMEASURE_OPENSSL_COMPONENTS})
file(REAL_PATH "${OPENSSL_INCLUDE_DIR}/openssl" OPENFORKMEASURE_OPENSSL_HEADERS)
get_filename_component(OPENFORKMEASURE_OPENSSL_PREFIX "${OPENFORKMEASURE_OPENSSL_HEADERS}" DIRECTORY)
get_filename_component(OPENFORKMEASURE_OPENSSL_PREFIX "${OPENFORKMEASURE_OPENSSL_PREFIX}" DIRECTORY)
unset(OPENFORKMEASURE_OPENSSL_LICENSE CACHE)
find_file(OPENFORKMEASURE_OPENSSL_LICENSE
    NAMES LICENSE.txt copyright LICENSE
    HINTS "${OPENSSL_ROOT_DIR}" "${OPENFORKMEASURE_OPENSSL_PREFIX}"
    PATH_SUFFIXES share/licenses/OpenSSL share/doc/openssl share/openssl
    NO_DEFAULT_PATH
    CMAKE_FIND_ROOT_PATH_BOTH
    REQUIRED
)
qt_standard_project_setup(REQUIRES 6.12)
set(QT_QML_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/qml")

file(GLOB_RECURSE OPENFORKMEASURE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.mm"
)

list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/audio/plugins/(alsa|androidoboe|asioplugin|audiosession|coreaudio|wasapi)\\.(cpp|mm)$")
list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/src/main\\.cpp$")
list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/worker/(androidservice|iosworker)\\.cpp$")
list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/chart/(metal|opengl)/")
list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/common/(macosmenu|ioswindowinsets)\\.mm$")

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86)$")
    list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/math/ssemath\\.cpp$")
endif()

if(APPLE AND NOT IOS)
    list(APPEND OPENFORKMEASURE_SOURCES src/audio/plugins/coreaudio.cpp src/common/macosmenu.mm)
elseif(IOS)
    list(APPEND OPENFORKMEASURE_SOURCES
        src/audio/plugins/audiosession.mm
        src/common/ioswindowinsets.mm
        src/worker/iosworker.cpp
    )
elseif(WIN32)
    list(APPEND OPENFORKMEASURE_SOURCES src/audio/plugins/wasapi.cpp)
    if(EXISTS "${OPENFORKMEASURE_ASIO_SDK_ROOT}/common/asio.cpp")
        list(APPEND OPENFORKMEASURE_SOURCES
            src/audio/plugins/asioplugin.cpp
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/common/asio.cpp"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host/asiodrivers.cpp"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host/pc/asiolist.cpp"
        )
        # The SDK uses narrow Win32 APIs, while Qt defines UNICODE.
        set_source_files_properties(
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/common/asio.cpp"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host/asiodrivers.cpp"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host/pc/asiolist.cpp"
            PROPERTIES COMPILE_OPTIONS
            "$<IF:$<CXX_COMPILER_ID:MSVC>,/UUNICODE;/U_UNICODE;/w,-UUNICODE;-U_UNICODE;-w>"
        )
        set(OPENFORKMEASURE_USE_ASIO ON)
    endif()
elseif(ANDROID)
    if(NOT DEFINED ANDROID_PLATFORM_LEVEL OR ANDROID_PLATFORM_LEVEL VERSION_LESS 29)
        message(FATAL_ERROR "The Android audio backend requires Android 10 (API 29) or newer.")
    endif()
    list(APPEND OPENFORKMEASURE_SOURCES
        src/audio/plugins/androidoboe.cpp
        src/worker/androidservice.cpp
    )
elseif(UNIX)
    list(APPEND OPENFORKMEASURE_SOURCES src/audio/plugins/alsa.cpp)
endif()

if(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "OPENGL")
    file(GLOB OPENFORKMEASURE_GRAPHICS_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/opengl/*.cpp"
    )
    list(APPEND OPENFORKMEASURE_SOURCES ${OPENFORKMEASURE_GRAPHICS_SOURCES})
    set(OPENFORKMEASURE_GRAPHICS_DEFINE GRAPH_OPENGL)
    set(OPENFORKMEASURE_GRAPHICS_DIRECTORY opengl)
elseif(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "METAL" AND APPLE)
    file(GLOB OPENFORKMEASURE_GRAPHICS_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/metal/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/metal/*.mm"
    )
    list(APPEND OPENFORKMEASURE_SOURCES ${OPENFORKMEASURE_GRAPHICS_SOURCES})
    set(OPENFORKMEASURE_GRAPHICS_DEFINE GRAPH_METAL)
    set(OPENFORKMEASURE_GRAPHICS_DIRECTORY metal)
else()
    message(FATAL_ERROR "Unsupported graphics backend: ${OPENFORKMEASURE_GRAPHICS_BACKEND}")
endif()

qt_add_library(OpenForkMeasureCore STATIC ${OPENFORKMEASURE_SOURCES} src/math/bessellpf.h)
qt_add_qml_module(OpenForkMeasureCore
    URI OpenForkMeasure
    SOURCES
        src/chart/plot.h
        src/chart/xyplot.h
        src/chart/frequencybasedplot.h
        src/chart/spectrogramplot.h
        src/chart/coherenceplot.h
        src/chart/crestfactorplot.h
        src/chart/groupdelayplot.h
        src/chart/impulseplot.h
        src/chart/levelobject.h
        src/chart/levelplot.h
        src/chart/magnitudeplot.h
        src/chart/nyquistplot.h
        src/chart/phasedelayplot.h
        src/chart/phaseplot.h
        src/chart/rtaplot.h
        src/chart/stepplot.h
        src/chart/timelineplot.h
        src/common/clockformat.h
        src/common/formatter.h
        src/common/qmlservices.h
        src/common/recentfilesmodel.h
        src/common/shortcutregistry.h
        src/generator/autoshotstatemachine.h
        src/generator/channelmodel.h
        src/control/host.h
        src/workspace/workspacevalues.h
        src/meta/metainput.h
        src/model/metertablemodel.h
        src/abstract/source.h
        src/remote/item.h
        src/source/equalizer.h
        src/source/filtersource.h
        src/source/group.h
        src/source/inputsource.h
        src/source/sourcewindowing.h
        src/source/standardline.h
        src/source/stored.h
        src/source/union.h
)

target_include_directories(OpenForkMeasureCore PUBLIC
    src
    src/control
    src/meta
    src/chart
    src/common
    src/remote
    src/generator
    src/workspace
    src/source
    src/model
    src/audio
    src/shared
    "src/chart/${OPENFORKMEASURE_GRAPHICS_DIRECTORY}"
)

target_compile_definitions(OpenForkMeasureCore PUBLIC
    APP_GIT_VERSION="${PROJECT_VERSION}-dev"
    QT_MESSAGELOGCONTEXT
    ${OPENFORKMEASURE_GRAPHICS_DEFINE}
)

target_link_libraries(OpenForkMeasureCore PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Widgets
    Qt6::Sql
    OpenSSL::Crypto
)

add_subdirectory(qml)

set(OPENFORKMEASURE_RESOURCES
    audio/noises.qrc
    fonts/fonts.qrc
    images.qrc
    shaders/shaders.qrc
    src/report/templates.qrc
    src/report/layouts.qrc
    src/assessment/profiles/catalog.qrc
)

include(cmake/ReportTranslations.cmake)

qt_add_executable(OpenForkMeasure MACOSX_BUNDLE src/main.cpp ${OPENFORKMEASURE_RESOURCES})
openforkmeasure_add_report_translations(OpenForkMeasure)
set_target_properties(OpenForkMeasure PROPERTIES OUTPUT_NAME OpenForkMeasure)
if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.5"
        AND CMAKE_GENERATOR MATCHES "Ninja"
        AND UNIX AND NOT APPLE AND NOT ANDROID)
    # CMake 4.5's Ninja generator rejects install-time RPATH relinking on Linux
    # even for ELF targets. Use the install RPATH while linking this target.
    set_target_properties(OpenForkMeasure PROPERTIES BUILD_WITH_INSTALL_RPATH ON)
endif()
target_link_libraries(OpenForkMeasure PRIVATE OpenForkMeasureQmlPlugins)

if(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "OPENGL")
    target_link_libraries(OpenForkMeasureCore PUBLIC Qt6::OpenGL)
endif()

if(ANDROID)
    if(NOT OPENSSL_CRYPTO_LIBRARY MATCHES "\\.so$" OR NOT OPENSSL_SSL_LIBRARY MATCHES "\\.so$")
        message(FATAL_ERROR "Android deployment requires shared OpenSSL crypto and SSL libraries.")
    endif()
    if(NOT CMAKE_READELF)
        message(FATAL_ERROR "Android OpenSSL deployment requires the NDK's llvm-readelf.")
    endif()
    function(openforkmeasure_android_dynamic_section library output)
        execute_process(
            COMMAND "${CMAKE_READELF}" --dynamic "${library}"
            RESULT_VARIABLE result OUTPUT_VARIABLE dynamic ERROR_VARIABLE error
        )
        if(NOT result STREQUAL "0")
            message(FATAL_ERROR "Cannot inspect Android library ${library}: ${error}")
        endif()
        set("${output}" "${dynamic}" PARENT_SCOPE)
    endfunction()
    foreach(library crypto ssl)
        string(TOUPPER "${library}" component)
        get_filename_component(directory "${OPENSSL_${component}_LIBRARY}" DIRECTORY)
        set(android_${library} "${directory}/lib${library}_3.so")
        if(NOT EXISTS "${android_${library}}")
            message(FATAL_ERROR "Android requires lib${library}_3.so alongside the selected OpenSSL library; see docs/BUILD_AND_PERFORMANCE.md.")
        endif()
        file(SHA256 "${OPENSSL_${component}_LIBRARY}" linked_hash)
        file(SHA256 "${android_${library}}" packaged_hash)
        if(NOT linked_hash STREQUAL packaged_hash)
            message(FATAL_ERROR "The linked and packaged Android OpenSSL ${library} libraries differ.")
        endif()
        openforkmeasure_android_dynamic_section("${android_${library}}" dynamic)
        if(NOT dynamic MATCHES "SONAME[^\n]*\\[lib${library}_3\\.so\\]")
            message(FATAL_ERROR "Android lib${library}_3.so must have the matching ELF SONAME.")
        endif()
        if(dynamic MATCHES "NEEDED[^\n]*\\[lib(crypto|ssl)\\.so\\]")
            message(FATAL_ERROR "Android lib${library}_3.so depends on an unsuffixed OpenSSL library.")
        endif()
        if(library STREQUAL "ssl" AND NOT dynamic MATCHES "NEEDED[^\n]*\\[libcrypto_3\\.so\\]")
            message(FATAL_ERROR "Android libssl_3.so must depend on libcrypto_3.so.")
        endif()
    endforeach()
    foreach(target Qt6::Core Qt6::Network Qt6::QTlsBackendOpenSSLPlugin)
        if(NOT TARGET "${target}")
            continue()
        endif()
        get_target_property(configurations "${target}" IMPORTED_CONFIGURATIONS)
        foreach(configuration IN LISTS configurations)
            get_target_property(library "${target}" "IMPORTED_LOCATION_${configuration}")
            if(library AND EXISTS "${library}")
                openforkmeasure_android_dynamic_section("${library}" dynamic)
                if(dynamic MATCHES "NEEDED[^\n]*\\[lib(crypto|ssl)\\.so\\]")
                    message(FATAL_ERROR "${target} links to unsuffixed Android OpenSSL libraries. Rebuild Qt against libcrypto_3.so and libssl_3.so; see docs/BUILD_AND_PERFORMANCE.md.")
                endif()
            endif()
        endforeach()
    endforeach()
    include(FetchContent)
    FetchContent_Declare(openforkmeasure_oboe
        URL https://codeload.github.com/google/oboe/tar.gz/refs/tags/1.11.0
        URL_HASH SHA256=0ccf2110640a2b4489f1c93a404f2978656b434d8c5dc9cb6258f9cc95c79b15
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(openforkmeasure_oboe)
    # Third-party code: keep the project warning policy scoped to our sources.
    target_compile_options(oboe PRIVATE -w)
    target_link_libraries(OpenForkMeasureCore PUBLIC oboe Qt6::CorePrivate)
    set_target_properties(OpenForkMeasure PROPERTIES
        QT_ANDROID_PACKAGE_NAME "io.github.speedy3wk.openforkmeasure"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_MIN_SDK_VERSION "${ANDROID_PLATFORM_LEVEL}"
        QT_ANDROID_EXTRA_LIBS "${android_crypto};${android_ssl}"
    )
    get_filename_component(OPENFORKMEASURE_OPENSSL_LICENSE_DIR "${OPENFORKMEASURE_OPENSSL_LICENSE}" DIRECTORY)
    qt_add_resources(OpenForkMeasure "openssl_license"
        PREFIX "/licenses/OpenSSL"
        BASE "${OPENFORKMEASURE_OPENSSL_LICENSE_DIR}"
        FILES "${OPENFORKMEASURE_OPENSSL_LICENSE}"
    )
    qt_add_resources(OpenForkMeasure "oboe_license"
        PREFIX "/licenses/Oboe"
        BASE "${openforkmeasure_oboe_SOURCE_DIR}"
        FILES "${openforkmeasure_oboe_SOURCE_DIR}/LICENSE"
    )
endif()

if(APPLE)
    if(IOS)
        set(OPENFORKMEASURE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.ios.plist")
    else()
        set(OPENFORKMEASURE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist")
    endif()
    set(OPENFORKMEASURE_BUNDLE_IDENTIFIER "io.github.speedy3wk.OpenForkMeasure" CACHE STRING "Apple bundle identifier")
    set_target_properties(OpenForkMeasure PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${OPENFORKMEASURE_INFO_PLIST}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${OPENFORKMEASURE_BUNDLE_IDENTIFIER}"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${OPENFORKMEASURE_BUNDLE_IDENTIFIER}"
        MACOSX_BUNDLE_ICON_FILE openforkmeasure.icns
    )
    target_sources(OpenForkMeasure PRIVATE icons/openforkmeasure.icns info.entitlements)
    target_sources(OpenForkMeasure PRIVATE "${OPENFORKMEASURE_OPENSSL_LICENSE}")
    set_source_files_properties("${OPENFORKMEASURE_OPENSSL_LICENSE}"
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources/licenses/OpenSSL)
    target_sources(OpenForkMeasure PRIVATE fonts/Roboto/LICENSE.txt)
    set_source_files_properties(fonts/Roboto/LICENSE.txt
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources/licenses/Roboto)
    set_source_files_properties(icons/openforkmeasure.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()

if(APPLE AND NOT IOS)
    target_link_libraries(OpenForkMeasureCore PUBLIC
        "-framework AudioToolbox"
        "-framework CoreAudio"
        "-framework CoreFoundation"
    )

    get_target_property(OPENFORKMEASURE_QMAKE_EXECUTABLE Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(OPENFORKMEASURE_QT_BIN_DIR "${OPENFORKMEASURE_QMAKE_EXECUTABLE}" DIRECTORY)
    find_program(OPENFORKMEASURE_MACDEPLOYQT_EXECUTABLE macdeployqt
        HINTS "${OPENFORKMEASURE_QT_BIN_DIR}"
        NO_DEFAULT_PATH
        REQUIRED
    )
    execute_process(
        COMMAND "${OPENFORKMEASURE_QMAKE_EXECUTABLE}" -query QT_INSTALL_LIBS
        OUTPUT_VARIABLE OPENFORKMEASURE_QT_LIB_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )
    execute_process(
        COMMAND "${OPENFORKMEASURE_QMAKE_EXECUTABLE}" -query QT_INSTALL_PLUGINS
        OUTPUT_VARIABLE OPENFORKMEASURE_QT_PLUGIN_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )
    set(OPENFORKMEASURE_DEPLOY_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/deploy")
    set(OPENFORKMEASURE_DEPLOY_BUNDLE "${OPENFORKMEASURE_DEPLOY_DIRECTORY}/OpenForkMeasure.app")
    set(OPENFORKMEASURE_DEPLOY_ARCHIVE "${OPENFORKMEASURE_DEPLOY_DIRECTORY}/OpenForkMeasure-macOS.zip")
    add_custom_target(OpenForkMeasureDeploy
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${OPENFORKMEASURE_DEPLOY_BUNDLE}"
        COMMAND "${CMAKE_COMMAND}" -E rm -f "${OPENFORKMEASURE_DEPLOY_ARCHIVE}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${OPENFORKMEASURE_DEPLOY_DIRECTORY}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "$<TARGET_BUNDLE_DIR:OpenForkMeasure>"
            "${OPENFORKMEASURE_DEPLOY_BUNDLE}"
        COMMAND "${CMAKE_COMMAND}"
            "-DMACDEPLOYQT_EXECUTABLE=${OPENFORKMEASURE_MACDEPLOYQT_EXECUTABLE}"
            "-DBUNDLE_DIRECTORY=${OPENFORKMEASURE_DEPLOY_BUNDLE}"
            "-DBUNDLE_EXECUTABLE=${OPENFORKMEASURE_DEPLOY_BUNDLE}/Contents/MacOS/OpenForkMeasure"
            "-DQML_DIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/qml"
            "-DQML_IMPORT_DIRECTORY=${QT_QML_OUTPUT_DIRECTORY}"
            "-DQT_LIBRARY_DIRECTORY=${OPENFORKMEASURE_QT_LIB_DIR}"
            "-DQT_PLUGIN_DIRECTORY=${OPENFORKMEASURE_QT_PLUGIN_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeployMacOSBundle.cmake"
        COMMAND "${CMAKE_COMMAND}"
            "-DBUNDLE_EXECUTABLE=${OPENFORKMEASURE_DEPLOY_BUNDLE}/Contents/MacOS/OpenForkMeasure"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PrepareMacOSBundle.cmake"
        COMMAND codesign --force --deep --sign - "${OPENFORKMEASURE_DEPLOY_BUNDLE}"
        COMMAND codesign --verify --deep --strict "${OPENFORKMEASURE_DEPLOY_BUNDLE}"
        COMMAND /usr/bin/ditto -c -k --sequesterRsrc --keepParent
            "${OPENFORKMEASURE_DEPLOY_BUNDLE}"
            "${OPENFORKMEASURE_DEPLOY_ARCHIVE}"
        DEPENDS OpenForkMeasure
        COMMENT "Creating self-contained macOS application bundle and archive"
        VERBATIM
    )
elseif(IOS)
    target_link_libraries(OpenForkMeasureCore PUBLIC "-framework AVFoundation" "-framework UniformTypeIdentifiers")
    target_sources(OpenForkMeasure PRIVATE icons/Assets.xcassets)
    set_source_files_properties(icons/Assets.xcassets PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(OpenForkMeasure PROPERTIES
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}"
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    )
endif()

if(WIN32)
    target_sources(OpenForkMeasure PRIVATE icons/openforkmeasure.rc)
    target_link_libraries(OpenForkMeasureCore PUBLIC ole32 avrt ksuser advapi32)
    if(OPENFORKMEASURE_USE_ASIO)
        target_compile_definitions(OpenForkMeasureCore PUBLIC USE_ASIO)
        target_include_directories(OpenForkMeasureCore PUBLIC
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/common"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host/pc"
        )
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        get_target_property(OPENFORKMEASURE_QMAKE_EXECUTABLE Qt6::qmake IMPORTED_LOCATION)
        get_filename_component(OPENFORKMEASURE_QT_BIN_DIR "${OPENFORKMEASURE_QMAKE_EXECUTABLE}" DIRECTORY)
        find_program(OPENFORKMEASURE_WINDEPLOYQT_EXECUTABLE windeployqt
            HINTS
                "$ENV{OFM_QT_PREFIX}/bin"
                "${OPENFORKMEASURE_QT_BIN_DIR}"
                "$ENV{OFM_QT_HOST_ROOT}/bin"
            NO_DEFAULT_PATH
            REQUIRED
        )
        find_file(OPENFORKMEASURE_OPENSSL_CRYPTO_DLL
            NAMES libcrypto-3-arm64.dll libcrypto-3-x64.dll
            HINTS "${OPENSSL_ROOT_DIR}/bin"
            NO_DEFAULT_PATH
            REQUIRED
        )
        find_file(OPENFORKMEASURE_OPENSSL_SSL_DLL
            NAMES libssl-3-arm64.dll libssl-3-x64.dll
            HINTS "${OPENSSL_ROOT_DIR}/bin"
            NO_DEFAULT_PATH
            REQUIRED
        )
        add_custom_command(TARGET OpenForkMeasure POST_BUILD
            COMMAND "${OPENFORKMEASURE_WINDEPLOYQT_EXECUTABLE}"
                --release
                --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/qml"
                "$<TARGET_FILE:OpenForkMeasure>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${OPENFORKMEASURE_OPENSSL_CRYPTO_DLL}"
                "${OPENFORKMEASURE_OPENSSL_SSL_DLL}"
                "$<TARGET_FILE_DIR:OpenForkMeasure>"
            COMMENT "Deploying native Windows runtime dependencies"
            VERBATIM
        )
    endif()
endif()

if(UNIX AND NOT APPLE AND NOT ANDROID)
    find_package(ALSA REQUIRED)
    target_link_libraries(OpenForkMeasureCore PUBLIC ALSA::ALSA)
endif()

if(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "METAL")
    find_program(XCRUN_EXECUTABLE xcrun REQUIRED)
    if(IOS)
        set(OPENFORKMEASURE_METAL_SDK iphoneos)
        set(OPENFORKMEASURE_METAL_TARGET "-mios-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
        set(OPENFORKMEASURE_METAL_STANDARD ios-metal2.0)
    else()
        set(OPENFORKMEASURE_METAL_SDK macosx)
        set(OPENFORKMEASURE_METAL_TARGET -mmacosx-version-min=14.0)
        set(OPENFORKMEASURE_METAL_STANDARD macos-metal2.0)
    endif()

    set(OPENFORKMEASURE_METAL_AIR "${CMAKE_CURRENT_BINARY_DIR}/shaders.air")
    set(OPENFORKMEASURE_METAL_LIBRARY "${CMAKE_CURRENT_BINARY_DIR}/lib.metallib")
    if(IOS)
        set(OPENFORKMEASURE_METAL_RESOURCE_DIR "$<TARGET_BUNDLE_CONTENT_DIR:OpenForkMeasure>")
    else()
        set(OPENFORKMEASURE_METAL_RESOURCE_DIR "$<TARGET_BUNDLE_CONTENT_DIR:OpenForkMeasure>/Resources")
    endif()
    add_custom_command(
        OUTPUT "${OPENFORKMEASURE_METAL_LIBRARY}"
        COMMAND "${XCRUN_EXECUTABLE}" -sdk "${OPENFORKMEASURE_METAL_SDK}" metal
            "${OPENFORKMEASURE_METAL_TARGET}" "-std=${OPENFORKMEASURE_METAL_STANDARD}"
            -c "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/metal/shaders.metal"
            -o "${OPENFORKMEASURE_METAL_AIR}"
        COMMAND "${XCRUN_EXECUTABLE}" -sdk "${OPENFORKMEASURE_METAL_SDK}" metallib
            "${OPENFORKMEASURE_METAL_AIR}" -o "${OPENFORKMEASURE_METAL_LIBRARY}"
        DEPENDS src/chart/metal/shaders.metal
        VERBATIM
    )
    add_custom_target(OpenForkMeasureMetalShaders DEPENDS "${OPENFORKMEASURE_METAL_LIBRARY}")
    add_dependencies(OpenForkMeasure OpenForkMeasureMetalShaders)
    add_custom_command(TARGET OpenForkMeasure POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${OPENFORKMEASURE_METAL_RESOURCE_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${OPENFORKMEASURE_METAL_LIBRARY}"
            "${OPENFORKMEASURE_METAL_RESOURCE_DIR}/lib.metallib"
    )
endif()

if(OPENFORKMEASURE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "AppleClang|Clang|GNU")
    target_compile_options(OpenForkMeasureCore PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(OpenForkMeasureCore PUBLIC -fsanitize=address,undefined)
endif()

if(OPENFORKMEASURE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS OpenForkMeasure
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES "${OPENFORKMEASURE_OPENSSL_LICENSE}"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/OpenForkMeasure/OpenSSL")
install(FILES fonts/Roboto/LICENSE.txt
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/OpenForkMeasure/Roboto")

if(UNIX AND NOT APPLE AND NOT ANDROID)
    set(OPENFORKMEASURE_DESKTOP_ID io.github.speedy3wk.OpenForkMeasure)
    install(FILES OpenForkMeasure.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
        RENAME "${OPENFORKMEASURE_DESKTOP_ID}.desktop")
    install(FILES icons/openforkmeasure.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps
        RENAME "${OPENFORKMEASURE_DESKTOP_ID}.png")
    install(FILES flatpak/io.github.speedy3wk.OpenForkMeasure.metainfo.xml
        DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
endif()
