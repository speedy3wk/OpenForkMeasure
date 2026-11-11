find_package(Qt6 6.8 REQUIRED COMPONENTS Core Test)

add_executable(tst_assessment
    tst_assessment.cpp
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
)
target_include_directories(tst_assessment PRIVATE ../src)
target_link_libraries(tst_assessment PRIVATE Qt6::Core Qt6::Test)
add_test(NAME assessment COMMAND tst_assessment)

add_executable(tst_math
    tst_math.cpp
    ../src/common/wavfile.cpp
    ../src/math/averaging.cpp
    ../src/math/biquad.cpp
    ../src/math/calibration.cpp
    ../src/math/integration_tree.cpp
    ../src/math/leq.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/math/meter.cpp
    ../src/math/weighting.cpp
    ../src/math/windowfunction.cpp
    ../src/math/bessellpf.h
    ../src/meta/metameasurement.cpp
    ../src/meta/metabase.cpp
    ../src/remote/tcpreciever.cpp
    ../src/abstract/data.cpp
    ../src/abstract/levelsdata.cpp
    ../src/abstract/source.cpp
    ../src/shared/source_shared.cpp
    ../src/math/complex.cpp
    ../src/math/systemtuning.cpp
)

target_include_directories(tst_math PRIVATE ../src)
target_link_libraries(tst_math PRIVATE
    Qt6::Core
    Qt6::Network
    Qt6::Qml
    Qt6::Gui
    Qt6::Test
)

add_executable(tst_energyaccumulator
    tst_energyaccumulator.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
)
target_include_directories(tst_energyaccumulator PRIVATE ../src)
target_link_libraries(tst_energyaccumulator PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_dosecalculator
    tst_dosecalculator.cpp
    ../src/math/dose.cpp
)
target_include_directories(tst_dosecalculator PRIVATE ../src)
target_link_libraries(tst_dosecalculator PRIVATE Qt6::Core Qt6::Test)
add_test(NAME dosecalculator COMMAND tst_dosecalculator)

add_executable(tst_zleveldetector
    tst_zleveldetector.cpp
    ../src/math/dose.cpp
    ../src/measurement/dsp/zleveldetector.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
)
target_include_directories(tst_zleveldetector PRIVATE ../src)
target_link_libraries(tst_zleveldetector PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_fieldcheckaccumulator
    tst_fieldcheckaccumulator.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
)
target_include_directories(tst_fieldcheckaccumulator PRIVATE ../src)
target_link_libraries(tst_fieldcheckaccumulator PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_soundlevelworkspace
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    tst_soundlevelworkspace.cpp
    ../src/measurement/report/templates.qrc
    ../src/measurement/workspace.cpp
    ../src/measurement/workspace_sessions.cpp
    ../src/measurement/workspace_capturedchecks.cpp
    ../src/measurement/workspace_reports.cpp
    ../src/measurement/workspace_recording.cpp
    ../src/measurement/report/preparationreport.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/measurement/workspace.h
)
target_include_directories(tst_soundlevelworkspace PRIVATE ../src)
target_link_libraries(tst_soundlevelworkspace PRIVATE Qt6::Gui Qt6::Sql Qt6::Test)

set(OPENFORKMEASURE_WORKER_INPUT_SOURCES
    ../src/common/wavfile.cpp
    ../src/measurement/worker/recordingsession.cpp
    ../src/measurement/capture/sourcecapture.cpp
    ../src/measurement/capture/sourcearchiveconsumer.cpp
    ../src/measurement/capture/blockenergywriter.cpp
    ../src/measurement/capture/eventaudiorecorder.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/zleveldetector.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
    ../src/measurement/worker/workerinput.cpp
    ../src/measurement/worker/remoteinput.cpp
    ../src/measurement/worker/inputprotocol.cpp
    ../src/measurement/capture/sampleblockqueue.cpp
    ../src/audio/stream.cpp
    ../src/audio/format.cpp
    ../src/inputdevice.cpp
)
if(ANDROID)
    list(APPEND OPENFORKMEASURE_WORKER_INPUT_SOURCES
        ../src/measurement/worker/androidservice.cpp
    )
endif()

