cmake_minimum_required(VERSION 3.24)

project(SoundMeter VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(APPLE)
    enable_language(OBJCXX)
endif()

option(SOUNDMETER_BUILD_TESTS "Build SoundMeter tests" ON)
option(SOUNDMETER_ENABLE_SANITIZERS "Enable address and undefined behavior sanitizers" OFF)
if(APPLE)
    set(SOUNDMETER_DEFAULT_GRAPHICS_BACKEND METAL)
else()
    set(SOUNDMETER_DEFAULT_GRAPHICS_BACKEND OPENGL)
endif()
set(SOUNDMETER_GRAPHICS_BACKEND "${SOUNDMETER_DEFAULT_GRAPHICS_BACKEND}" CACHE STRING "Graphics backend (OPENGL or METAL)")
set(SOUNDMETER_ASIO_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../asiosdk" CACHE PATH "Optional ASIO SDK root")
set_property(CACHE SOUNDMETER_GRAPHICS_BACKEND PROPERTY STRINGS OPENGL METAL)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(SOUNDMETER_QT_COMPONENTS Core Gui Network Qml Quick QuickControls2 Widgets)
if(SOUNDMETER_GRAPHICS_BACKEND STREQUAL "OPENGL")
    list(APPEND SOUNDMETER_QT_COMPONENTS OpenGL)
endif()
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS ${SOUNDMETER_QT_COMPONENTS})
if(QT_VERSION_MAJOR EQUAL 6)
    if(Qt6_VERSION VERSION_LESS 6.8)
        message(FATAL_ERROR "Qt 6.8 or newer is required")
    endif()
    qt_standard_project_setup(REQUIRES 6.8)
elseif(Qt5_VERSION VERSION_LESS 5.15)
    message(FATAL_ERROR "Qt 5.15 or newer is required")
endif()

file(GLOB_RECURSE SOUNDMETER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.mm"
)

list(FILTER SOUNDMETER_SOURCES EXCLUDE REGEX "/audio/plugins/(alsa|asioplugin|audiosession|coreaudio|wasapi)\\.(cpp|mm)$")
list(FILTER SOUNDMETER_SOURCES EXCLUDE REGEX "/chart/(metal|opengl)/")
list(FILTER SOUNDMETER_SOURCES EXCLUDE REGEX "/filesystem/plugins/iosdialogplugin\\.mm$")

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86)$")
    list(FILTER SOUNDMETER_SOURCES EXCLUDE REGEX "/math/ssemath\\.cpp$")
endif()

if(APPLE AND NOT IOS)
    list(APPEND SOUNDMETER_SOURCES src/audio/plugins/coreaudio.cpp)
elseif(IOS)
    list(APPEND SOUNDMETER_SOURCES
        src/audio/plugins/audiosession.mm
        src/filesystem/plugins/iosdialogplugin.mm
    )
elseif(WIN32)
    list(APPEND SOUNDMETER_SOURCES src/audio/plugins/wasapi.cpp)
    if(EXISTS "${SOUNDMETER_ASIO_SDK_ROOT}/common/asio.cpp")
        list(APPEND SOUNDMETER_SOURCES
            src/audio/plugins/asioplugin.cpp
            "${SOUNDMETER_ASIO_SDK_ROOT}/common/asio.cpp"
            "${SOUNDMETER_ASIO_SDK_ROOT}/host/asiodrivers.cpp"
            "${SOUNDMETER_ASIO_SDK_ROOT}/host/pc/asiolist.cpp"
        )
        set(SOUNDMETER_USE_ASIO ON)
    endif()
elseif(UNIX)
    list(APPEND SOUNDMETER_SOURCES src/audio/plugins/alsa.cpp)
endif()

