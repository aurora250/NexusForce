cmake_minimum_required(VERSION 3.21)

if(POLICY CMP0218)
    cmake_policy(SET CMP0218 NEW)
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

file(READ "config.json" JSON_CONTENT)


if(WIN32)
    string(JSON CONFIG_GRAPHVIZ_ROOT ERROR_VARIABLE _config_graphviz_error GET ${JSON_CONTENT} graphviz windows)
else()
    string(JSON CONFIG_GRAPHVIZ_ROOT ERROR_VARIABLE _config_graphviz_error GET ${JSON_CONTENT} graphviz linux)
endif()
if(_config_graphviz_error)
    set(CONFIG_GRAPHVIZ_ROOT "")
endif()
set(NEXUSFORCE_GRAPHVIZ_ROOT "${CONFIG_GRAPHVIZ_ROOT}" CACHE PATH "Graphviz root directory used by Doxygen")
set(CONFIG_DOT_EXECUTABLE "${NEXUSFORCE_GRAPHVIZ_ROOT}")

string(JSON CONFIG_CPP_STANDARD      GET ${JSON_CONTENT} standard)
string(JSON CONFIG_ENABLE_POSTGRESQL GET ${JSON_CONTENT} dependency postgresql switch)
string(JSON CONFIG_ENABLE_MYSQL      GET ${JSON_CONTENT} dependency mysql      switch)
string(JSON CONFIG_ENABLE_SQLITE3    GET ${JSON_CONTENT} dependency sqlite3    switch)
string(JSON CONFIG_ENABLE_HIREDIS    GET ${JSON_CONTENT} dependency hiredis    switch)
string(JSON CONFIG_ENABLE_ZLIB       GET ${JSON_CONTENT} dependency zlib       switch)
string(JSON CONFIG_ENABLE_BROTLI     GET ${JSON_CONTENT} dependency brotli     switch)
string(JSON CONFIG_ENABLE_LZ4        GET ${JSON_CONTENT} dependency lz4        switch)
string(JSON CONFIG_ENABLE_ZSTD       GET ${JSON_CONTENT} dependency zstd       switch)
string(JSON CONFIG_ENABLE_ICU        GET ${JSON_CONTENT} dependency icu        switch)

# The locale component can be dropped entirely, which is what small embedded builds want:
# the key is optional so that an older config.json keeps the component enabled.
string(JSON CONFIG_ENABLE_LOCALE ERROR_VARIABLE _config_locale_error GET ${JSON_CONTENT} feature locale)
if(_config_locale_error)
    set(CONFIG_ENABLE_LOCALE ON)
endif()

string(JSON CONFIG_USING_SQLCIPHER ERROR_VARIABLE _config_sqlcipher_error
        GET ${JSON_CONTENT} dependency sqlite3 cipher)
if(_config_sqlcipher_error)
    set(CONFIG_USING_SQLCIPHER OFF)
endif()

# The global allocator override is a process wide decision and stays off unless config.json asks for it.
string(JSON CONFIG_MEMORY_POOL_OVERRIDE ERROR_VARIABLE _config_pool_override_error
        GET ${JSON_CONTENT} feature memory-pool-global-override)
if(_config_pool_override_error)
    set(CONFIG_MEMORY_POOL_OVERRIDE OFF)
endif()

string(JSON CONFIG_BUILD_TESTS       GET ${JSON_CONTENT} build tests)
string(JSON CONFIG_BUILD_EXAMPLES    GET ${JSON_CONTENT} build examples)
string(JSON CONFIG_BUILD_BENCHMARKS  GET ${JSON_CONTENT} build benchmarks)
string(JSON CONFIG_BUILD_DOCS        GET ${JSON_CONTENT} build docs)

# Resolve the switches that select vcpkg-managed dependencies.
# An explicit cache value from -D wins over config.json, matching the option() declarations further below.
function(_nexusforce_effective_switch out cache_name config_value)
    if(DEFINED ${cache_name})
        set(${out} "${${cache_name}}" PARENT_SCOPE)
    else()
        set(${out} "${config_value}" PARENT_SCOPE)
    endif()
endfunction()

_nexusforce_effective_switch(_nexusforce_postgresql NEXUSFORCE_ENABLE_POSTGRESQL "${CONFIG_ENABLE_POSTGRESQL}")
_nexusforce_effective_switch(_nexusforce_mysql NEXUSFORCE_ENABLE_MYSQL "${CONFIG_ENABLE_MYSQL}")
_nexusforce_effective_switch(_nexusforce_sqlite3 NEXUSFORCE_ENABLE_SQLITE3 "${CONFIG_ENABLE_SQLITE3}")
_nexusforce_effective_switch(_nexusforce_redis NEXUSFORCE_ENABLE_REDIS "${CONFIG_ENABLE_HIREDIS}")
_nexusforce_effective_switch(_nexusforce_zlib NEXUSFORCE_ENABLE_ZLIB "${CONFIG_ENABLE_ZLIB}")
_nexusforce_effective_switch(_nexusforce_brotli NEXUSFORCE_ENABLE_BROTLI "${CONFIG_ENABLE_BROTLI}")
_nexusforce_effective_switch(_nexusforce_lz4 NEXUSFORCE_ENABLE_LZ4 "${CONFIG_ENABLE_LZ4}")
_nexusforce_effective_switch(_nexusforce_zstd NEXUSFORCE_ENABLE_ZSTD "${CONFIG_ENABLE_ZSTD}")
_nexusforce_effective_switch(_nexusforce_icu NEXUSFORCE_ENABLE_ICU "${CONFIG_ENABLE_ICU}")
_nexusforce_effective_switch(_nexusforce_locale NEXUSFORCE_ENABLE_LOCALE "${CONFIG_ENABLE_LOCALE}")
_nexusforce_effective_switch(_nexusforce_sqlcipher NEXUSFORCE_USING_SQLCIPHER "${CONFIG_USING_SQLCIPHER}")
_nexusforce_effective_switch(_nexusforce_tests NEXUSFORCE_BUILD_TESTS "${CONFIG_BUILD_TESTS}")
_nexusforce_effective_switch(_nexusforce_benchmarks NEXUSFORCE_BUILD_BENCHMARKS "${CONFIG_BUILD_BENCHMARKS}")

