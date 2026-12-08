find_package(Qt6 6.8 REQUIRED COMPONENTS Core Test QuickTest)

add_executable(tst_assessment
    tst_assessment.cpp
    ../src/assessment/assessment.cpp
    ../src/assessment/assessmenttext.cpp
    ../src/math/dose.cpp
    ../src/math/weighting.cpp
    ../src/assessment/profiles/catalog.qrc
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
    ../src/math/dose.cpp
    ../src/math/integration_tree.cpp
    ../src/math/leq.cpp
    ../src/math/energyaccumulator.cpp
    ../src/math/meter.cpp
    ../src/math/weighting.cpp
    ../src/math/windowfunction.cpp
    ../src/math/bessellpf.h
    ../src/meta/metainput.cpp
    ../src/meta/metabase.cpp
    ../src/remote/tcpreceiver.cpp
    ../src/abstract/data.cpp
    ../src/abstract/levelsdata.cpp
    ../src/abstract/source.cpp
    ../src/shared/source_shared.cpp
    ../src/math/complex.cpp
    ../src/math/fouriertransform.cpp
    ../src/math/locationspectrumaccumulator.cpp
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

add_executable(tst_fouriertransform
    tst_fouriertransform.cpp
    ../src/math/fouriertransform.cpp
    ../src/math/windowfunction.cpp
    ../src/math/complex.cpp
)
target_include_directories(tst_fouriertransform PRIVATE ../src)
target_link_libraries(tst_fouriertransform PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_energyaccumulator
    tst_energyaccumulator.cpp
    ../src/math/energyaccumulator.cpp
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
    ../src/math/zleveldetector.cpp
    ../src/math/energyaccumulator.cpp
)
target_include_directories(tst_zleveldetector PRIVATE ../src)
target_link_libraries(tst_zleveldetector PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_iec
    tst_iec.cpp
    ../src/audio/capture/blockenergywriter.cpp
    ../src/math/biquad.cpp
    ../src/math/dose.cpp
    ../src/math/energyaccumulator.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/integration_tree.cpp
    ../src/math/leq.cpp
    ../src/math/locationspectrumaccumulator.cpp
    ../src/math/meter.cpp
    ../src/math/weighting.cpp
    ../src/math/windowfunction.cpp
    ../src/math/fouriertransform.cpp
    ../src/math/complex.cpp
    ../src/math/zleveldetector.cpp
    ../src/storage/timeseriesarchive.cpp
    ../src/common/timelineintervaljson.cpp
)
target_include_directories(tst_iec PRIVATE ../src)
target_link_libraries(tst_iec PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_fieldcheckaccumulator
    tst_fieldcheckaccumulator.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/energyaccumulator.cpp
)
target_include_directories(tst_fieldcheckaccumulator PRIVATE ../src)
target_link_libraries(tst_fieldcheckaccumulator PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_workspace
    ../src/assessment/assessment.cpp
    ../src/assessment/assessmenttext.cpp
    ../src/math/dose.cpp
    ../src/math/weighting.cpp
    ../src/assessment/profiles/catalog.qrc
    tst_workspace.cpp
    ../src/report/templates.qrc
    ../src/report/layouts.qrc
    ../fonts/fonts.qrc
    ../src/report/reportlayout.cpp
    ../src/workspace/workspace.cpp
    ../src/workspace/workspace_measurements.cpp
    ../src/workspace/workspace_capturedchecks.cpp
    ../src/workspace/workspace_reports.cpp
    ../src/workspace/workspace_recording.cpp
    ../src/workspace/workspacevalues.cpp
    ../src/workspace/workspacevalues.h
    ../src/report/measurementreport.cpp
    ../src/report/templateengine.cpp
    ../src/report/reporttranslator.cpp
    ../src/report/reportfiles.cpp
    ../src/storage/timeseriesarchive.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/energyaccumulator.cpp
    ../src/workspace/workspace.h
)
target_sources(tst_workspace PRIVATE ../src/common/timelineintervaljson.cpp)
target_include_directories(tst_workspace PRIVATE ../src)
target_link_libraries(tst_workspace PRIVATE Qt6::Gui Qt6::Qml Qt6::Sql Qt6::Test)
openforkmeasure_add_report_translations(tst_workspace)

set(OPENFORKMEASURE_WORKER_INPUT_SOURCES
    ../src/common/wavfile.cpp
    ../src/worker/recording.cpp
    ../src/audio/capture/sourcecapture.cpp
    ../src/audio/capture/sourcearchiveconsumer.cpp
    ../src/audio/capture/blockenergywriter.cpp
    ../src/audio/capture/eventaudiorecorder.cpp
    ../src/math/energyaccumulator.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/locationspectrumaccumulator.cpp
    ../src/math/weighting.cpp
    ../src/math/windowfunction.cpp
    ../src/math/fouriertransform.cpp
    ../src/math/complex.cpp
    ../src/math/zleveldetector.cpp
    ../src/storage/timeseriesarchive.cpp
    ../src/worker/workerinput.cpp
    ../src/worker/remoteinput.cpp
    ../src/worker/inputprotocol.cpp
    ../src/audio/capture/sampleblockqueue.cpp
    ../src/audio/stream.cpp
    ../src/audio/format.cpp
    ../src/audio/inputdevice.cpp
)
if(ANDROID)
    list(APPEND OPENFORKMEASURE_WORKER_INPUT_SOURCES
        ../src/worker/androidservice.cpp
    )
endif()

set(OPENFORKMEASURE_APP_TEST_RESOURCES ${OPENFORKMEASURE_RESOURCES})
list(TRANSFORM OPENFORKMEASURE_APP_TEST_RESOURCES PREPEND "${PROJECT_SOURCE_DIR}/")
function(openforkmeasure_add_app_test target)
    add_executable(${target} ${target}.cpp testqmlhelpers.h ${OPENFORKMEASURE_APP_TEST_RESOURCES})
    openforkmeasure_add_report_translations(${target})
    target_link_libraries(${target} PRIVATE OpenForkMeasureQmlPlugins Qt6::Test)
    # The Metal renderer resolves lib.metallib through the main bundle, which a
    # plain test executable does not have. Without it every chart reports a
    # renderer error, and the modal error popup swallows the synthetic mouse
    # events these tests drive the UI with.
    if(OPENFORKMEASURE_METAL_LIBRARY)
        # Test-only builds must generate the source library before this copy.
        add_dependencies(${target} OpenForkMeasureMetalShaders)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${OPENFORKMEASURE_METAL_LIBRARY}"
                "$<TARGET_FILE_DIR:${target}>/lib.metallib"
            VERBATIM
        )
    endif()