if(SOUNDMETER_GRAPHICS_BACKEND STREQUAL "OPENGL")
    file(GLOB SOUNDMETER_GRAPHICS_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/opengl/*.cpp"
    )
    list(APPEND SOUNDMETER_SOURCES ${SOUNDMETER_GRAPHICS_SOURCES})
    set(SOUNDMETER_GRAPHICS_DEFINE GRAPH_OPENGL)
    set(SOUNDMETER_GRAPHICS_DIRECTORY opengl)
elseif(SOUNDMETER_GRAPHICS_BACKEND STREQUAL "METAL" AND APPLE)
    file(GLOB SOUNDMETER_GRAPHICS_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/metal/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/metal/*.mm"
    )
    list(APPEND SOUNDMETER_SOURCES ${SOUNDMETER_GRAPHICS_SOURCES})
    set(SOUNDMETER_GRAPHICS_DEFINE GRAPH_METAL)
    set(SOUNDMETER_GRAPHICS_DIRECTORY metal)
else()
    message(FATAL_ERROR "Unsupported graphics backend: ${SOUNDMETER_GRAPHICS_BACKEND}")
endif()

set(SOUNDMETER_TARGET_SOURCES
    ${SOUNDMETER_SOURCES}
    src/math/bessellpf.h
    qml.qrc
    audio/noises.qrc
    fonts/fonts.qrc
    images.qrc
    shaders/shaders.qrc
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_add_executable(SoundMeter MACOSX_BUNDLE ${SOUNDMETER_TARGET_SOURCES})
else()
    add_executable(SoundMeter MACOSX_BUNDLE ${SOUNDMETER_TARGET_SOURCES})
endif()

set_target_properties(SoundMeter PROPERTIES OUTPUT_NAME OpenSoundMeter)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_add_qml_module(SoundMeter
        URI OpenSoundMeterModule
        VERSION 1.0
        SOURCES
            src/common/recentfilesmodel.h
            src/generator/channelmodel.h
            src/model/metertablemodel.h
            src/source/filtersource.h
            src/source/sourcewindowing.h
        NO_RESOURCE_TARGET_PATH
    )
else()
    target_sources(SoundMeter PRIVATE
        src/common/recentfilesmodel.h
        src/generator/channelmodel.h
        src/model/metertablemodel.h
        src/source/filtersource.h
        src/source/sourcewindowing.h
    )
    target_compile_definitions(SoundMeter PRIVATE SOUNDMETER_MANUAL_QML_ELEMENTS)
endif()

target_include_directories(SoundMeter PRIVATE
    src
    src/meta
    src/chart
    src/common
    src/remote
    src/generator
    src/source
    src/model
    "src/chart/${SOUNDMETER_GRAPHICS_DIRECTORY}"
)

target_compile_definitions(SoundMeter PRIVATE
    APP_GIT_VERSION="${PROJECT_VERSION}-dev"
    QT_MESSAGELOGCONTEXT
    ${SOUNDMETER_GRAPHICS_DEFINE}
)

target_link_libraries(SoundMeter PRIVATE
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Gui
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Qml
    Qt${QT_VERSION_MAJOR}::Quick
    Qt${QT_VERSION_MAJOR}::QuickControls2
    Qt${QT_VERSION_MAJOR}::Widgets
)

if(SOUNDMETER_GRAPHICS_BACKEND STREQUAL "OPENGL")
    target_link_libraries(SoundMeter PRIVATE Qt${QT_VERSION_MAJOR}::OpenGL)
endif()

if(APPLE)
    set_target_properties(SoundMeter PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
        MACOSX_BUNDLE_ICON_FILE white.icns
    )
    target_sources(SoundMeter PRIVATE icons/white.icns info.entitlements)
    set_source_files_properties(icons/white.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()

if(APPLE AND NOT IOS)
    target_link_libraries(SoundMeter PRIVATE
        "-framework AudioToolbox"
        "-framework CoreAudio"
        "-framework CoreFoundation"
    )
elseif(IOS)
    target_link_libraries(SoundMeter PRIVATE "-framework AVFoundation")
    set_target_properties(SoundMeter PROPERTIES
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "12.0"
    )
endif()

if(WIN32)
    target_link_libraries(SoundMeter PRIVATE ole32)
    if(SOUNDMETER_USE_ASIO)
        target_compile_definitions(SoundMeter PRIVATE USE_ASIO)
        target_include_directories(SoundMeter PRIVATE
            "${SOUNDMETER_ASIO_SDK_ROOT}/common"
            "${SOUNDMETER_ASIO_SDK_ROOT}/host"
            "${SOUNDMETER_ASIO_SDK_ROOT}/host/pc"
        )
        target_link_libraries(SoundMeter PRIVATE Advapi32)
    endif()
endif()

if(UNIX AND NOT APPLE)
    find_package(ALSA REQUIRED)
    target_link_libraries(SoundMeter PRIVATE ALSA::ALSA)
endif()

if(SOUNDMETER_GRAPHICS_BACKEND STREQUAL "METAL")
    find_program(XCRUN_EXECUTABLE xcrun REQUIRED)
    if(IOS)
        set(SOUNDMETER_METAL_SDK iphoneos)
        set(SOUNDMETER_METAL_TARGET -mios-version-min=12.0)
        set(SOUNDMETER_METAL_STANDARD ios-metal2.0)
    else()
        set(SOUNDMETER_METAL_SDK macosx)
        set(SOUNDMETER_METAL_TARGET -mmacosx-version-min=10.13)
        set(SOUNDMETER_METAL_STANDARD macos-metal2.0)
    endif()

    set(SOUNDMETER_METAL_AIR "${CMAKE_CURRENT_BINARY_DIR}/shaders.air")
    set(SOUNDMETER_METAL_LIBRARY "${CMAKE_CURRENT_BINARY_DIR}/lib.metallib")
    add_custom_command(
        OUTPUT "${SOUNDMETER_METAL_LIBRARY}"
        COMMAND "${XCRUN_EXECUTABLE}" -sdk "${SOUNDMETER_METAL_SDK}" metal
            "${SOUNDMETER_METAL_TARGET}" "-std=${SOUNDMETER_METAL_STANDARD}"
            -c "${CMAKE_CURRENT_SOURCE_DIR}/src/chart/metal/shaders.metal"
            -o "${SOUNDMETER_METAL_AIR}"
        COMMAND "${XCRUN_EXECUTABLE}" -sdk "${SOUNDMETER_METAL_SDK}" metallib
            "${SOUNDMETER_METAL_AIR}" -o "${SOUNDMETER_METAL_LIBRARY}"
        DEPENDS src/chart/metal/shaders.metal
        VERBATIM
    )
    add_custom_target(SoundMeterMetalShaders DEPENDS "${SOUNDMETER_METAL_LIBRARY}")
    add_dependencies(SoundMeter SoundMeterMetalShaders)
    add_custom_command(TARGET SoundMeter POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:SoundMeter>/Resources"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${SOUNDMETER_METAL_LIBRARY}"
            "$<TARGET_BUNDLE_CONTENT_DIR:SoundMeter>/Resources/lib.metallib"
    )
endif()

if(SOUNDMETER_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "AppleClang|Clang|GNU")
    target_compile_options(SoundMeter PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(SoundMeter PRIVATE -fsanitize=address,undefined)
endif()

if(SOUNDMETER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS SoundMeter
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(UNIX AND NOT APPLE)
    install(FILES OpenSoundMeter.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES icons/white.png DESTINATION ${CMAKE_INSTALL_DATADIR}/pixmaps RENAME OpenSoundMeter.png)
endif()