set(_nexusforce_cpp_standard "${CONFIG_CPP_STANDARD}")
if(DEFINED CMAKE_CXX_STANDARD)
    set(_nexusforce_cpp_standard "${CMAKE_CXX_STANDARD}")
endif()
if(NOT _nexusforce_cpp_standard MATCHES "^[0-9]+$")
    set(_nexusforce_cpp_standard 20)
endif()

set(_nexusforce_vcpkg_features "")
if(_nexusforce_postgresql)
    list(APPEND _nexusforce_vcpkg_features postgresql)
endif()
if(_nexusforce_mysql)
    list(APPEND _nexusforce_vcpkg_features mysql)
endif()
if(_nexusforce_sqlite3)
    list(APPEND _nexusforce_vcpkg_features sqlite3)
    if(_nexusforce_sqlcipher)
        list(APPEND _nexusforce_vcpkg_features sqlcipher)
    endif()
endif()
if(_nexusforce_redis)
    list(APPEND _nexusforce_vcpkg_features redis)
endif()
if(_nexusforce_zlib)
    list(APPEND _nexusforce_vcpkg_features zlib)
endif()
if(_nexusforce_brotli)
    list(APPEND _nexusforce_vcpkg_features brotli)
endif()
if(_nexusforce_lz4)
    list(APPEND _nexusforce_vcpkg_features lz4)
endif()
if(_nexusforce_zstd)
    list(APPEND _nexusforce_vcpkg_features zstd)
endif()
if(_nexusforce_icu AND _nexusforce_locale AND _nexusforce_cpp_standard GREATER_EQUAL 17)
    list(APPEND _nexusforce_vcpkg_features icu)
endif()

set(_nexusforce_need_gtest "${_nexusforce_tests}")
if(_nexusforce_need_gtest AND DEFINED NEXUSFORCE_GOOGLETEST_SOURCE_DIR
        AND NOT NEXUSFORCE_GOOGLETEST_SOURCE_DIR STREQUAL "")
    set(_nexusforce_need_gtest OFF)
endif()
if(_nexusforce_need_gtest AND _nexusforce_cpp_standard GREATER_EQUAL 17)
    list(APPEND _nexusforce_vcpkg_features gtest)
endif()
if(_nexusforce_benchmarks AND _nexusforce_cpp_standard GREATER_EQUAL 17)
    list(APPEND _nexusforce_vcpkg_features benchmark)
endif()

# Only select a vcpkg toolchain when some dependency actually needs it.
# Without any feature this keeps fully disabled builds free of a local vcpkg installation.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND _nexusforce_vcpkg_features)
    set(_nexusforce_vcpkg_root "")
    if(DEFINED ENV{VCPKG_ROOT})
        set(_nexusforce_vcpkg_root "$ENV{VCPKG_ROOT}")
    elseif(NOT CMAKE_HOST_APPLE)
        if(WIN32)
            string(JSON CONFIG_VCPKG_PATH GET ${JSON_CONTENT} vcpkg windows)
        else()
            string(JSON CONFIG_VCPKG_PATH GET ${JSON_CONTENT} vcpkg linux)
        endif()
        set(_nexusforce_vcpkg_root "${CONFIG_VCPKG_PATH}")
    endif()
    if(NOT _nexusforce_vcpkg_root STREQUAL "")
        set(_nexusforce_vcpkg_toolchain "${_nexusforce_vcpkg_root}/scripts/buildsystems/vcpkg.cmake")
        if(EXISTS "${_nexusforce_vcpkg_toolchain}")
            set(CMAKE_TOOLCHAIN_FILE "${_nexusforce_vcpkg_toolchain}" CACHE PATH "vcpkg toolchain")
        endif()
    endif()
endif()

# The manifest features follow the same switches as the CMake options.
# Preserve explicit VCPKG_MANIFEST_FEATURES and VCPKG_MANIFEST_NO_DEFAULT_FEATURES overrides.
if(NOT DEFINED VCPKG_MANIFEST_FEATURES)
    set(VCPKG_MANIFEST_FEATURES "${_nexusforce_vcpkg_features}")
    if(NOT DEFINED VCPKG_MANIFEST_NO_DEFAULT_FEATURES)
        set(VCPKG_MANIFEST_NO_DEFAULT_FEATURES ON)
    endif()
endif()
if(NOT "${VCPKG_MANIFEST_FEATURES}" STREQUAL "")
    message(STATUS "vcpkg manifest features: ${VCPKG_MANIFEST_FEATURES}")
endif()




set(NEXUSFORCE_VERSION_MAJOR 2)
set(NEXUSFORCE_VERSION_MINOR 0)
set(NEXUSFORCE_VERSION_PATCH 0)
set(NEXUSFORCE_VERSION "${NEXUSFORCE_VERSION_MAJOR}.${NEXUSFORCE_VERSION_MINOR}.${NEXUSFORCE_VERSION_PATCH}")


# Force MSVC English locale so CMake can parse /showIncludes output for dependency tracking.
# Without this, non-English MSVC outputs localized "注意: 包含文件:" lines that
# CMake's regex cannot match, causing them to leak to the terminal as noise.
#
# ENV{VSLANG} covers compiler detection during the configure step.
# CMAKE_*_COMPILER_LAUNCHER covers every compiler invocation during the build step
# and MUST be set before project() so CMake initializes its internal cache entry.
if(WIN32)
    set(ENV{VSLANG} "1033")
    set(VSLANG_LAUNCHER "${CMAKE_COMMAND};-E;env;VSLANG=1033")
    set(CMAKE_C_COMPILER_LAUNCHER "${VSLANG_LAUNCHER}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${VSLANG_LAUNCHER}")
