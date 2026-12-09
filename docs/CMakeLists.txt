if(NOT NEXUSFORCE_BUILD_DOCS)
    message(STATUS "Skipping documentation build (NEXUSFORCE_BUILD_DOCS=OFF)")
    return()
endif()

find_package(Doxygen QUIET)

if(NOT DOXYGEN_FOUND)
     message(FATAL_ERROR "Doxygen not found. Please install Doxygen to build documentation.")
endif()

find_program(DOT_EXECUTABLE dot
        HINTS
        "${NEXUSFORCE_GRAPHVIZ_ROOT}/bin"
        "C:/Program Files/Graphviz/bin"
        "C:/Program Files (x86)/Graphviz/bin"
        "/usr/bin"
        "/usr/local/bin"
        DOC "Graphviz dot executable"
)

if(DOT_EXECUTABLE)
    set(HAVE_DOT "YES")
    message(STATUS "Found dot: ${DOT_EXECUTABLE}")
else()
    set(HAVE_DOT "NO")
    message(STATUS "dot not found - diagrams will be disabled")
endif()


set(DOXYGEN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/doxygen_output")
set(DOXYGEN_INPUT_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/../include")

configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/Doxyfile.in
        ${CMAKE_BINARY_DIR}/Doxyfile
        @ONLY
)

add_custom_target(doc
        COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_BINARY_DIR}/Doxyfile
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Generating API documentation with Doxygen"
        VERBATIM
)

set_target_properties(doc PROPERTIES FOLDER "utils")

find_package(Python3 QUIET COMPONENTS Interpreter)

if(Python3_FOUND)
    add_custom_target(update-mainpage
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/scripts/update_mainpage.py
                --readme ${CMAKE_SOURCE_DIR}/README.CN.md
                --output ${CMAKE_SOURCE_DIR}/docs/MAINPAGE.md
            DEPENDS
                ${CMAKE_SOURCE_DIR}/README.CN.md
                ${CMAKE_SOURCE_DIR}/scripts/update_mainpage.py
            COMMENT "Updating docs/MAINPAGE.md from README.CN.md"
            VERBATIM)
    add_dependencies(doc update-mainpage)
    set_target_properties(update-mainpage PROPERTIES FOLDER "utils")

    add_custom_command(TARGET doc POST_BUILD
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/scripts/generate_api_index.py
            ${DOXYGEN_OUTPUT_DIR}/xml
            ${CMAKE_SOURCE_DIR}/docs/ai/api_index.jsonl
        COMMENT "Generating AI agent API index (JSONL)"
    )
else()
    message(WARNING "Python3 not found — AI agent API index and docs/MAINPAGE.md will not be generated")
endif()

add_custom_target(doc-clean
        COMMAND ${CMAKE_COMMAND} -E remove_directory ${DOXYGEN_OUTPUT_DIR}
        COMMENT "Cleaning documentation output"
)

set_target_properties(doc-clean PROPERTIES FOLDER "utils")

message(STATUS "Doc Configuration:")
message(STATUS "Output directory:  ${DOXYGEN_OUTPUT_DIR}")
message(STATUS "Input directories: ${DOXYGEN_INPUT_DIRS}")
message(STATUS "")
message(STATUS "To generate documentation:")
message(STATUS "  make doc                 # Generate documentation")
message(STATUS "  make doc-clean           # Clean documentation output")
message(STATUS "")
message(STATUS "HTML documentation: ${DOXYGEN_OUTPUT_DIR}/html/index.html")
message(STATUS "XML documentation:  ${DOXYGEN_OUTPUT_DIR}/xml/")
message(STATUS "AI agent API index: ${CMAKE_SOURCE_DIR}/docs/ai/api_index.jsonl")
