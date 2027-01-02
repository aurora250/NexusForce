option(NEXUSFORCE_BUILD_FUZZERS "Build libFuzzer targets for protocol parsers" OFF)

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

foreach(name dns_message dns_response)
    set(target "fuzz_${name}")
    add_executable(${target} "fuzz_${name}.cpp")
    target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
    target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
    if(WIN32)
        set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
    set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")
endforeach()

foreach(name mime policy security)
    set(target "fuzz_smtp_${name}")
    add_executable(${target} "fuzz_smtp_${name}.cpp")
    target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
    target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
    if(WIN32)
        set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
    set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")
endforeach()

foreach(name tls_extensions tls_record)
    set(target "fuzz_${name}")
    add_executable(${target} "fuzz_${name}.cpp"
            ${PROJECT_SOURCE_DIR}/src/network/ssl/tls_crypto.cpp)
    target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
    target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
    if(WIN32)
        set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
    set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")
endforeach()

set(target "fuzz_dtls_record")
add_executable(${target} "fuzz_dtls_record.cpp"
        ${PROJECT_SOURCE_DIR}/src/network/ssl/tls_crypto.cpp
        ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls_record.cpp
        ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls13_record.cpp)
target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
target_compile_features(${target} PRIVATE cxx_std_20)
target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
if(WIN32)
    set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()
set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")

set(target "fuzz_x509_parse")
add_executable(${target} "fuzz_x509_parse.cpp"
        ${PROJECT_SOURCE_DIR}/src/core/crypto/x509.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/key.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/asn1.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/pem.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/curve25519.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/ed448.cpp)
target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
target_compile_features(${target} PRIVATE cxx_std_20)
target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
if(WIN32)
    set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()
set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")

# The handshake state-machine targets drive the real TLS/DTLS connection code through a
# socketpair instead of a live network peer. Compile the SSL implementation into the target
# so coverage and sanitizers apply to the parser/state-machine translation units.
if(NOT WIN32)
    set(_nexusforce_fuzz_ssl_sources
            ${PROJECT_SOURCE_DIR}/src/network/ssl/ssl_stream.cpp
            ${PROJECT_SOURCE_DIR}/src/network/ssl/tls_connection.cpp
            ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls_connection.cpp
            ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls13_connection.cpp
            ${PROJECT_SOURCE_DIR}/src/network/ssl/tls_crypto.cpp
            ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls_record.cpp
            ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls13_record.cpp)
    foreach(name tls_handshake_server tls_handshake_client dtls_handshake)
        set(target "fuzz_${name}")
        add_executable(${target} "fuzz_${name}.cpp" ${_nexusforce_fuzz_ssl_sources})
        target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
        target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
        target_compile_definitions(${target} PRIVATE
                NEFORCE_TEST_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/tests/resource")
        set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")
    endforeach()
    unset(_nexusforce_fuzz_ssl_sources)
else()
    message(STATUS "Skipping TLS/DTLS handshake fuzzers on Windows: they require POSIX socketpair")
endif()

set(target "fuzz_x509_store")
add_executable(${target} "fuzz_x509_store.cpp"
        ${PROJECT_SOURCE_DIR}/src/core/crypto/x509.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/x509_store.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/crl.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/ocsp.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/key.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/asn1.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/pem.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/curve25519.cpp
        ${PROJECT_SOURCE_DIR}/src/core/crypto/ed448.cpp)
target_link_libraries(${target} PRIVATE NexusForce::NexusForce)
target_compile_features(${target} PRIVATE cxx_std_20)
target_compile_options(${target} PRIVATE ${_nexusforce_fuzz_flags})
target_link_options(${target} PRIVATE "-fsanitize=${NEXUSFORCE_FUZZ_SANITIZERS}")
target_compile_definitions(${target} PRIVATE
        NEFORCE_TEST_RESOURCE_DIR="${PROJECT_SOURCE_DIR}/tests/resource")
if(WIN32)
    set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()
set_target_properties(${target} PROPERTIES FOLDER "tests/fuzz")

unset(_nexusforce_fuzz_flags)