endif()


project(NexusForce
        VERSION ${NEXUSFORCE_VERSION}
        LANGUAGES CXX
)
# An empty CMAKE_BUILD_TYPE (for example a CLion profile whose Build type is "Default") defines
# neither NDEBUG nor CONFIG=Debug. Debug-only death tests are then compiled in while
# NEFORCE_DEBUG_VERIFY is compiled out, and they fail with "failed to die". Default to Release for
# single-config generators; multi-config generators select a configuration explicitly.
if((NOT CMAKE_BUILD_TYPE OR CMAKE_BUILD_TYPE STREQUAL "None") AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    message(STATUS "CMAKE_BUILD_TYPE not set; defaulting to Release")
endif()



include(GNUInstallDirs)
include(CMakePackageConfigHelpers)


set(VCPKG_MANIFEST_MODE ON)
set(VCPKG_MANIFEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(VCPKG_INSTALLED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg_installed")
set(VCPKG_MANIFEST_INSTALL ON)

if(DEFINED CMAKE_TOOLCHAIN_FILE AND EXISTS "${CMAKE_TOOLCHAIN_FILE}")
    message(STATUS "Using toolchain: ${CMAKE_TOOLCHAIN_FILE}")
    message(STATUS "")
elseif(DEFINED CMAKE_TOOLCHAIN_FILE AND CMAKE_TOOLCHAIN_FILE STREQUAL "")
    message(STATUS "vcpkg toolchain disabled; optional dependencies must come from the system")
    message(STATUS "")
elseif(_nexusforce_vcpkg_features)
    message(WARNING "vcpkg toolchain not detected. Please set CMAKE_TOOLCHAIN_FILE to use vcpkg-managed dependencies.")
    message(STATUS "Example: -DCMAKE_TOOLCHAIN_FILE=[vcpkg-root]/scripts/buildsystems/vcpkg.cmake")
    message(STATUS "")
else()
    message(STATUS "No optional dependencies enabled; vcpkg is not required")
    message(STATUS "")
endif()

# CMake keeps the detected system/processor in the build directory. Reusing a build directory with
# a different cross toolchain leaves CMAKE_SYSTEM_PROCESSOR at the old architecture, after which
# architecture-specific flags such as -mavx2 are passed to an aarch64 compiler. Detect this instead
# of reporting the compiler's "unsupported option" errors.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND DEFINED VCPKG_TARGET_TRIPLET)
    if(VCPKG_TARGET_TRIPLET MATCHES "^arm64" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        message(FATAL_ERROR "Stale build directory: VCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET} but "
                            "CMAKE_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR}. Delete ${CMAKE_BINARY_DIR} "
                            "and configure again with the aarch64 toolchain.")
    elseif(VCPKG_TARGET_TRIPLET MATCHES "^riscv64" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(riscv64|RISCV64)$")
        message(FATAL_ERROR "Stale build directory: VCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET} but "
                            "CMAKE_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR}. Delete ${CMAKE_BINARY_DIR} "
                            "and configure again with the riscv64 toolchain.")
    elseif(VCPKG_TARGET_TRIPLET MATCHES "^loongarch64" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(loongarch64|LOONGARCH64)$")
        message(FATAL_ERROR "Stale build directory: VCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET} but "
                            "CMAKE_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR}. Delete ${CMAKE_BINARY_DIR} "
                            "and configure again with the loongarch64 toolchain.")
    endif()
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    set(NEXUSFORCE_ARCH "aarch64")
    if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        set(NEXUSFORCE_VCPKG_TRIPLET "arm64-freebsd" CACHE STRING "vcpkg triplet for arm64")
    elseif(APPLE)
        set(NEXUSFORCE_VCPKG_TRIPLET "arm64-osx" CACHE STRING "vcpkg triplet for arm64")
    else()
        set(NEXUSFORCE_VCPKG_TRIPLET "arm64-linux" CACHE STRING "vcpkg triplet for arm64")
    endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(riscv64|RISCV64)$")
    set(NEXUSFORCE_ARCH "riscv64")
    set(NEXUSFORCE_VCPKG_TRIPLET "riscv64-linux" CACHE STRING "vcpkg triplet for riscv64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(loongarch64|LOONGARCH64)$")
    set(NEXUSFORCE_ARCH "loongarch64")
    set(NEXUSFORCE_VCPKG_TRIPLET "loongarch64-linux" CACHE STRING "vcpkg triplet for loongarch64")
elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(NEXUSFORCE_ARCH "x64")
    if(WIN32)
        set(NEXUSFORCE_VCPKG_TRIPLET "x64-windows" CACHE STRING "vcpkg triplet for x64")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
        set(NEXUSFORCE_VCPKG_TRIPLET "x64-freebsd" CACHE STRING "vcpkg triplet for x64")
    elseif(APPLE)
        set(NEXUSFORCE_VCPKG_TRIPLET "x64-osx" CACHE STRING "vcpkg triplet for x64")
    else()
        set(NEXUSFORCE_VCPKG_TRIPLET "x64-linux" CACHE STRING "vcpkg triplet for x64")
    endif()
else()
    message(FATAL_ERROR "NexusForce: unsupported target architecture")
endif()

include(cmake/NexusForceSanitizer.cmake)
include(cmake/NexusForceCompilerOptions.cmake)

string(JSON CONFIG_ISA_TYPE ERROR_VARIABLE _config_isa_type_error TYPE ${JSON_CONTENT} isa)
if(_config_isa_type_error)
    message(FATAL_ERROR "config.json: missing \"isa\" entry")
elseif(NOT CONFIG_ISA_TYPE STREQUAL "OBJECT")
    message(FATAL_ERROR "config.json: \"isa\" must be an object keyed by architecture")
endif()

string(JSON CONFIG_ISA_ARCH_TYPE ERROR_VARIABLE _config_isa_arch_type_error TYPE ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH})
if(_config_isa_arch_type_error)
    message(FATAL_ERROR "config.json: \"isa\" has no entry for architecture \"${NEXUSFORCE_ARCH}\"")
elseif(NOT CONFIG_ISA_ARCH_TYPE STREQUAL "OBJECT")
    message(FATAL_ERROR "config.json: \"isa.${NEXUSFORCE_ARCH}\" must be an object with \"level\" and \"extensions\"")
endif()

string(JSON CONFIG_SIMD_LEVEL ERROR_VARIABLE _config_isa_level_error GET ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH} level)
if(_config_isa_level_error)
    message(FATAL_ERROR "config.json: \"isa.${NEXUSFORCE_ARCH}.level\" is missing")
endif()

# ISA 扩展项
string(JSON CONFIG_USING_AES_NI ERROR_VARIABLE _config_aes_ni_error
        GET ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH} extensions aes-ni)
if(_config_aes_ni_error)
    set(CONFIG_USING_AES_NI ON)
endif()
string(JSON CONFIG_USING_PCLMUL ERROR_VARIABLE _config_pclmul_error
        GET ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH} extensions pclmul)
if(_config_pclmul_error)
    set(CONFIG_USING_PCLMUL ON)
endif()
string(JSON CONFIG_USING_VAES ERROR_VARIABLE _config_vaes_error
        GET ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH} extensions vaes)
if(_config_vaes_error)
    set(CONFIG_USING_VAES OFF)
endif()
string(JSON CONFIG_USING_INTEL_TSX ERROR_VARIABLE _config_tsx_error
        GET ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH} extensions intel-tsx)
