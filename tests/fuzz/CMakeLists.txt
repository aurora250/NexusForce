option(NEXUSFORCE_BUILD_FUZZERS "Build libFuzzer targets for HTTP parsers" OFF)

if(NOT NEXUSFORCE_BUILD_FUZZERS)
    return()
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(WARNING "NEXUSFORCE_BUILD_FUZZERS requires Clang with libFuzzer; skipping fuzzer targets")
    return()
endif()

if(NOT TARGET NexusForce::NexusForce)
    message(WARNING "NexusForce::NexusForce target not found; add_subdirectory(tests/fuzz) after the library target")
    return()
endif()

if(WIN32)
    set(_nexusforce_fuzz_sanitizers_default "fuzzer")
else()
    set(_nexusforce_fuzz_sanitizers_default "fuzzer,address,undefined")
endif()
set(NEXUSFORCE_FUZZ_SANITIZERS
        "${_nexusforce_fuzz_sanitizers_default}"
        CACHE STRING "Sanitizer list passed to -fsanitize for the fuzzer targets")
unset(_nexusforce_fuzz_sanitizers_default)

include(CheckCXXSourceCompiles)
set(_nexusforce_try_compile_target_type "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
check_cxx_source_compiles("int main() { return 0; }" NEXUSFORCE_HAS_FUZZ_SANITIZERS)
unset(CMAKE_REQUIRED_FLAGS)
set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_nexusforce_try_compile_target_type}")
unset(_nexusforce_try_compile_target_type)
if(NOT NEXUSFORCE_HAS_FUZZ_SANITIZERS)
    message(WARNING
            "Compiler does not accept -fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}; skipping fuzzer targets")
    return()
endif()

set(_nexusforce_fuzz_flags "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}" "-fno-omit-frame-pointer" "-g")

foreach(name header chunked hpack websocket grpc)
    set(target "fuzz_http_${name}")
    add_executable(${target} "fuzz_http_${name}.cpp")
    target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
    target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
    if(WIN32)
        set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
    set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")
endforeach()

unset(_nexusforce_fuzz_flags)
