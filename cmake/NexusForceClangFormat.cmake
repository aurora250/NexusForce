if(NOT NEXUSFORCE_FORMAT)
    return()
endif()

find_program(CLANG_FORMAT_EXECUTABLE
        NAMES clang-format-19 clang-format
        DOC "clang-format 19 executable"
)

if(NOT CLANG_FORMAT_EXECUTABLE)
    message(WARNING "clang-format not found. Code formatting targets will not be available.")
    return()
endif()

execute_process(
        COMMAND "${CLANG_FORMAT_EXECUTABLE}" --version
        OUTPUT_VARIABLE CLANG_FORMAT_VERSION_OUTPUT
        ERROR_QUIET
        OUTPUT_STRIP_TRAILING_WHITESPACE
)

# The formatting baseline is clang-format 19 (also used by CI). Newer major
# versions hardcode spacing changes that cannot be disabled in .clang-format.
if(CLANG_FORMAT_VERSION_OUTPUT MATCHES "clang-format version ([0-9]+)\\.")
    set(CLANG_FORMAT_MAJOR_VERSION "${CMAKE_MATCH_1}")
else()
    set(CLANG_FORMAT_MAJOR_VERSION "")
endif()
if(NOT CLANG_FORMAT_MAJOR_VERSION STREQUAL "19")
    message(WARNING
            "Formatting requires clang-format 19; found '${CLANG_FORMAT_VERSION_OUTPUT}'. "
            "Disable NEXUSFORCE_FORMAT or install clang-format 19 to use the format target.")
    return()
endif()

message(STATUS "Found clang-format: ${CLANG_FORMAT_EXECUTABLE} (${CLANG_FORMAT_VERSION_OUTPUT})")

file(GLOB_RECURSE NEXUSFORCE_FORMAT_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/benchmark/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/*.hpp"
)

list(FILTER NEXUSFORCE_FORMAT_SOURCES EXCLUDE REGEX ".*/build/.*")
list(FILTER NEXUSFORCE_FORMAT_SOURCES EXCLUDE REGEX ".*/vcpkg_installed/.*")

list(LENGTH NEXUSFORCE_FORMAT_SOURCES NUM_SOURCES)
message(STATUS "Found ${NUM_SOURCES} source files for formatting")

if(NUM_SOURCES EQUAL 0)
    message(STATUS "No source files found for formatting. Skipping format targets.")
    return()
endif()

list(JOIN NEXUSFORCE_FORMAT_SOURCES "\n" NEXUSFORCE_FORMAT_SOURCE_LIST)
set(NEXUSFORCE_FORMAT_FILE_LIST "${CMAKE_CURRENT_BINARY_DIR}/nexusforce-format-files.txt")
file(WRITE "${NEXUSFORCE_FORMAT_FILE_LIST}" "${NEXUSFORCE_FORMAT_SOURCE_LIST}\n")

add_custom_target(format
        COMMAND ${CLANG_FORMAT_EXECUTABLE} -style=file -i "--files=${NEXUSFORCE_FORMAT_FILE_LIST}"
        COMMENT "Formatting ${NUM_SOURCES} files with ${CLANG_FORMAT_EXECUTABLE}..."
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        VERBATIM
)
set_target_properties(format PROPERTIES FOLDER "utils")