if(_config_tsx_error)
    set(CONFIG_USING_INTEL_TSX OFF)
endif()

# ARMv8 Crypto Extensions 只在 aarch64 上有意义
if(NEXUSFORCE_ARCH STREQUAL "aarch64")
    string(JSON CONFIG_USING_AES_ARM ERROR_VARIABLE _config_aes_arm_error
            GET ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH} extensions aes)
    if(_config_aes_arm_error)
        set(CONFIG_USING_AES_ARM ON)
    endif()
else()
    set(CONFIG_USING_AES_ARM OFF)
endif()

set(VCPKG_TARGET_TRIPLET ${NEXUSFORCE_VCPKG_TRIPLET} CACHE STRING "vcpkg triplet")

set(CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY OFF)
set(CMAKE_FIND_PACKAGE_NO_SYSTEM_PACKAGE_REGISTRY ON)
set(CMAKE_FIND_USE_PACKAGE_REGISTRY OFF)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)


set(NEXUSFORCE_VALID_STANDARDS 20 17 14)

if(NOT CONFIG_CPP_STANDARD IN_LIST NEXUSFORCE_VALID_STANDARDS)
    message(WARNING "config.json: \"standard\": ${CONFIG_CPP_STANDARD} is not supported, using 20")
    set(CONFIG_CPP_STANDARD 20)
endif()
if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD ${CONFIG_CPP_STANDARD} CACHE STRING "C++ standard used by NexusForce")
endif()
if(NOT CMAKE_CXX_STANDARD IN_LIST NEXUSFORCE_VALID_STANDARDS)
    list(JOIN NEXUSFORCE_VALID_STANDARDS ", " _nexusforce_standards_joined)
    message(FATAL_ERROR
            "NexusForce: CMAKE_CXX_STANDARD='${CMAKE_CXX_STANDARD}' is not supported. "
            "Valid standards: ${_nexusforce_standards_joined}")
endif()

if(CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_CONFIGURATION_TYPES
            "Debug;Release;RelWithDebInfo;MinSizeRel"
            CACHE STRING "Configurations for NexusForce" FORCE
    )
endif()


option(NEXUSFORCE_ENABLE_POSTGRESQL "Enable PostgreSQL database support" ${CONFIG_ENABLE_POSTGRESQL})
option(NEXUSFORCE_ENABLE_MYSQL      "Enable MySQL database support"      ${CONFIG_ENABLE_MYSQL})
option(NEXUSFORCE_ENABLE_SQLITE3    "Enable SQLite3 database support"    ${CONFIG_ENABLE_SQLITE3})
option(NEXUSFORCE_ENABLE_REDIS      "Enable Redis database support"      ${CONFIG_ENABLE_HIREDIS})
option(NEXUSFORCE_ENABLE_ZLIB       "Enable zlib compression support"    ${CONFIG_ENABLE_ZLIB})
option(NEXUSFORCE_ENABLE_BROTLI     "Enable brotli compression support"  ${CONFIG_ENABLE_BROTLI})
option(NEXUSFORCE_ENABLE_LZ4        "Enable lz4 compression support"     ${CONFIG_ENABLE_LZ4})
option(NEXUSFORCE_ENABLE_ZSTD       "Enable zstd compression support"    ${CONFIG_ENABLE_ZSTD})
option(NEXUSFORCE_ENABLE_ICU        "Enable ICU4C locale support"        ${CONFIG_ENABLE_ICU})
option(NEXUSFORCE_ENABLE_LOCALE     "Build the locale component"         ${CONFIG_ENABLE_LOCALE})

if(NOT NEXUSFORCE_ENABLE_LOCALE AND NEXUSFORCE_ENABLE_ICU)
    set(NEXUSFORCE_ENABLE_ICU OFF)
endif()