endfunction()

openforkmeasure_add_app_test(tst_measurementui)
target_link_libraries(tst_measurementui PRIVATE Qt6::QuickTest Qt6::Widgets)

add_executable(tst_measurementreport
    ../src/assessment/assessment.cpp
    ../src/assessment/assessmenttext.cpp
    ../src/math/dose.cpp
    ../src/math/weighting.cpp
    ../src/assessment/profiles/catalog.qrc
    tst_measurementreport.cpp
    ../src/workspace/workspace.cpp
    ../src/workspace/workspace_measurements.cpp
    ../src/workspace/workspace_capturedchecks.cpp
    ../src/workspace/workspace_reports.cpp
    ../src/workspace/workspace_recording.cpp
    ../src/workspace/workspacevalues.cpp
    ../src/workspace/workspacevalues.h
    ../src/storage/timeseriesarchive.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/energyaccumulator.cpp
    ../src/report/measurementreport.cpp
    ../src/report/templateengine.cpp
    ../src/report/reporttranslator.cpp
    ../src/report/reportfiles.cpp
    ../src/report/templates.qrc
    ../src/report/layouts.qrc
    ../fonts/fonts.qrc
    ../src/report/reportlayout.cpp
)
target_sources(tst_measurementreport PRIVATE ../src/common/timelineintervaljson.cpp)
target_include_directories(tst_measurementreport PRIVATE ../src)
target_compile_definitions(tst_measurementreport PRIVATE
    TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    REPORT_SOURCE_DIR="${PROJECT_SOURCE_DIR}/src/report"
    ASSESSMENT_TEXT_SOURCE="${PROJECT_SOURCE_DIR}/src/assessment/assessmenttext.cpp"
    REPORT_CATALOG_DIR="${PROJECT_SOURCE_DIR}/translations"
    REPORT_TEMPLATE_DIR="${PROJECT_SOURCE_DIR}/src/report/templates"
    REPORT_EXTRACT_SCRIPT="${PROJECT_SOURCE_DIR}/cmake/ExtractReportTemplateStrings.cmake"
    PROFILE_CATALOG_JSON="${PROJECT_SOURCE_DIR}/src/assessment/profiles/catalog.json"
    PROFILE_EXTRACT_SCRIPT="${PROJECT_SOURCE_DIR}/cmake/ExtractProfileStrings.cmake"
    REPORT_CMAKE_COMMAND="${CMAKE_COMMAND}"
)
target_link_libraries(tst_measurementreport PRIVATE Qt6::Gui Qt6::Qml Qt6::Sql Qt6::Test)
# The golden fixtures use their own profile texts, which the profile catalog of this test contains in addition.
openforkmeasure_add_report_translations(tst_measurementreport
    EXTRA_PROFILE_TS "${CMAKE_CURRENT_SOURCE_DIR}/data/report/profile_fixture_de.ts")

