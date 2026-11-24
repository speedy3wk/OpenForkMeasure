# Report texts are translated through Qt Linguist catalogs, translations/report_<language>.ts; the texts
# of the built-in assessment profiles are in translations/profile_<language>.ts. English is the source
# language and needs no catalog; every other language has both catalogs.

# The languages with catalogs. This is the only list: the catalogs that lupdate updates and the catalogs
# that are compiled into the application derive from it.
set(REPORT_LANGUAGES de nl fr it sv es pt)

# A language is shipped when both of its catalogs have a translation for every message. The catalogs of the
# other languages are kept up to date by lupdate but are not compiled, so an empty translation is never shipped.
function(openforkmeasure_catalog_is_complete path result)
    set(${result} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${path}")
        return()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" content)
    string(FIND "${content}" "<message" first_message)
    if(first_message EQUAL -1)
        return()
    endif()
    if(content MATCHES "<translation[^>]*type=\"(unfinished|vanished|obsolete)\""
            OR content MATCHES "<translation[^>]*/>"
            OR content MATCHES "<translation[^>]*></translation>"
            OR content MATCHES "<numerusform[^>]*/>"
            OR content MATCHES "<numerusform[^>]*></numerusform>")
        return()
    endif()
    set(${result} TRUE PARENT_SCOPE)
endfunction()

set(OPENFORKMEASURE_REPORT_ALL_TS_FILES)
set(OPENFORKMEASURE_PROFILE_ALL_TS_FILES)
set(OPENFORKMEASURE_REPORT_TS_FILES)
set(OPENFORKMEASURE_PROFILE_TS_FILES)
set(OPENFORKMEASURE_SHIPPED_LANGUAGES)
set(OPENFORKMEASURE_UNSHIPPED_LANGUAGES)
foreach(language IN LISTS REPORT_LANGUAGES)
    set(report_ts "${PROJECT_SOURCE_DIR}/translations/report_${language}.ts")
    set(profile_ts "${PROJECT_SOURCE_DIR}/translations/profile_${language}.ts")
    list(APPEND OPENFORKMEASURE_REPORT_ALL_TS_FILES "${report_ts}")
    list(APPEND OPENFORKMEASURE_PROFILE_ALL_TS_FILES "${profile_ts}")
    openforkmeasure_catalog_is_complete("${report_ts}" report_complete)
    openforkmeasure_catalog_is_complete("${profile_ts}" profile_complete)
    if(report_complete AND profile_complete)
        list(APPEND OPENFORKMEASURE_REPORT_TS_FILES "${report_ts}")
        list(APPEND OPENFORKMEASURE_PROFILE_TS_FILES "${profile_ts}")
        list(APPEND OPENFORKMEASURE_SHIPPED_LANGUAGES ${language})
    else()
        list(APPEND OPENFORKMEASURE_UNSHIPPED_LANGUAGES ${language})
    endif()
endforeach()
list(JOIN OPENFORKMEASURE_SHIPPED_LANGUAGES " " shipped_text)
list(JOIN OPENFORKMEASURE_UNSHIPPED_LANGUAGES " " unshipped_text)
message(STATUS "Report languages shipped: en ${shipped_text}")
if(unshipped_text)
    message(STATUS "Report languages not shipped (untranslated messages): ${unshipped_text}")
endif()

file(GLOB OPENFORKMEASURE_REPORT_TRANSLATION_SOURCES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/report/*.cpp"
    "${PROJECT_SOURCE_DIR}/src/report/*.h"
    "${PROJECT_SOURCE_DIR}/src/assessment/assessmenttext.cpp")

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

# lupdate does not read JSON either: the texts of the built-in profiles are written to a generated C++
# file in the same way.
set(OPENFORKMEASURE_PROFILE_CATALOG "${PROJECT_SOURCE_DIR}/src/assessment/profiles/catalog.json")
set(OPENFORKMEASURE_PROFILE_STRINGS "${CMAKE_BINARY_DIR}/profile_catalog_strings.cpp")
set(OPENFORKMEASURE_PROFILE_EXTRACT_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/ExtractProfileStrings.cmake")
add_custom_command(
    OUTPUT "${OPENFORKMEASURE_PROFILE_STRINGS}"
    COMMAND "${CMAKE_COMMAND}"
        "-DCATALOG=${OPENFORKMEASURE_PROFILE_CATALOG}"
        "-DOUTPUT=${OPENFORKMEASURE_PROFILE_STRINGS}"
        -P "${OPENFORKMEASURE_PROFILE_EXTRACT_SCRIPT}"
    DEPENDS "${OPENFORKMEASURE_PROFILE_CATALOG}" "${OPENFORKMEASURE_PROFILE_EXTRACT_SCRIPT}"
    COMMENT "Extracting the profile texts"
    VERBATIM
)
add_custom_target(profile_catalog_strings DEPENDS "${OPENFORKMEASURE_PROFILE_STRINGS}")

# The global target update_translations regenerates the catalogs: report_<language>.ts from src/report and
# the templates, profile_<language>.ts from the profile catalog.
qt_add_lupdate(
    TS_FILES ${OPENFORKMEASURE_REPORT_ALL_TS_FILES}
    SOURCES ${OPENFORKMEASURE_REPORT_TRANSLATION_SOURCES} "${OPENFORKMEASURE_REPORT_TEMPLATE_STRINGS}"
    LUPDATE_TARGET report_lupdate
    OPTIONS -no-obsolete -sort-messages -locations none
)
add_dependencies(report_lupdate report_template_strings)
qt_add_lupdate(
    TS_FILES ${OPENFORKMEASURE_PROFILE_ALL_TS_FILES}
    SOURCES "${OPENFORKMEASURE_PROFILE_STRINGS}"
    LUPDATE_TARGET profile_lupdate
    OPTIONS -no-obsolete -sort-messages -locations none
)
add_dependencies(profile_lupdate profile_catalog_strings)

# Compiles the catalogs into the resource prefix /i18n of `target`. The catalogs listed after
# EXTRA_PROFILE_TS are compiled into every profile catalog of `target` in addition (test texts).
function(openforkmeasure_add_report_translations target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "EXTRA_PROFILE_TS")
    set(qm_directory "${CMAKE_CURRENT_BINARY_DIR}/${target}_translations")
    qt_add_lrelease(
        TS_FILES ${OPENFORKMEASURE_REPORT_TS_FILES}
        QM_OUTPUT_DIRECTORY "${qm_directory}"
        QM_FILES_OUTPUT_VARIABLE report_qm_files
        LRELEASE_TARGET ${target}_report_catalogs
        EXCLUDE_FROM_ALL
        NO_GLOBAL_TARGET
    )
    qt_add_lrelease(
        TS_FILES ${OPENFORKMEASURE_PROFILE_TS_FILES}
        QM_OUTPUT_DIRECTORY "${qm_directory}"
        QM_FILES_OUTPUT_VARIABLE profile_qm_files
        LRELEASE_TARGET ${target}_profile_catalogs
        OPTIONS ${arg_EXTRA_PROFILE_TS}
        EXCLUDE_FROM_ALL
        NO_GLOBAL_TARGET
    )
    qt_add_resources(${target} ${target}_report_translations
        PREFIX /i18n
        BASE "${qm_directory}"
        FILES ${report_qm_files} ${profile_qm_files}
    )
    add_dependencies(${target} ${target}_report_catalogs ${target}_profile_catalogs)
endfunction()