add_executable(tst_sessionui
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    tst_sessionui.cpp
    ../src/measurement/report/templates.qrc
    ../src/measurement/workspace.cpp
    ../src/measurement/workspace_sessions.cpp
    ../src/measurement/workspace_capturedchecks.cpp
    ../src/measurement/workspace_reports.cpp
    ../src/measurement/workspace_recording.cpp
    ../src/measurement/eventaudioplayer.cpp
    ../src/measurement/report/preparationreport.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/measurement/workspace.h
    ../src/measurement/worker/workerclient.cpp
    ../src/measurement/worker/workerclient.h
    ../src/measurement/worker/workerserver.cpp
    ${OPENFORKMEASURE_WORKER_INPUT_SOURCES}
    ../src/measurement/worker/workerserver.h
    ../src/audio/deviceinfo.cpp
    ../src/audio/outputstreamregistry.cpp
    ../src/common/shortcutregistry.cpp
    ../src/common/settings.cpp
    ../src/common/workingfolder.cpp
)
target_include_directories(tst_sessionui PRIVATE ../src)
target_compile_definitions(tst_sessionui PRIVATE
    SOUNDLEVEL_QML_DIRECTORY="${PROJECT_SOURCE_DIR}/qml/Measurement/"
)
target_link_libraries(tst_sessionui PRIVATE Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Sql Qt6::Test)

add_executable(tst_preparationreport
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    tst_preparationreport.cpp
    ../src/measurement/workspace.cpp
    ../src/measurement/workspace_sessions.cpp
    ../src/measurement/workspace_capturedchecks.cpp
    ../src/measurement/workspace_reports.cpp
    ../src/measurement/workspace_recording.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/measurement/report/preparationreport.cpp
    ../src/measurement/report/templates.qrc
)
target_include_directories(tst_preparationreport PRIVATE ../src)
target_link_libraries(tst_preparationreport PRIVATE Qt6::Gui Qt6::Sql Qt6::Test)

add_executable(tst_timeseriesarchive
    tst_timeseriesarchive.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
)
target_include_directories(tst_timeseriesarchive PRIVATE ../src)
target_link_libraries(tst_timeseriesarchive PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_sampleblockqueue
    tst_sampleblockqueue.cpp
    ../src/measurement/capture/sampleblockqueue.cpp
)
target_include_directories(tst_sampleblockqueue PRIVATE ../src)
target_link_libraries(tst_sampleblockqueue PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_blockenergywriter
    ../src/math/dose.cpp
    tst_blockenergywriter.cpp
    ../src/measurement/capture/blockenergywriter.cpp
    ../src/measurement/capture/sampleblockqueue.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/zleveldetector.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
)
target_include_directories(tst_blockenergywriter PRIVATE ../src)
target_link_libraries(tst_blockenergywriter PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_eventaudio
    tst_eventaudio.cpp
    ../src/common/wavfile.cpp
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    ../src/measurement/capture/eventaudiorecorder.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
)
target_include_directories(tst_eventaudio PRIVATE ../src)
target_link_libraries(tst_eventaudio PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_sourcecapture
    tst_sourcecapture.cpp
    ../src/common/wavfile.cpp
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    ../src/audio/inputstreamregistry.cpp
    ../src/audio/stream.cpp
    ../src/audio/format.cpp
    ../src/inputdevice.cpp
    ../src/inputdevice.h
    ../src/measurement/capture/sourcecapture.cpp
    ../src/measurement/capture/sourcearchiveconsumer.cpp
    ../src/measurement/capture/sampleblockqueue.cpp
    ../src/measurement/capture/blockenergywriter.cpp
    ../src/measurement/capture/eventaudiorecorder.cpp
    ../src/measurement/dsp/energyaccumulator.cpp
    ../src/measurement/dsp/fieldcheckaccumulator.cpp
    ../src/measurement/dsp/zleveldetector.cpp
    ../src/measurement/storage/timeseriesarchive.cpp
)
target_include_directories(tst_sourcecapture PRIVATE ../src)
target_link_libraries(tst_sourcecapture PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_inputstreamregistry
    tst_inputstreamregistry.cpp
    ../src/audio/inputstreamregistry.cpp
    ../src/audio/stream.cpp
    ../src/audio/format.cpp
    ../src/inputdevice.cpp
)
target_include_directories(tst_inputstreamregistry PRIVATE ../src)
target_link_libraries(tst_inputstreamregistry PRIVATE Qt6::Core Qt6::Test)
add_executable(tst_outputstreamregistry
    tst_outputstreamregistry.cpp
    ../src/audio/outputstreamregistry.cpp
    ../src/audio/stream.cpp
    ../src/audio/format.cpp
)
target_include_directories(tst_outputstreamregistry PRIVATE ../src)
target_link_libraries(tst_outputstreamregistry PRIVATE Qt6::Core Qt6::Test)
if(APPLE AND NOT IOS)
    target_link_libraries(tst_sourcecapture PRIVATE "-framework CoreAudio")
endif()