add_executable(tst_templateengine
    tst_templateengine.cpp
    ../src/report/templateengine.cpp
    ../src/report/reporttranslator.cpp
)
target_include_directories(tst_templateengine PRIVATE ../src)
target_link_libraries(tst_templateengine PRIVATE Qt6::Core Qt6::Test)
openforkmeasure_add_report_translations(tst_templateengine)

add_executable(tst_timeseriesarchive
    tst_timeseriesarchive.cpp
    ../src/storage/timeseriesarchive.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/energyaccumulator.cpp
)
target_sources(tst_timeseriesarchive PRIVATE ../src/common/timelineintervaljson.cpp)
target_include_directories(tst_timeseriesarchive PRIVATE ../src)
target_link_libraries(tst_timeseriesarchive PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_settings
    tst_settings.cpp
    ../src/common/settings.cpp
    ../src/common/workingfolder.cpp
)
target_include_directories(tst_settings PRIVATE ../src)
target_link_libraries(tst_settings PRIVATE Qt6::Widgets Qt6::Qml Qt6::Test)

add_executable(tst_sampleblockqueue
    tst_sampleblockqueue.cpp
    ../src/audio/capture/sampleblockqueue.cpp
)
target_include_directories(tst_sampleblockqueue PRIVATE ../src)
target_link_libraries(tst_sampleblockqueue PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_blockenergywriter
    ../src/math/dose.cpp
    tst_blockenergywriter.cpp
    ../src/audio/capture/blockenergywriter.cpp
    ../src/audio/capture/sampleblockqueue.cpp
    ../src/math/energyaccumulator.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/locationspectrumaccumulator.cpp
    ../src/math/weighting.cpp
    ../src/math/windowfunction.cpp
    ../src/math/fouriertransform.cpp
    ../src/math/complex.cpp
    ../src/math/zleveldetector.cpp
    ../src/storage/timeseriesarchive.cpp
)
target_sources(tst_blockenergywriter PRIVATE ../src/common/timelineintervaljson.cpp)
target_include_directories(tst_blockenergywriter PRIVATE ../src)
target_link_libraries(tst_blockenergywriter PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_eventaudio
    tst_eventaudio.cpp
    ../src/common/wavfile.cpp
    ../src/assessment/assessment.cpp
    ../src/assessment/assessmenttext.cpp
    ../src/math/dose.cpp
    ../src/assessment/profiles/catalog.qrc
    ../src/audio/capture/eventaudiorecorder.cpp
    ../src/math/energyaccumulator.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/weighting.cpp
    ../src/storage/timeseriesarchive.cpp
)
target_sources(tst_eventaudio PRIVATE ../src/common/timelineintervaljson.cpp)
target_include_directories(tst_eventaudio PRIVATE ../src)
target_link_libraries(tst_eventaudio PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_sourcecapture
    tst_sourcecapture.cpp
    ../src/common/wavfile.cpp
    ../src/assessment/assessment.cpp
    ../src/assessment/assessmenttext.cpp
    ../src/math/dose.cpp
    ../src/assessment/profiles/catalog.qrc
    ../src/audio/inputstreamregistry.cpp
    ../src/audio/stream.cpp
    ../src/audio/format.cpp
    ../src/audio/inputdevice.cpp
    ../src/audio/inputdevice.h
    ../src/audio/capture/sourcecapture.cpp
    ../src/audio/capture/sourcearchiveconsumer.cpp
    ../src/audio/capture/sampleblockqueue.cpp
    ../src/audio/capture/blockenergywriter.cpp
    ../src/audio/capture/eventaudiorecorder.cpp
    ../src/math/energyaccumulator.cpp
    ../src/math/fieldcheckaccumulator.cpp
    ../src/math/locationspectrumaccumulator.cpp
    ../src/math/weighting.cpp
    ../src/math/windowfunction.cpp
    ../src/math/fouriertransform.cpp
    ../src/math/complex.cpp
    ../src/math/zleveldetector.cpp
    ../src/storage/timeseriesarchive.cpp
)
target_sources(tst_sourcecapture PRIVATE ../src/common/timelineintervaljson.cpp)
target_include_directories(tst_sourcecapture PRIVATE ../src)
target_link_libraries(tst_sourcecapture PRIVATE Qt6::Core Qt6::Test)

