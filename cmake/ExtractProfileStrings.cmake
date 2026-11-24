# lupdate does not read JSON. This script collects the texts of the built-in assessment profiles
# (name, scope, basis, legalStatus and instructions of src/assessment/profiles/catalog.json) and writes
# them as QT_TRANSLATE_NOOP entries of a C++ file that lupdate can read. Run with
#   cmake -DCATALOG=<catalog.json> -DOUTPUT=<generated .cpp> -P ExtractProfileStrings.cmake

cmake_minimum_required(VERSION 3.24)

if(NOT CATALOG OR NOT OUTPUT)
    message(FATAL_ERROR "ExtractProfileStrings.cmake needs -DCATALOG and -DOUTPUT.")
endif()

file(READ "${CATALOG}" json)
string(JSON profileCount LENGTH "${json}")

set(entries "")
# Appends the text at the JSON path given by the remaining arguments as one entry.
function(add_entry)
    string(JSON text GET "${json}" ${ARGN})
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\\\"" text "${text}")
    string(REPLACE "\n" "\\n" text "${text}")
    string(REPLACE "\t" "\\t" text "${text}")
    string(APPEND entries "    QT_TRANSLATE_NOOP(\"profile\", \"${text}\"),\n")
    set(entries "${entries}" PARENT_SCOPE)
endfunction()

math(EXPR lastProfile "${profileCount} - 1")
foreach(profile RANGE ${lastProfile})
    foreach(key name scope basis legalStatus)
        string(JSON type ERROR_VARIABLE ignored TYPE "${json}" ${profile} ${key})
        if("${type}" STREQUAL "STRING")
            add_entry(${profile} ${key})
        endif()
    endforeach()
    string(JSON instructionCount ERROR_VARIABLE ignored LENGTH "${json}" ${profile} instructions)
    if(instructionCount GREATER 0)
        math(EXPR lastInstruction "${instructionCount} - 1")
        foreach(instruction RANGE ${lastInstruction})
            add_entry(${profile} instructions ${instruction})
        endforeach()
    endif()
endforeach()

set(content "// Generated from the texts of src/assessment/profiles/catalog.json; do not edit.\n")
string(APPEND content "static const char *const ProfileCatalogTexts[] = {\n${entries}};\n")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" existing)
endif()
if(NOT "${existing}" STREQUAL "${content}")
    file(WRITE "${OUTPUT}" "${content}")
endif()
