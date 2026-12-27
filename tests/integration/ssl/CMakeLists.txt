cmake_minimum_required(VERSION 3.20)

project(NexusForceSslInteropProbe LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(NexusForce REQUIRED)

add_executable(interop_probe interop_probe.cpp)
target_link_libraries(interop_probe PRIVATE NexusForce::NexusForce)
if(COMMAND nexusforce_compiler_options)
    nexusforce_compiler_options(interop_probe)
endif()
if(COMMAND nexusforce_deploy_runtime)
    nexusforce_deploy_runtime(interop_probe)
endif()

set_target_properties(interop_probe PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
