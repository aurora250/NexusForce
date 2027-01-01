include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/NexusForceCompilerOptions.cmake)

set(NEXUSLIFT_VERSION "0.1.0-stage2")
execute_process(
    COMMAND git -C ${CMAKE_CURRENT_SOURCE_DIR}/../.. rev-parse HEAD
    OUTPUT_VARIABLE NEXUSLIFT_SOURCE_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT NEXUSLIFT_SOURCE_COMMIT)
    set(NEXUSLIFT_SOURCE_COMMIT "unknown")
endif()

add_executable(NexusLift
    src/NexusLift.cpp
    src/NexusLiftCommon.cpp
    src/NexusLiftFrontend.cpp
    src/NexusLiftCanonical.cpp
    src/NexusLiftContract.cpp
    src/NexusLiftLean.cpp
    src/NexusLiftBundle.cpp
    src/NexusLiftLift.cpp
)
target_compile_definitions(NexusLift PRIVATE
    NEXUSLIFT_VERSION="${NEXUSLIFT_VERSION}"
    NEXUSLIFT_SOURCE_COMMIT="${NEXUSLIFT_SOURCE_COMMIT}"
)
add_executable(NexusForce::NexusLift ALIAS NexusLift)
target_link_libraries(NexusLift PRIVATE NexusForce::NexusForce)
nexusforce_compiler_options(NexusLift)

set_target_properties(NexusLift PROPERTIES
    INSTALL_RPATH "$ORIGIN/../../${CMAKE_INSTALL_LIBDIR}"
)
set_target_properties(NexusLift PROPERTIES FOLDER "toolkits")

install(TARGETS NexusLift
        EXPORT NexusForceTargets
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        CONFIGURATIONS Release
)
