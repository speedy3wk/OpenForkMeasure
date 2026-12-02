# Each directory is a static QML module; the executable links their plugins.
function(openforkmeasure_add_qml_module target uri)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "DEPENDS")
    file(GLOB qml_files CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/*.qml")
    qt_add_library(${target} STATIC)
    qt_add_qml_module(${target} URI ${uri} QML_FILES ${qml_files})
    target_link_libraries(${target} PRIVATE Qt6::Quick Qt6::QuickControls2 OpenForkMeasureCore ${arg_DEPENDS})
endfunction()

add_subdirectory(Design)
add_subdirectory(Elements)
add_subdirectory(Menu)
add_subdirectory(Checks)
add_subdirectory(Plot)
add_subdirectory(Meters)
add_subdirectory(Charts)
add_subdirectory(Generator)
add_subdirectory(Remote)
add_subdirectory(Source)
add_subdirectory(Measurements)
add_subdirectory(Analysis)

openforkmeasure_add_qml_module(OpenForkMeasureApp OpenForkMeasure.App
    DEPENDS OpenForkMeasureDesign OpenForkMeasureElements OpenForkMeasureMenu OpenForkMeasureChecks
        OpenForkMeasureMeasurements OpenForkMeasureSource OpenForkMeasurePlot OpenForkMeasureMeters OpenForkMeasureCharts OpenForkMeasureAnalysis)

# Linking a static plugin target also links its generated Q_IMPORT_PLUGIN initializer.
add_library(OpenForkMeasureQmlPlugins INTERFACE)
target_link_libraries(OpenForkMeasureQmlPlugins INTERFACE
    OpenForkMeasureCoreplugin
    OpenForkMeasureDesignplugin
    OpenForkMeasureElementsplugin
    OpenForkMeasureMenuplugin
    OpenForkMeasureChecksplugin
    OpenForkMeasureMeasurementsplugin
    OpenForkMeasureSourceplugin
    OpenForkMeasurePlotplugin
    OpenForkMeasureMetersplugin
    OpenForkMeasureChartsplugin
    OpenForkMeasureGeneratorplugin
    OpenForkMeasureRemoteplugin
    OpenForkMeasureAnalysisplugin
    OpenForkMeasureAppplugin
    OpenForkMeasureCore
)
