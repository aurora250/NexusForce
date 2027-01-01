add_executable(NexusForceIntegrationTest
        main.cpp
        test_db.cpp
        test_dns_process.cpp
        test_dns_resolver.cpp
        test_smtp_server.cpp
        test_http.cpp
        test_http2_grpc_component_integration.cpp
        test_http_websocket_integration.cpp
        test_network_socket.cpp
        test_ssl_socket.cpp
        test_tcp_socket.cpp
)

target_link_libraries(NexusForceIntegrationTest PRIVATE NexusForce::NexusForce)
target_include_directories(NexusForceIntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
nexusforce_compiler_options(NexusForceIntegrationTest)
target_link_libraries(NexusForceIntegrationTest PRIVATE GTest::gtest)

enable_testing()
add_test(NAME NexusForceIntegrationTest COMMAND NexusForceIntegrationTest)
set_target_properties(NexusForceIntegrationTest PROPERTIES FOLDER "tests")

add_executable(NexusForceHttpStressTest
        main.cpp
        test_http_stress.cpp
)
target_link_libraries(NexusForceHttpStressTest PRIVATE NexusForce::NexusForce GTest::gtest)
target_include_directories(NexusForceHttpStressTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
nexusforce_compiler_options(NexusForceHttpStressTest)
add_test(NAME NexusForceHttpStressTest COMMAND NexusForceHttpStressTest)
set_tests_properties(NexusForceHttpStressTest PROPERTIES TIMEOUT 120 LABELS "http;stress")
set_target_properties(NexusForceHttpStressTest PROPERTIES FOLDER "tests")

add_executable(NexusForceHttpInteropTest
        main.cpp
        test_http_process.cpp
)
target_link_libraries(NexusForceHttpInteropTest PRIVATE NexusForce::NexusForce GTest::gtest)
target_include_directories(NexusForceHttpInteropTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_definitions(NexusForceHttpInteropTest PRIVATE
        NEFORCE_TEST_RESOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../resource")
nexusforce_compiler_options(NexusForceHttpInteropTest)
add_test(NAME NexusForceHttpInteropTest COMMAND NexusForceHttpInteropTest)
set_target_properties(NexusForceHttpInteropTest PROPERTIES FOLDER "tests")

add_executable(NexusForceFtpInteropTest
        main.cpp
        test_ftp_process.cpp
)
target_link_libraries(NexusForceFtpInteropTest PRIVATE NexusForce::NexusForce GTest::gtest)
nexusforce_compiler_options(NexusForceFtpInteropTest)
target_include_directories(NexusForceFtpInteropTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
add_test(NAME NexusForceFtpInteropTest COMMAND NexusForceFtpInteropTest)
set_target_properties(NexusForceFtpInteropTest PROPERTIES FOLDER "tests")

add_executable(NexusForceFtpServerTest
        main.cpp
        test_ftp_server.cpp
)
target_link_libraries(NexusForceFtpServerTest PRIVATE NexusForce::NexusForce GTest::gtest)
target_include_directories(NexusForceFtpServerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
nexusforce_compiler_options(NexusForceFtpServerTest)
add_test(NAME NexusForceFtpServerTest COMMAND NexusForceFtpServerTest)
set_target_properties(NexusForceFtpServerTest PROPERTIES FOLDER "tests")

add_executable(NexusForceFtpExternalTest
        main.cpp
        test_ftp_external.cpp
)
target_link_libraries(NexusForceFtpExternalTest PRIVATE NexusForce::NexusForce GTest::gtest)
target_include_directories(NexusForceFtpExternalTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
nexusforce_compiler_options(NexusForceFtpExternalTest)
add_test(NAME NexusForceFtpExternalTest COMMAND NexusForceFtpExternalTest)
set_target_properties(NexusForceFtpExternalTest PROPERTIES FOLDER "tests")

add_executable(NexusForceDnsInteropTest
        main.cpp
        test_dns_external.cpp
)
target_link_libraries(NexusForceDnsInteropTest PRIVATE NexusForce::NexusForce GTest::gtest)
target_include_directories(NexusForceDnsInteropTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
nexusforce_compiler_options(NexusForceDnsInteropTest)
add_test(NAME NexusForceDnsInteropTest COMMAND NexusForceDnsInteropTest)
set_target_properties(NexusForceDnsInteropTest PROPERTIES FOLDER "tests")

add_executable(NexusForceFtpAsyncTest
        main.cpp
        test_ftp_async.cpp
)
target_link_libraries(NexusForceFtpAsyncTest PRIVATE NexusForce::NexusForce GTest::gtest)
target_include_directories(NexusForceFtpAsyncTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
nexusforce_compiler_options(NexusForceFtpAsyncTest)
add_test(NAME NexusForceFtpAsyncTest COMMAND NexusForceFtpAsyncTest)
set_target_properties(NexusForceFtpAsyncTest PROPERTIES FOLDER "tests")

if(NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE)
    set(_nexusforce_override_test_ready ON)
    if(NEXUSFORCE_GTEST_IS_SHARED AND WIN32 AND NOT NEXUSFORCE_OVERRIDE_TEST_WITH_SHARED_GTEST)
        set(_nexusforce_override_test_ready OFF)
        message(STATUS
                "Skipping NexusForceAllocatorOverrideTest: GTest is a shared library, so the process would mix "
                "the memory pool with the C runtime heap. Point -DNEXUSFORCE_GOOGLETEST_SOURCE_DIR at a "
                "googletest source tree, or pass -DNEXUSFORCE_OVERRIDE_TEST_WITH_SHARED_GTEST=ON to build it anyway.")
    elseif(NEXUSFORCE_GTEST_IS_SHARED AND WIN32)
        message(WARNING
                "NexusForceAllocatorOverrideTest replaces operator new in the test executable while gtest.dll "
                "keeps the C runtime heap; the debug heap rejects blocks crossing that boundary. "
                "Build the tests against a static GTest (e.g. an x64-windows-static-md install) to run it.")
    endif()
    if(NOT _nexusforce_override_test_ready)
        return()
    endif()
    add_executable(NexusForceAllocatorOverrideTest
            main.cpp
            test_allocator_override.cpp
            $<TARGET_OBJECTS:NexusForceMemoryPoolOverride>
    )
    target_link_libraries(NexusForceAllocatorOverrideTest PRIVATE NexusForce::NexusForce GTest::gtest)
    target_compile_definitions(NexusForceAllocatorOverrideTest PRIVATE NEFORCE_USING_MEMORY_POOL_OVERRIDE)
    nexusforce_compiler_options(NexusForceAllocatorOverrideTest)
    add_test(NAME NexusForceAllocatorOverrideTest COMMAND NexusForceAllocatorOverrideTest)
    set_target_properties(NexusForceAllocatorOverrideTest PROPERTIES FOLDER "tests")
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(TARGET NexusLift AND Python3_Interpreter_FOUND)
    message(STATUS "Registering NexusLiftFixtureTest (requires Python3 jsonschema, clang++ 21.1.8, Lean 4.37.1 and NexusForceProofs)")
    add_test(NAME NexusLiftFixtureTest
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/NexusLift/tests/run_p1_fixtures.py
                    --tool $<TARGET_FILE:NexusLift>
                    --out ${CMAKE_SOURCE_DIR}/.tmp/nexuslift-ctest
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_tests_properties(NexusLiftFixtureTest PROPERTIES
            TIMEOUT 2400
            LABELS "nexuslift;tool")
else()
    message(STATUS "Skipping NexusLiftFixtureTest: Python3 or NexusLift target is unavailable")
endif()