add_executable(tst_measurementworker
    tst_measurementworker.cpp
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    ../src/measurement/worker/workerserver.cpp
    ../src/measurement/worker/workerserver.h
    ${OPENFORKMEASURE_WORKER_INPUT_SOURCES}
)
target_include_directories(tst_measurementworker PRIVATE ../src)
target_link_libraries(tst_measurementworker PRIVATE Qt6::Core Qt6::Network Qt6::Test)

add_executable(tst_workerclient
    tst_workerclient.cpp
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    ../src/measurement/worker/workerserver.cpp
    ../src/measurement/worker/workerserver.h
    ../src/measurement/worker/workerclient.cpp
    ../src/measurement/worker/workerclient.h
    ${OPENFORKMEASURE_WORKER_INPUT_SOURCES}
)
target_include_directories(tst_workerclient PRIVATE ../src)
target_link_libraries(tst_workerclient PRIVATE Qt6::Core Qt6::Network Qt6::Test)

add_executable(tst_workerinput
    tst_workerinput.cpp
    ../src/measurement/assessment.cpp
    ../src/math/dose.cpp
    ../src/measurement/profiles/catalog.qrc
    ../src/measurement/worker/workerserver.cpp
    ../src/measurement/worker/workerclient.cpp
    ../src/audio/inputstreamregistry.cpp
    ${OPENFORKMEASURE_WORKER_INPUT_SOURCES}
)
target_include_directories(tst_workerinput PRIVATE ../src)
target_link_libraries(tst_workerinput PRIVATE Qt6::Core Qt6::Network Qt6::Test)
if(ANDROID)
    foreach(target tst_sessionui tst_measurementworker tst_workerclient tst_workerinput)
        target_link_libraries(${target} PRIVATE Qt6::CorePrivate)
    endforeach()
endif()
if(APPLE AND NOT IOS)
    target_sources(tst_workerinput PRIVATE
        ../src/audio/client.cpp
        ../src/audio/outputstreamregistry.cpp
        ../src/audio/plugins/coreaudio.cpp
        ../src/audio/plugin.cpp
        ../src/audio/deviceinfo.cpp
    )
    target_link_libraries(tst_workerinput PRIVATE "-framework CoreAudio" "-framework AudioToolbox")
endif()