option(NEXUSFORCE_USING_INTEL_TSX   "Using Intel TSX"                          ${CONFIG_USING_INTEL_TSX})
option(NEXUSFORCE_USING_SQLCIPHER   "Using SQLCipher"                          ${CONFIG_USING_SQLCIPHER})

option(NEXUSFORCE_USING_AES_NI      "Using AES-NI / AES crypto"                ${CONFIG_USING_AES_NI})
option(NEXUSFORCE_USING_PCLMUL      "Using PCLMULQDQ / PMULL"                  ${CONFIG_USING_PCLMUL})
option(NEXUSFORCE_USING_VAES        "Using VAES / VPCLMULQDQ"                  ${CONFIG_USING_VAES})
option(NEXUSFORCE_USING_AES_ARM     "Using ARMv8 Crypto Extensions (AES)"       ${CONFIG_USING_AES_ARM})

# Apple x64 CPUs (including macos-*-intel CI runners) do not guarantee VAES.
if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$" AND NEXUSFORCE_USING_VAES)
    set(NEXUSFORCE_USING_VAES OFF CACHE BOOL "Using VAES / VPCLMULQDQ" FORCE)
    message(STATUS "VAES disabled on macOS x64 (Apple x64 CPUs do not guarantee VAES)")
endif()

option(NEXUSFORCE_BUILD_TESTS       "Build unit tests"                   ${CONFIG_BUILD_TESTS})
option(NEXUSFORCE_BUILD_EXAMPLES    "Build example programs"             ${CONFIG_BUILD_EXAMPLES})
option(NEXUSFORCE_BUILD_BENCHMARKS  "Build benchmark programs"           ${CONFIG_BUILD_BENCHMARKS})
option(NEXUSFORCE_BUILD_DOCS        "Build documentation with Doxygen"   ${CONFIG_BUILD_DOCS})

if(CMAKE_CXX_STANDARD LESS 17)
    if(NEXUSFORCE_ENABLE_ICU)
        message(STATUS "C++${CMAKE_CXX_STANDARD}: ICU 78 requires C++17, disabling ICU (locale uses built-in tables)")
        set(NEXUSFORCE_ENABLE_ICU OFF)
    endif()
    if(NEXUSFORCE_BUILD_TESTS)
        message(STATUS "C++${CMAKE_CXX_STANDARD}: GTest requires C++17, disabling tests")
        set(NEXUSFORCE_BUILD_TESTS OFF)
    endif()
    if(NEXUSFORCE_BUILD_EXAMPLES)
        message(STATUS "C++${CMAKE_CXX_STANDARD}: examples use the coroutine API, disabling examples")
        set(NEXUSFORCE_BUILD_EXAMPLES OFF)
    endif()
    if(NEXUSFORCE_BUILD_BENCHMARKS)
        message(STATUS "C++${CMAKE_CXX_STANDARD}: benchmarks use the coroutine API, disabling benchmarks")
        set(NEXUSFORCE_BUILD_BENCHMARKS OFF)
    endif()
endif()

option(NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE
        "Replace the process wide operator new / delete with the memory pool" ${CONFIG_MEMORY_POOL_OVERRIDE})

option(NEXUSFORCE_OVERRIDE_TEST_WITH_SHARED_GTEST
        "Build the allocator override test against a shared GTest (rejected by the Windows debug heap)" OFF)


string(JSON CONFIG_VECTOR_BYTES ERROR_VARIABLE _config_vector_bytes_error
        GET ${JSON_CONTENT} isa ${NEXUSFORCE_ARCH} vector-bytes)
if(_config_vector_bytes_error)
    set(CONFIG_VECTOR_BYTES "0")
endif()
set(NEXUSFORCE_VECTOR_BYTES "${CONFIG_VECTOR_BYTES}" CACHE STRING "SVE/RVV vector bytes (0=auto)")

# NEXUSFORCE_SIMD_LEVEL is cached and architecture-specific (AVX2 for x64, BASELINE/SVE for
# aarch64). A level passed explicitly with -DNEXUSFORCE_SIMD_LEVEL=... wins over config.json and
# stays in effect on later configure runs; otherwise config.json is authoritative.
# CMake marks cache entries created from -D with this help string, which is how an explicit value
# is told apart from the default this file wrote on an earlier run.
get_property(_nexusforce_simd_cache_help CACHE NEXUSFORCE_SIMD_LEVEL PROPERTY HELPSTRING)
if(_nexusforce_simd_cache_help STREQUAL "No help, variable specified on the command line.")
    set(NEXUSFORCE_SIMD_LEVEL_EXPLICIT TRUE CACHE INTERNAL
        "SIMD level was supplied with -DNEXUSFORCE_SIMD_LEVEL" FORCE)
    set(_nexusforce_simd_explicit_value "${NEXUSFORCE_SIMD_LEVEL}")
endif()

# Reusing a build directory after an architecture switch must not carry the old level over.
if(DEFINED NEXUSFORCE_LAST_ARCH AND NOT NEXUSFORCE_LAST_ARCH STREQUAL NEXUSFORCE_ARCH)
    unset(NEXUSFORCE_SIMD_LEVEL CACHE)
    unset(NEXUSFORCE_SIMD_LEVEL_EXPLICIT CACHE)
endif()
set(NEXUSFORCE_LAST_ARCH "${NEXUSFORCE_ARCH}" CACHE INTERNAL
    "architecture used when the cached SIMD level was last validated")

if(DEFINED CONFIG_SIMD_LEVEL)
    set(NEXUSFORCE_SIMD_LEVEL_DEFAULT "${CONFIG_SIMD_LEVEL}")
else()
    set(NEXUSFORCE_SIMD_LEVEL_DEFAULT "AUTO")
endif()

