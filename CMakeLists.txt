cmake_minimum_required(VERSION 3.24)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "18.0" CACHE STRING "Minimum iOS version")
    elseif(CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "18.0")
        message(FATAL_ERROR "The current Qt iOS build requires iOS 18 or newer.")
    endif()
endif()

project(OpenForkMeasure VERSION 0.1.0 LANGUAGES CXX)

if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()

include(GNUInstallDirs)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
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
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(OPENFORKMEASURE_QT_COMPONENTS Core Gui Network Qml Quick QuickControls2 Widgets Sql)
if(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "OPENGL")
    list(APPEND OPENFORKMEASURE_QT_COMPONENTS OpenGL)
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS ${OPENFORKMEASURE_QT_COMPONENTS})
find_package(OpenSSL 3.5 REQUIRED COMPONENTS Crypto)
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
qt_standard_project_setup(REQUIRES 6.8)

file(GLOB_RECURSE OPENFORKMEASURE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.mm"
)

list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/audio/plugins/(alsa|asioplugin|audiosession|coreaudio|wasapi)\\.(cpp|mm)$")
list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/chart/(metal|opengl)/")
list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/filesystem/plugins/iosdialogplugin\\.mm$")

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86)$")
    list(FILTER OPENFORKMEASURE_SOURCES EXCLUDE REGEX "/math/ssemath\\.cpp$")
endif()

if(APPLE AND NOT IOS)
    list(APPEND OPENFORKMEASURE_SOURCES src/audio/plugins/coreaudio.cpp)
elseif(IOS)
    list(APPEND OPENFORKMEASURE_SOURCES
        src/audio/plugins/audiosession.mm
        src/filesystem/plugins/iosdialogplugin.mm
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
        set(OPENFORKMEASURE_USE_ASIO ON)
    endif()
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

set(OPENFORKMEASURE_TARGET_SOURCES
    ${OPENFORKMEASURE_SOURCES}
    src/math/bessellpf.h
    qml.qrc
    audio/noises.qrc
    fonts/fonts.qrc
    images.qrc
    shaders/shaders.qrc
    src/measurement/report/templates.qrc
    src/measurement/profiles/catalog.qrc
)

qt_add_executable(OpenForkMeasure MACOSX_BUNDLE ${OPENFORKMEASURE_TARGET_SOURCES})

set_target_properties(OpenForkMeasure PROPERTIES OUTPUT_NAME OpenForkMeasure)

qt_add_qml_module(OpenForkMeasure
    URI OpenForkMeasureModule
    VERSION 1.0
    SOURCES
        src/common/recentfilesmodel.h
        src/generator/channelmodel.h
        src/model/metertablemodel.h
        src/source/filtersource.h
        src/source/sourcewindowing.h
    NO_RESOURCE_TARGET_PATH
)

target_include_directories(OpenForkMeasure PRIVATE
    src
    src/meta
    src/chart
    src/common
    src/remote
    src/generator
    src/source
    src/model
    "src/chart/${OPENFORKMEASURE_GRAPHICS_DIRECTORY}"
)

target_compile_definitions(OpenForkMeasure PRIVATE
    APP_GIT_VERSION="${PROJECT_VERSION}-dev"
    QT_MESSAGELOGCONTEXT
    ${OPENFORKMEASURE_GRAPHICS_DEFINE}
)

target_link_libraries(OpenForkMeasure PRIVATE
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

if(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "OPENGL")
    target_link_libraries(OpenForkMeasure PRIVATE Qt6::OpenGL)
endif()

if(APPLE)
    if(IOS)
        set(OPENFORKMEASURE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.ios.plist")
    else()
        set(OPENFORKMEASURE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist")
    endif()
    set_target_properties(OpenForkMeasure PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${OPENFORKMEASURE_INFO_PLIST}"
        MACOSX_BUNDLE_ICON_FILE openforkmeasure.icns
    )
    target_sources(OpenForkMeasure PRIVATE icons/openforkmeasure.icns info.entitlements)
    target_sources(OpenForkMeasure PRIVATE "${OPENFORKMEASURE_OPENSSL_LICENSE}")
    set_source_files_properties("${OPENFORKMEASURE_OPENSSL_LICENSE}"
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources/licenses/OpenSSL)
    set_source_files_properties(icons/openforkmeasure.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()

if(APPLE AND NOT IOS)
    target_link_libraries(OpenForkMeasure PRIVATE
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
            "-DQT_LIBRARY_DIRECTORY=${OPENFORKMEASURE_QT_LIB_DIR}"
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
    target_link_libraries(OpenForkMeasure PRIVATE "-framework AVFoundation" "-framework UniformTypeIdentifiers")
    set_target_properties(OpenForkMeasure PROPERTIES
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}"
    )
endif()

if(WIN32)
    target_sources(OpenForkMeasure PRIVATE icons/openforkmeasure.rc)
    target_link_libraries(OpenForkMeasure PRIVATE ole32 avrt)
    if(OPENFORKMEASURE_USE_ASIO)
        target_compile_definitions(OpenForkMeasure PRIVATE USE_ASIO)
        target_include_directories(OpenForkMeasure PRIVATE
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/common"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host"
            "${OPENFORKMEASURE_ASIO_SDK_ROOT}/host/pc"
        )
        target_link_libraries(OpenForkMeasure PRIVATE Advapi32)
    endif()
endif()

if(UNIX AND NOT APPLE)
    find_package(ALSA REQUIRED)
    target_link_libraries(OpenForkMeasure PRIVATE ALSA::ALSA)
endif()

if(OPENFORKMEASURE_GRAPHICS_BACKEND STREQUAL "METAL")
    find_program(XCRUN_EXECUTABLE xcrun REQUIRED)
    if(IOS)
        set(OPENFORKMEASURE_METAL_SDK iphoneos)
        set(OPENFORKMEASURE_METAL_TARGET "-mios-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
        set(OPENFORKMEASURE_METAL_STANDARD ios-metal2.0)
    else()
        set(OPENFORKMEASURE_METAL_SDK macosx)
        set(OPENFORKMEASURE_METAL_TARGET -mmacosx-version-min=10.13)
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
    target_compile_options(OpenForkMeasure PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(OpenForkMeasure PRIVATE -fsanitize=address,undefined)
endif()

if(OPENFORKMEASURE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS OpenForkMeasure
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES "${OPENFORKMEASURE_OPENSSL_LICENSE}"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/OpenForkMeasure/OpenSSL")

if(UNIX AND NOT APPLE)
    install(FILES OpenForkMeasure.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES icons/openforkmeasure.png DESTINATION ${CMAKE_INSTALL_DATADIR}/pixmaps RENAME OpenForkMeasure.png)
endif()