set(OPENFORKMEASURE_METER_TEST_SOURCES ${OPENFORKMEASURE_TARGET_SOURCES})
list(FILTER OPENFORKMEASURE_METER_TEST_SOURCES EXCLUDE REGEX "/main\\.cpp$")
foreach(source IN LISTS OPENFORKMEASURE_METER_TEST_SOURCES)
    get_filename_component(absolute_source "${source}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
    list(APPEND OPENFORKMEASURE_METER_TEST_ABSOLUTE_SOURCES "${absolute_source}")
endforeach()
add_executable(tst_meterplot
    tst_meterplot.cpp
    ${OPENFORKMEASURE_METER_TEST_ABSOLUTE_SOURCES}
)
get_target_property(OPENFORKMEASURE_APP_INCLUDE_DIRECTORIES OpenForkMeasure INCLUDE_DIRECTORIES)
get_target_property(OPENFORKMEASURE_APP_LIBRARIES OpenForkMeasure LINK_LIBRARIES)
get_target_property(OPENFORKMEASURE_APP_DEFINITIONS OpenForkMeasure COMPILE_DEFINITIONS)
target_include_directories(tst_meterplot PRIVATE ${OPENFORKMEASURE_APP_INCLUDE_DIRECTORIES})
target_compile_definitions(tst_meterplot PRIVATE ${OPENFORKMEASURE_APP_DEFINITIONS})
target_link_libraries(tst_meterplot PRIVATE ${OPENFORKMEASURE_APP_LIBRARIES} Qt6::Test)
add_test(NAME meterplot COMMAND tst_meterplot)
set_tests_properties(meterplot PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_executable(tst_remote
    tst_remote.cpp
    ${OPENFORKMEASURE_METER_TEST_ABSOLUTE_SOURCES}
)
target_include_directories(tst_remote PRIVATE ${OPENFORKMEASURE_APP_INCLUDE_DIRECTORIES})
target_compile_definitions(tst_remote PRIVATE ${OPENFORKMEASURE_APP_DEFINITIONS})
target_link_libraries(tst_remote PRIVATE ${OPENFORKMEASURE_APP_LIBRARIES} Qt6::Test)
add_test(NAME remote COMMAND tst_remote)
set_tests_properties(remote PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

if(APPLE AND NOT IOS)
    add_test(NAME macosdeployment COMMAND "${CMAKE_COMMAND}"
        "-DDEPLOY_SCRIPT=${PROJECT_SOURCE_DIR}/cmake/DeployMacOSBundle.cmake"
        "-DPREPARE_SCRIPT=${PROJECT_SOURCE_DIR}/cmake/PrepareMacOSBundle.cmake"
        "-DTEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/macosdeployment"
        "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tst_macosdeployment.cmake"
    )
    set_tests_properties(macosdeployment PROPERTIES TIMEOUT 30)
endif()

add_executable(tst_shortcutregistry
    tst_shortcutregistry.cpp
    ../src/common/shortcutregistry.cpp
    ../src/common/shortcutregistry.h
    ../src/common/settings.cpp
    ../src/common/workingfolder.cpp
)
target_include_directories(tst_shortcutregistry PRIVATE ../src)
target_link_libraries(tst_shortcutregistry PRIVATE Qt6::Widgets Qt6::Qml Qt6::Test)
add_test(NAME shortcutregistry COMMAND tst_shortcutregistry)
set_tests_properties(shortcutregistry PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

set(OPENFORKMEASURE_TEST_TARGETS
    tst_assessment tst_math tst_dosecalculator tst_energyaccumulator tst_zleveldetector tst_fieldcheckaccumulator tst_soundlevelworkspace
    tst_sessionui tst_timeseriesarchive tst_sampleblockqueue tst_blockenergywriter tst_eventaudio
    tst_sourcecapture tst_inputstreamregistry tst_outputstreamregistry tst_measurementworker tst_workerclient tst_preparationreport tst_workerinput
    tst_meterplot tst_remote tst_shortcutregistry
)
foreach(test_target tst_eventaudio tst_sourcecapture tst_sessionui
        tst_measurementworker tst_workerclient tst_workerinput tst_soundlevelworkspace tst_preparationreport)
    target_sources(${test_target} PRIVATE ../src/measurement/storage/eventaudioarchive.cpp)
endforeach()
foreach(test_target tst_soundlevelworkspace tst_preparationreport)
    target_sources(${test_target} PRIVATE ../src/common/wavfile.cpp)
endforeach()
target_sources(tst_soundlevelworkspace PRIVATE ../src/measurement/capture/eventaudiorecorder.cpp)
foreach(test_target tst_zleveldetector tst_blockenergywriter tst_sourcecapture
        tst_sessionui tst_measurementworker tst_workerclient tst_workerinput)
    target_sources(${test_target} PRIVATE
        ../src/math/integration_tree.cpp
        ../src/math/leq.cpp
        ../src/math/meter.cpp
        ../src/math/weighting.cpp
        ../src/math/biquad.cpp
    )
endforeach()
add_custom_target(OpenForkMeasureTests DEPENDS ${OPENFORKMEASURE_TEST_TARGETS})

if(OPENFORKMEASURE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "AppleClang|Clang|GNU")
    foreach(test_target IN LISTS OPENFORKMEASURE_TEST_TARGETS)
        target_compile_options(${test_target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${test_target} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()

add_test(NAME math COMMAND tst_math)
add_test(NAME energyaccumulator COMMAND tst_energyaccumulator)
add_test(NAME zleveldetector COMMAND tst_zleveldetector)
add_test(NAME fieldcheckaccumulator COMMAND tst_fieldcheckaccumulator)
add_test(NAME soundlevelworkspace COMMAND tst_soundlevelworkspace)
add_test(NAME sessionui COMMAND tst_sessionui)
add_test(NAME timeseriesarchive COMMAND tst_timeseriesarchive)
add_test(NAME sampleblockqueue COMMAND tst_sampleblockqueue)
add_test(NAME blockenergywriter COMMAND tst_blockenergywriter)
add_test(NAME eventaudio COMMAND tst_eventaudio)
add_test(NAME sourcecapture COMMAND tst_sourcecapture)
add_test(NAME inputstreamregistry COMMAND tst_inputstreamregistry)
add_test(NAME outputstreamregistry COMMAND tst_outputstreamregistry)
add_test(NAME measurementworker COMMAND tst_measurementworker)
add_test(NAME workerclient COMMAND tst_workerclient)
add_test(NAME preparationreport COMMAND tst_preparationreport)
add_test(NAME workerinput COMMAND tst_workerinput)
set_tests_properties(sessionui PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
)
set_tests_properties(preparationreport PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

if(WIN32)
    target_link_libraries(tst_measurementworker PRIVATE ole32)
    target_link_libraries(tst_workerclient PRIVATE ole32)
    target_link_libraries(tst_sessionui PRIVATE ole32)
    target_link_libraries(tst_workerinput PRIVATE ole32)
    # Keep Qt Test diagnostics in CTest pipes rather than the Windows debugger.
    foreach(test_target IN LISTS OPENFORKMEASURE_TEST_TARGETS)
        string(REGEX REPLACE "^tst_" "" test_name "${test_target}")
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
    endforeach()
endif()
