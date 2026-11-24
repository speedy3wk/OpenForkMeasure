# Report texts are translated through Qt Linguist catalogs, translations/report_<language>.ts.
# English is the source language and needs no catalog; every catalog adds a report language.

file(GLOB OPENFORKMEASURE_REPORT_TS_FILES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/translations/report_*.ts")
file(GLOB OPENFORKMEASURE_REPORT_TRANSLATION_SOURCES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/report/*.cpp"
    "${PROJECT_SOURCE_DIR}/src/report/*.h")

# The global target update_translations regenerates the catalogs from src/report.
qt_add_lupdate(
    TS_FILES ${OPENFORKMEASURE_REPORT_TS_FILES}
    SOURCES ${OPENFORKMEASURE_REPORT_TRANSLATION_SOURCES}
    OPTIONS -no-obsolete -sort-messages -locations none
)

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