# Re-apply the explicit value after the architecture check above, which may have dropped it.
if(DEFINED _nexusforce_simd_explicit_value)
    set(NEXUSFORCE_SIMD_LEVEL "${_nexusforce_simd_explicit_value}" CACHE STRING
        "SIMD level for ${NEXUSFORCE_ARCH}" FORCE)
    set(NEXUSFORCE_SIMD_LEVEL_EXPLICIT TRUE CACHE INTERNAL
        "SIMD level was supplied with -DNEXUSFORCE_SIMD_LEVEL" FORCE)
endif()

if(NEXUSFORCE_SIMD_LEVEL_EXPLICIT)
    message(STATUS "SIMD level '${NEXUSFORCE_SIMD_LEVEL}' comes from -DNEXUSFORCE_SIMD_LEVEL")
else()
    set(NEXUSFORCE_SIMD_LEVEL "${NEXUSFORCE_SIMD_LEVEL_DEFAULT}" CACHE STRING
        "SIMD level for ${NEXUSFORCE_ARCH}" FORCE)
endif()
_nexusforce_arch_levels(_simd_levels ${NEXUSFORCE_ARCH})
set_property(CACHE NEXUSFORCE_SIMD_LEVEL PROPERTY STRINGS ${_simd_levels})
if(NOT NEXUSFORCE_SIMD_LEVEL IN_LIST _simd_levels)
    list(JOIN _simd_levels ", " _simd_levels_joined)
    message(FATAL_ERROR
            "NEXUSFORCE_SIMD_LEVEL='${NEXUSFORCE_SIMD_LEVEL}' is not valid for ${NEXUSFORCE_ARCH}. "
            "Valid levels: ${_simd_levels_joined}")
endif()


option(NEXUSFORCE_FORMAT            "Enable clang-format code formatting"   ON)
option(NEXUSFORCE_CLANG_TIDY        "Enable clang-tidy static analysis"     ON)

option(NEXUSFORCE_ENABLE_ASAN       "Build with AddressSanitizer"           OFF)
option(NEXUSFORCE_ENABLE_UBSAN      "Build with UndefinedBehaviorSanitizer" OFF)
option(NEXUSFORCE_ENABLE_TSAN       "Build with ThreadSanitizer"            OFF)

_nexusforce_validate_sanitizers()
_nexusforce_sanitizer_summary(NEXUSFORCE_SANITIZER_SUMMARY)

# AddressSanitizer and ThreadSanitizer install their own operator new / delete,
# and a second replacement in the same process makes both of them unreliable.
# The pool itself stays available through pool_allocator, only the process wide
# operator substitution is dropped, so the sanitizer workflows keep working.
if(NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE AND (NEXUSFORCE_ENABLE_ASAN OR NEXUSFORCE_ENABLE_TSAN))
    message(WARNING
            "NEXUSFORCE_ENABLE_ASAN / NEXUSFORCE_ENABLE_TSAN own the allocation path; disabling "
            "NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE for this build (memory_pool itself stays available).")
    set(NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE OFF)
endif()


message(STATUS "Project Configuration:")
message(STATUS "")
message(STATUS "Current Architecture: ${NEXUSFORCE_ARCH}")
message(STATUS "C++ Standard Version: ${CMAKE_CXX_STANDARD}")
message(STATUS "vcpkg triplet: ${VCPKG_TARGET_TRIPLET}")
message(STATUS "")
message(STATUS "  NEXUSFORCE_ENABLE_POSTGRESQL:   ${NEXUSFORCE_ENABLE_POSTGRESQL}")
message(STATUS "  NEXUSFORCE_ENABLE_MYSQL:        ${NEXUSFORCE_ENABLE_MYSQL}")
message(STATUS "  NEXUSFORCE_ENABLE_SQLITE3:      ${NEXUSFORCE_ENABLE_SQLITE3}")
message(STATUS "  NEXUSFORCE_ENABLE_REDIS:        ${NEXUSFORCE_ENABLE_REDIS}")
message(STATUS "  NEXUSFORCE_ENABLE_ZLIB:         ${NEXUSFORCE_ENABLE_ZLIB}")
message(STATUS "  NEXUSFORCE_ENABLE_BROTLI:       ${NEXUSFORCE_ENABLE_BROTLI}")
message(STATUS "  NEXUSFORCE_ENABLE_LZ4:          ${NEXUSFORCE_ENABLE_LZ4}")
message(STATUS "  NEXUSFORCE_ENABLE_ZSTD:         ${NEXUSFORCE_ENABLE_ZSTD}")
message(STATUS "  NEXUSFORCE_ENABLE_LOCALE:       ${NEXUSFORCE_ENABLE_LOCALE}")
message(STATUS "  NEXUSFORCE_ENABLE_ICU:          ${NEXUSFORCE_ENABLE_ICU}")
message(STATUS "")
message(STATUS "  NEXUSFORCE_USING_INTEL_TSX:     ${NEXUSFORCE_USING_INTEL_TSX}")
message(STATUS "  NEXUSFORCE_USING_SQLCIPHER:     ${NEXUSFORCE_USING_SQLCIPHER}")
message(STATUS "  NEXUSFORCE_USING_AES_NI:        ${NEXUSFORCE_USING_AES_NI}")
message(STATUS "  NEXUSFORCE_USING_PCLMUL:        ${NEXUSFORCE_USING_PCLMUL}")
message(STATUS "  NEXUSFORCE_USING_VAES:          ${NEXUSFORCE_USING_VAES}")
message(STATUS "")
message(STATUS "  NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE: ${NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE}")
message(STATUS "")
message(STATUS "  NEXUSFORCE_BUILD_TESTS:         ${NEXUSFORCE_BUILD_TESTS}")
message(STATUS "  NEXUSFORCE_BUILD_EXAMPLES:      ${NEXUSFORCE_BUILD_EXAMPLES}")
message(STATUS "  NEXUSFORCE_BUILD_BENCHMARKS:    ${NEXUSFORCE_BUILD_BENCHMARKS}")
message(STATUS "  NEXUSFORCE_BUILD_DOCS:          ${NEXUSFORCE_BUILD_DOCS}")
message(STATUS "")
message(STATUS "  NEXUSFORCE_SIMD_LEVEL:          ${NEXUSFORCE_SIMD_LEVEL}")
message(STATUS "")
message(STATUS "  NEXUSFORCE_ENABLE_ASAN:         ${NEXUSFORCE_ENABLE_ASAN}")
message(STATUS "  NEXUSFORCE_ENABLE_UBSAN:        ${NEXUSFORCE_ENABLE_UBSAN}")
message(STATUS "  NEXUSFORCE_ENABLE_TSAN:         ${NEXUSFORCE_ENABLE_TSAN}")
message(STATUS "")
message(STATUS "  NexusForce enable Sanitizers active:     ${NEXUSFORCE_SANITIZER_SUMMARY}")
message(STATUS "")


