if(NOT DEFINED CLANG_TIDY_EXECUTABLE OR NOT DEFINED SOURCE_FILE OR NOT DEFINED STAMP_FILE
        OR NOT DEFINED BINARY_DIR OR NOT DEFINED SOURCE_DIR OR NOT DEFINED CLANG_TIDY_CONFIG)
    message(FATAL_ERROR "RunClangTidy.cmake: CLANG_TIDY_EXECUTABLE, SOURCE_FILE, STAMP_FILE, "
                        "BINARY_DIR, SOURCE_DIR and CLANG_TIDY_CONFIG are required")
endif()

execute_process(
        COMMAND "${CLANG_TIDY_EXECUTABLE}"
                "--config-file=${CLANG_TIDY_CONFIG}"
                "--extra-arg=-w"
                "-p" "${BINARY_DIR}"
                "${SOURCE_FILE}"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE tidy_result
        OUTPUT_VARIABLE tidy_stdout
        ERROR_VARIABLE tidy_stderr
)

if(tidy_stdout)
    message("${tidy_stdout}")
endif()
if(tidy_stderr)
    message("${tidy_stderr}")
endif()

if(NOT tidy_result EQUAL 0)
    file(REMOVE "${STAMP_FILE}")
    message(FATAL_ERROR "clang-tidy failed for ${SOURCE_FILE} (exit code ${tidy_result})")
endif()

set(tidy_output "${tidy_stdout}\n${tidy_stderr}")
if(tidy_output MATCHES ":[0-9]+:[0-9]+: (warning|error):")
    file(REMOVE "${STAMP_FILE}")
    message(STATUS "clang-tidy reported diagnostics; ${SOURCE_FILE} will be checked again next build")
    return()
endif()

file(TOUCH "${STAMP_FILE}")