add_executable(tst_inputstreamregistry
    tst_inputstreamregistry.cpp
    ../src/audio/inputstreamregistry.cpp
    ../src/audio/stream.cpp
    ../src/audio/format.cpp
    ../src/audio/inputdevice.cpp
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
    ../src/assessment/assessment.cpp
    ../src/assessment/assessmenttext.cpp
    ../src/math/dose.cpp
    ../src/assessment/profiles/catalog.qrc
    ../src/worker/workerserver.cpp
    ../src/worker/workerserver.h
    ${OPENFORKMEASURE_WORKER_INPUT_SOURCES}
)
target_sources(tst_measurementworker PRIVATE ../src/common/timelineintervaljson.cpp ../src/common/workingfolder.cpp)
target_include_directories(tst_measurementworker PRIVATE ../src)
target_link_libraries(tst_measurementworker PRIVATE Qt6::Core Qt6::Network Qt6::Test)

add_executable(tst_workerclient
    tst_workerclient.cpp
    ../src/assessment/assessment.cpp
    ../src/assessment/assessmenttext.cpp
    ../src/math/dose.cpp
    ../src/assessment/profiles/catalog.qrc
    ../src/worker/workerserver.cpp
    ../src/worker/workerserver.h
    ../src/worker/workerclient.cpp
    ../src/worker/workerclient.h
    ../src/workspace/workspacevalues.cpp
    ../src/workspace/workspacevalues.h
    ${OPENFORKMEASURE_WORKER_INPUT_SOURCES}
)
target_sources(tst_workerclient PRIVATE ../src/common/timelineintervaljson.cpp ../src/common/workingfolder.cpp)
target_include_directories(tst_workerclient PRIVATE ../src)
target_link_libraries(tst_workerclient PRIVATE Qt6::Core Qt6::Network Qt6::Qml Qt6::Test)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_executable(tst_workerinput
        tst_workerinput.cpp
        ../src/assessment/assessment.cpp
        ../src/assessment/assessmenttext.cpp
        ../src/math/dose.cpp
        ../src/assessment/profiles/catalog.qrc
        ../src/worker/workerserver.cpp
        ../src/worker/workerclient.cpp
        ../src/workspace/workspacevalues.cpp
        ../src/workspace/workspacevalues.h
        ../src/audio/inputstreamregistry.cpp
        ${OPENFORKMEASURE_WORKER_INPUT_SOURCES}
    )
    target_sources(tst_workerinput PRIVATE ../src/common/timelineintervaljson.cpp ../src/common/workingfolder.cpp)
    target_include_directories(tst_workerinput PRIVATE ../src)
    target_link_libraries(tst_workerinput PRIVATE Qt6::Core Qt6::Network Qt6::Qml Qt6::Test)
    if(ANDROID)
        foreach(target tst_measurementworker tst_workerclient tst_workerinput)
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
endif()