# Unified output directories. $<CONFIG> ensures per-config subdirectories
# (bin/Debug/, bin/Release/, etc.) on both multi-config generators (MSVC,
# Xcode) and single-config generators (Ninja, Makefiles).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY  "${CMAKE_BINARY_DIR}/lib/$<CONFIG>")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY  "${CMAKE_BINARY_DIR}/lib/$<CONFIG>")


set(NEXUSFORCE_SQLCIPHER_LINKED FALSE)
set(NEXUSFORCE_ICU_LINKED FALSE)


include(cmake/NexusForceReflectScanner.cmake)
include(cmake/NexusForceRuntime.cmake)
include(cmake/NexusForceInstallRuntime.cmake)
include(cmake/NexusForceClangFormat.cmake)
include(cmake/NexusForceClangTidy.cmake)
include(cmake/NexusForceClean.cmake)


# Reusing one build directory for two vcpkg triplets leaves package discovery caches pointing into
# the previous triplet's vcpkg_installed tree. CMake trusts cached absolute library paths and then
# creates imported targets whose locations do not apply to the active configuration. Drop only
# cache entries whose value points into a different triplet directory.
if(DEFINED VCPKG_TARGET_TRIPLET)
    if(DEFINED NEXUSFORCE_LAST_VCPKG_TARGET_TRIPLET)
        set(_nf_last_vcpkg_triplet "${NEXUSFORCE_LAST_VCPKG_TARGET_TRIPLET}")
    else()
        set(_nf_last_vcpkg_triplet "")
    endif()

    if(NOT _nf_last_vcpkg_triplet STREQUAL VCPKG_TARGET_TRIPLET)
        get_cmake_property(_nf_cache_vars CACHE_VARIABLES)
        foreach(_nf_var IN LISTS _nf_cache_vars)
            if(DEFINED ${_nf_var} AND "${${_nf_var}}" MATCHES "/vcpkg_installed/([^/]+)/")
                if(NOT CMAKE_MATCH_1 STREQUAL VCPKG_TARGET_TRIPLET)
                    unset(${_nf_var} CACHE)
                endif()
            endif()
        endforeach()
        set(NEXUSFORCE_LAST_VCPKG_TARGET_TRIPLET "${VCPKG_TARGET_TRIPLET}" CACHE INTERNAL
            "vcpkg triplet used when package discovery caches were last normalized")
        unset(_nf_cache_vars)
        unset(_nf_var)
    endif()
    unset(_nf_last_vcpkg_triplet)
endif()

add_subdirectory(src)
add_subdirectory(tools)
add_subdirectory(tests)
add_subdirectory(examples)
add_subdirectory(benchmark)
add_subdirectory(docs)


# 收集所有目录下的可执行文件与库目标
function(_nexusforce_collect_binary_targets directory out_var)
    set(_collected "")
    get_property(_targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    get_property(_subdirs DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(_target IN LISTS _targets)
        list(APPEND _collected "${_target}")
    endforeach()
    foreach(_subdir IN LISTS _subdirs)
        _nexusforce_collect_binary_targets("${_subdir}" _nexusforce_sub_targets)
        list(APPEND _collected ${_nexusforce_sub_targets})
    endforeach()
    set(${out_var} "${_collected}" PARENT_SCOPE)
endfunction()

_nexusforce_collect_binary_targets("${CMAKE_SOURCE_DIR}" _nexusforce_all_targets)
set(_nexusforce_binary_targets "")
foreach(_target IN LISTS _nexusforce_all_targets)
    get_target_property(_nexusforce_aliased "${_target}" ALIASED_TARGET)
    if(_nexusforce_aliased)
        continue()
    endif()
    get_target_property(_nexusforce_type "${_target}" TYPE)
    if(_nexusforce_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY)$")
        list(APPEND _nexusforce_binary_targets "${_target}")
    endif()
endforeach()
list(REMOVE_DUPLICATES _nexusforce_binary_targets)

if(_nexusforce_binary_targets)
    add_custom_target(all-targets
            DEPENDS ${_nexusforce_binary_targets}
            COMMENT "Building all NexusForce executables and libraries")
    set_target_properties(all-targets PROPERTIES FOLDER "utils")
else()
    message(WARNING "all-targets: no executable or library targets found")
endif()


install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include/NeForce/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/NeForce
        FILES_MATCHING PATTERN "*.hpp" PATTERN "*.h" PATTERN "*.asm"
)

set(INSTALL_CONFIGDIR ${CMAKE_INSTALL_LIBDIR}/cmake/NexusForce)

write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/NexusForceConfigVersion.cmake
        VERSION ${NEXUSFORCE_VERSION}
        COMPATIBILITY SameMajorVersion
)


