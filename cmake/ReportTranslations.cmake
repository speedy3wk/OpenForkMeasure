# Report texts are translated through Qt Linguist catalogs, translations/report_<language>.ts.
# English is the source language and needs no catalog; every catalog adds a report language.

file(GLOB OPENFORKMEASURE_REPORT_TS_FILES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/translations/report_*.ts")
file(GLOB OPENFORKMEASURE_REPORT_TRANSLATION_SOURCES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/report/*.cpp"
    "${PROJECT_SOURCE_DIR}/src/report/*.h")

# lupdate does not read the HTML templates: their {{tr "..."}} texts are written to a generated C++
# file that is passed to lupdate together with src/report.
file(GLOB OPENFORKMEASURE_REPORT_TEMPLATES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/report/templates/*.html")
set(OPENFORKMEASURE_REPORT_TEMPLATE_STRINGS "${CMAKE_BINARY_DIR}/report_template_strings.cpp")
set(OPENFORKMEASURE_REPORT_EXTRACT_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/ExtractReportTemplateStrings.cmake")
add_custom_command(
    OUTPUT "${OPENFORKMEASURE_REPORT_TEMPLATE_STRINGS}"
    COMMAND "${CMAKE_COMMAND}"
        "-DTEMPLATE_DIR=${PROJECT_SOURCE_DIR}/src/report/templates"
        "-DOUTPUT=${OPENFORKMEASURE_REPORT_TEMPLATE_STRINGS}"
        -P "${OPENFORKMEASURE_REPORT_EXTRACT_SCRIPT}"
    DEPENDS ${OPENFORKMEASURE_REPORT_TEMPLATES} "${OPENFORKMEASURE_REPORT_EXTRACT_SCRIPT}"
    COMMENT "Extracting the report template texts"
    VERBATIM
)
add_custom_target(report_template_strings DEPENDS "${OPENFORKMEASURE_REPORT_TEMPLATE_STRINGS}")

# The global target update_translations regenerates the catalogs from src/report and the templates.
qt_add_lupdate(
    TS_FILES ${OPENFORKMEASURE_REPORT_TS_FILES}
    SOURCES ${OPENFORKMEASURE_REPORT_TRANSLATION_SOURCES} "${OPENFORKMEASURE_REPORT_TEMPLATE_STRINGS}"
    LUPDATE_TARGET report_lupdate
    OPTIONS -no-obsolete -sort-messages -locations none
)
add_dependencies(report_lupdate report_template_strings)

# Compiles the catalogs into the resource prefix /i18n of `target`.
function(openforkmeasure_add_report_translations target)
    set(qm_directory "${CMAKE_CURRENT_BINARY_DIR}/${target}_translations")
    qt_add_lrelease(
        TS_FILES ${OPENFORKMEASURE_REPORT_TS_FILES}
        QM_OUTPUT_DIRECTORY "${qm_directory}"
        QM_FILES_OUTPUT_VARIABLE qm_files
        LRELEASE_TARGET ${target}_translations
        EXCLUDE_FROM_ALL
        NO_GLOBAL_TARGET
    )
    qt_add_resources(${target} ${target}_report_translations
        PREFIX /i18n
        BASE "${qm_directory}"
        FILES ${qm_files}
    )
    add_dependencies(${target} ${target}_translations)
endfunction()