openforkmeasure_add_app_test(tst_meterplot)
target_link_libraries(tst_meterplot PRIVATE Qt6::QuickTest)
add_test(NAME meterplot COMMAND tst_meterplot)
set_tests_properties(meterplot PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

openforkmeasure_add_app_test(tst_autoshot)
add_test(NAME autoshot COMMAND tst_autoshot)
set_tests_properties(autoshot PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

openforkmeasure_add_app_test(tst_remote)
add_test(NAME remote COMMAND tst_remote)
set_tests_properties(remote PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)

openforkmeasure_add_app_test(tst_commonui)
target_link_libraries(tst_commonui PRIVATE Qt6::Widgets)
add_test(NAME commonui COMMAND tst_commonui)
set_tests_properties(commonui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

openforkmeasure_add_app_test(tst_analysisui)
add_test(NAME analysisui COMMAND tst_analysisui)
set_tests_properties(analysisui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

openforkmeasure_add_app_test(tst_designui)
add_test(NAME designui COMMAND tst_designui)
set_tests_properties(designui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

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

add_executable(tst_commandline
    tst_commandline.cpp
    ../src/app/commandline.cpp
    ../src/app/commandline.h
    ../src/app/instanceguard.cpp
    ../src/app/instanceguard.h
    ../src/app/shutdownsignals.cpp
    ../src/app/shutdownsignals.h
    ../src/common/workingfolder.cpp
)
target_include_directories(tst_commandline PRIVATE ../src)
target_link_libraries(tst_commandline PRIVATE Qt6::Core Qt6::Test)
add_test(NAME commandline COMMAND tst_commandline)

add_executable(tst_formatter
    tst_formatter.cpp
    ../src/common/formatter.cpp
    ../src/common/formatter.h
)
target_include_directories(tst_formatter PRIVATE ../src)
target_link_libraries(tst_formatter PRIVATE Qt6::Core Qt6::Test)
add_test(NAME formatter COMMAND tst_formatter)

set(OPENFORKMEASURE_TEST_TARGETS
    tst_assessment tst_math tst_fouriertransform tst_dosecalculator tst_energyaccumulator tst_zleveldetector tst_iec tst_fieldcheckaccumulator tst_workspace
    tst_measurementui tst_timeseriesarchive tst_sampleblockqueue tst_blockenergywriter tst_eventaudio
    tst_sourcecapture tst_inputstreamregistry tst_outputstreamregistry tst_measurementworker tst_workerclient tst_measurementreport tst_templateengine
    tst_meterplot tst_autoshot tst_remote tst_shortcutregistry tst_settings tst_commandline
    tst_formatter
    tst_commonui tst_analysisui tst_designui
)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    list(APPEND OPENFORKMEASURE_TEST_TARGETS tst_workerinput)
endif()
foreach(test_target tst_eventaudio tst_sourcecapture
        tst_measurementworker tst_workerclient tst_workspace tst_measurementreport)
    target_sources(${test_target} PRIVATE ../src/storage/eventaudioarchive.cpp)
endforeach()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(tst_workerinput PRIVATE ../src/storage/eventaudioarchive.cpp)
endif()
foreach(test_target tst_workspace tst_measurementreport)
    target_sources(${test_target} PRIVATE ../src/common/wavfile.cpp)
endforeach()
target_sources(tst_workspace PRIVATE ../src/audio/capture/eventaudiorecorder.cpp)
foreach(test_target tst_zleveldetector tst_blockenergywriter tst_sourcecapture
        tst_measurementworker tst_workerclient)
    target_sources(${test_target} PRIVATE
        ../src/math/integration_tree.cpp
        ../src/math/leq.cpp
        ../src/math/meter.cpp
        ../src/math/weighting.cpp
        ../src/math/biquad.cpp
    )
endforeach()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(tst_workerinput PRIVATE
        ../src/math/integration_tree.cpp
        ../src/math/leq.cpp
        ../src/math/meter.cpp
        ../src/math/weighting.cpp
        ../src/math/biquad.cpp
    )
endif()
add_custom_target(OpenForkMeasureTests DEPENDS ${OPENFORKMEASURE_TEST_TARGETS})

if(OPENFORKMEASURE_ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "AppleClang|Clang|GNU")
    foreach(test_target IN LISTS OPENFORKMEASURE_TEST_TARGETS)
        target_compile_options(${test_target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${test_target} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()

add_test(NAME math COMMAND tst_math)
add_test(NAME fouriertransform COMMAND tst_fouriertransform)
add_test(NAME energyaccumulator COMMAND tst_energyaccumulator)
add_test(NAME zleveldetector COMMAND tst_zleveldetector)
add_test(NAME iec COMMAND tst_iec)
add_test(NAME fieldcheckaccumulator COMMAND tst_fieldcheckaccumulator)
add_test(NAME workspace COMMAND tst_workspace)
add_test(NAME measurementui COMMAND tst_measurementui)
add_test(NAME timeseriesarchive COMMAND tst_timeseriesarchive)
add_test(NAME sampleblockqueue COMMAND tst_sampleblockqueue)
add_test(NAME blockenergywriter COMMAND tst_blockenergywriter)
add_test(NAME eventaudio COMMAND tst_eventaudio)
add_test(NAME sourcecapture COMMAND tst_sourcecapture)
add_test(NAME inputstreamregistry COMMAND tst_inputstreamregistry)
add_test(NAME outputstreamregistry COMMAND tst_outputstreamregistry)
add_test(NAME measurementworker COMMAND tst_measurementworker)
add_test(NAME workerclient COMMAND tst_workerclient)
add_test(NAME measurementreport COMMAND tst_measurementreport)
add_test(NAME templateengine COMMAND tst_templateengine)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_test(NAME workerinput COMMAND tst_workerinput)
endif()
add_test(NAME settings COMMAND tst_settings)
set_tests_properties(settings PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
if(UNIX)
    find_program(OPENFORKMEASURE_REPORT_BASH bash)
    find_program(OPENFORKMEASURE_REPORT_PYTHON python3)
    if(OPENFORKMEASURE_REPORT_BASH AND OPENFORKMEASURE_REPORT_PYTHON)
        add_test(NAME qmlreport COMMAND "${OPENFORKMEASURE_REPORT_PYTHON}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tst_qmlreport.py")
        set_tests_properties(qmlreport PROPERTIES
            ENVIRONMENT "QML_REPORT_BASH=${OPENFORKMEASURE_REPORT_BASH}")
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(NAME linuxpackaging COMMAND "${CMAKE_COMMAND}"
                "-DPACKAGE_SCRIPT=${PROJECT_SOURCE_DIR}/scripts/package-linux.sh"
                "-DTEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/linuxpackaging"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tst_linuxpackaging.cmake")
        endif()
    endif()
endif()
set_tests_properties(measurementui PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
)
set_tests_properties(measurementreport PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

if(WIN32)
    target_link_libraries(tst_measurementworker PRIVATE ole32)
    target_link_libraries(tst_workerclient PRIVATE ole32)
    if(TARGET tst_workerinput)
        target_link_libraries(tst_workerinput PRIVATE ole32)
    endif()
    # qt_standard_project_setup() puts Windows executables into the build root, where
    # the app's windeployqt copy of Qt lives with only the native platform plugin.
    # Tests stay in their own directory and load Qt and OpenSSL from the kit instead.
    # The offscreen platform on Windows only searches <Qt>/lib/fonts, which Qt no
    # longer ships; without fonts text measures wrong and font fallback is very slow.
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" OPENFORKMEASURE_WINDOWS_FONT_DIR)
    foreach(test_target IN LISTS OPENFORKMEASURE_TEST_TARGETS)
        string(REGEX REPLACE "^tst_" "" test_name "${test_target}")
        set_target_properties(${test_target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        # Keep Qt Test diagnostics in CTest pipes rather than the Windows debugger.
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT
            "QT_FORCE_STDERR_LOGGING=1"
            "QT_QPA_FONTDIR=${OPENFORKMEASURE_WINDOWS_FONT_DIR}"
        )
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${OPENSSL_ROOT_DIR}/bin"
            "PATH=path_list_prepend:${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}"
        )
    endforeach()
endif()

if(OPENFORKMEASURE_ENABLE_SANITIZERS)
    # Instrumented Debug builds run several times slower than the timeouts assume.
    foreach(test_target IN LISTS OPENFORKMEASURE_TEST_TARGETS)
        string(REGEX REPLACE "^tst_" "" test_name "${test_target}")
        get_test_property(${test_name} TIMEOUT test_timeout)
        if(test_timeout)
            math(EXPR test_timeout "${test_timeout} * 3")
            set_tests_properties(${test_name} PROPERTIES TIMEOUT ${test_timeout})
        endif()
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT
            "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp")
    endforeach()
endif()