set(PACKAGE_VERSION_VARS
        NEXUSFORCE_VERSION
        NEXUSFORCE_ENABLE_POSTGRESQL
        NEXUSFORCE_ENABLE_MYSQL
        NEXUSFORCE_ENABLE_SQLITE3
        NEXUSFORCE_ENABLE_REDIS
        NEXUSFORCE_ENABLE_ZLIB
        NEXUSFORCE_ENABLE_BROTLI
        NEXUSFORCE_ENABLE_LZ4
        NEXUSFORCE_ENABLE_ZSTD
        NEXUSFORCE_ENABLE_ICU
        NEXUSFORCE_ENABLE_LOCALE

        NEXUSFORCE_USING_INTEL_TSX
        NEXUSFORCE_USING_SQLCIPHER
        NEXUSFORCE_USING_AES_NI
        NEXUSFORCE_USING_PCLMUL
        NEXUSFORCE_USING_VAES

        NEXUSFORCE_SQLCIPHER_LINKED
        NEXUSFORCE_ICU_LINKED
        NEXUSFORCE_BROTLI_LINKED
)

foreach(_var ${PACKAGE_VERSION_VARS})
    set(${_var} ${${_var}})
endforeach()

configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/NexusForceConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/NexusForceConfig.cmake
        INSTALL_DESTINATION ${INSTALL_CONFIGDIR}
        PATH_VARS CMAKE_INSTALL_BINDIR CMAKE_INSTALL_INCLUDEDIR CMAKE_INSTALL_LIBDIR CMAKE_INSTALL_DATADIR
        NO_SET_AND_CHECK_MACRO
        NO_CHECK_REQUIRED_COMPONENTS_MACRO
)


install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/NexusForceConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/NexusForceConfigVersion.cmake
        DESTINATION ${INSTALL_CONFIGDIR}
)

install(FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/NexusForceCompilerOptions.cmake
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/NexusForceSanitizer.cmake
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/NexusForceReflectScanner.cmake
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/NexusForceRuntime.cmake
        DESTINATION ${INSTALL_CONFIGDIR}
)

install(EXPORT NexusForceTargets
        FILE NexusForceTargets.cmake
        NAMESPACE NexusForce::
        DESTINATION ${INSTALL_CONFIGDIR}
)

# pkg-config 元数据，供 Makefile / Meson 等非 CMake 构建直接使用
if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(NEXUSFORCE_PC_PREFIX "${CMAKE_INSTALL_PREFIX}")
    set(NEXUSFORCE_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
else()
    string(REPLACE "/" ";" _nf_pc_libdir_parts "${CMAKE_INSTALL_LIBDIR}")
    list(LENGTH _nf_pc_libdir_parts _nf_pc_libdir_depth)
    set(NEXUSFORCE_PC_PREFIX "\${pcfiledir}")
    foreach(_nf_pc_index RANGE 1 ${_nf_pc_libdir_depth})
        string(APPEND NEXUSFORCE_PC_PREFIX "/..")
    endforeach()
    string(APPEND NEXUSFORCE_PC_PREFIX "/..")
    set(NEXUSFORCE_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
endif()
if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    set(NEXUSFORCE_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
else()
    set(NEXUSFORCE_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
endif()

get_target_property(_nf_pc_interface_defs NexusForce INTERFACE_COMPILE_DEFINITIONS)
if(NOT _nf_pc_interface_defs)
    set(_nf_pc_interface_defs "")
endif()
set(NEXUSFORCE_PC_DEFINES "")
foreach(_nf_pc_def IN LISTS _nf_pc_interface_defs)
    if(_nf_pc_def MATCHES "\\$<" OR _nf_pc_def MATCHES "^NEXUSFORCE_VERSION")
        continue()
    endif()
    string(APPEND NEXUSFORCE_PC_DEFINES " -D${_nf_pc_def}")
endforeach()

set(NEXUSFORCE_PC_LIBS_PRIVATE "")
if(NEXUSFORCE_POSTGRESQL_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lpq")
endif()
if(NEXUSFORCE_MYSQL_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lmysqlclient")
endif()
if(NEXUSFORCE_SQLITE_LINKED AND NOT NEXUSFORCE_SQLCIPHER_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lsqlite3")
endif()
if(NEXUSFORCE_SQLCIPHER_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lsqlcipher")
endif()
if(NEXUSFORCE_REDIS_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lhiredis")
endif()
if(NEXUSFORCE_ZLIB_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lz")
endif()
if(NEXUSFORCE_BROTLI_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lbrotlienc -lbrotlidec -lbrotlicommon")
endif()
if(NEXUSFORCE_LZ4_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -llz4")
endif()
if(NEXUSFORCE_ZSTD_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lzstd")
endif()
if(NEXUSFORCE_ICU_LINKED)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -licui18n -licuuc -licudata")
endif()
if(WIN32)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE
            " -lws2_32 -lwsock32 -lbcrypt -lcrypt32 -ldbghelp -liphlpapi -lpsapi"
            " -lpdh -lpowrprof -lsetupapi -lshell32 -lsynchronization -lwbemuuid -lcfgmgr32")
elseif(APPLE)
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -framework Security")
elseif(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lpthread -lexecinfo -ldevstat")
else()
    string(APPEND NEXUSFORCE_PC_LIBS_PRIVATE " -lpthread -latomic")
endif()

string(STRIP "${NEXUSFORCE_PC_LIBS_PRIVATE}" NEXUSFORCE_PC_LIBS_PRIVATE)
string(STRIP "${NEXUSFORCE_PC_DEFINES}" NEXUSFORCE_PC_DEFINES)

configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/nexusforce.pc.in
        ${CMAKE_CURRENT_BINARY_DIR}/nexusforce.pc
        @ONLY
)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/nexusforce.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

nexusforce_install_runtime_dependencies(NexusForce)

install(FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/docs/ai/api_index.jsonl
        DESTINATION ${CMAKE_INSTALL_DATADIR}/ai
)

install(FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE
        ${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/NexusForce
)
