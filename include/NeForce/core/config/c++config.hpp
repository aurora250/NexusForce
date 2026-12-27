#ifndef NEFORCE_CORE_CONFIG_CPPCONFIG_HPP__
#define NEFORCE_CORE_CONFIG_CPPCONFIG_HPP__

/**
 * @file c++config.hpp
 * @brief 核心配置头文件
 *
 * 此头文件定义了整个库的平台、编译器和语言特性的配置宏。
 * 是所有其他头文件的基础依赖
 *
 * 主要功能：
 * - 平台检测
 * - 编译器检测
 * - 指令集架构检测
 * - C++标准版本检测
 * - 命名空间宏定义
 * - 编译器特定属性宏
 *
 * @note 项目内部使用的宏将不写入文档，具体您可以查看本文件内容
 */

#include <cassert>
#include "NeForce/core/config/version.hpp"

/**
 * @defgroup PlatformDetection 平台检测
 * @brief 检测和定义目标平台的宏
 * @{
 */

#if defined(WIN32) || defined(_WIN32) || defined(_M_X86) || defined(NEXUSFORCE_ENABLE_DOXYGEN)

/**
 * @def NEFORCE_PLATFORM_WINDOWS
 * @brief 定义在Windows平台编译
 */
#    define NEFORCE_PLATFORM_WINDOWS 1

/**
 * @def NEFORCE_PLATFORM_WINDOWS32
 * @brief 定义在32位Windows平台编译
 */
#    define NEFORCE_PLATFORM_WINDOWS32 1

#    if defined(WIN64) || defined(_WIN64) || defined(_M_X64) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_WINDOWS64
 * @brief 定义在64位Windows平台编译
 */
#        define NEFORCE_PLATFORM_WINDOWS64 1
#    endif
#endif

#if defined(__linux__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_LINUX
 * @brief 定义在Linux平台编译
 */
#    define NEFORCE_PLATFORM_LINUX 1

#    if (__WORDSIZE == 32) || (__SIZEOF_POINTER__ == 4) || defined(NEFORCE_PLATFORM_LINUX64) || \
            defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_LINUX32
 * @brief 定义在32位Linux平台编译
 */
#        define NEFORCE_PLATFORM_LINUX32 1
#    endif

#    if (__WORDSIZE == 64) || (__SIZEOF_POINTER__ == 8) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_LINUX64
 * @brief 定义在64位Linux平台编译
 */
#        define NEFORCE_PLATFORM_LINUX64 1
#    endif
#endif

#if defined(__FreeBSD__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_FREEBSD
 * @brief 定义在FreeBSD平台编译
 */
#    define NEFORCE_PLATFORM_FREEBSD 1

#    if defined(__LP64__) || defined(_LP64) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_FREEBSD64
 * @brief 定义在64位FreeBSD平台编译
 */
#        define NEFORCE_PLATFORM_FREEBSD64 1
#    else
/**
 * @def NEFORCE_PLATFORM_FREEBSD32
 * @brief 定义在32位FreeBSD平台编译
 */
#        define NEFORCE_PLATFORM_FREEBSD32 1
#    endif
#endif


#if defined(__APPLE__) && defined(__MACH__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_MACOS
 * @brief 定义在macOS平台编译
 */
#    define NEFORCE_PLATFORM_MACOS 1

#    if defined(__LP64__) || defined(_LP64) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_PLATFORM_MACOS64
 * @brief 定义在64位macOS平台编译
 */
#        define NEFORCE_PLATFORM_MACOS64 1
#    else
/**
 * @def NEFORCE_PLATFORM_MACOS32
 * @brief 定义在32位macOS平台编译
 */
#        define NEFORCE_PLATFORM_MACOS32 1
#    endif
#endif


#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_FREEBSD) || defined(NEFORCE_PLATFORM_MACOS)
#    define NEFORCE_PLATFORM_POSIX
#    if defined(NEFORCE_PLATFORM_LINUX64) || defined(NEFORCE_PLATFORM_FREEBSD64) || defined(NEFORCE_PLATFORM_MACOS64)
#        define NEFORCE_PLATFORM_POSIX64
#    endif
#    if defined(NEFORCE_PLATFORM_LINUX32) || defined(NEFORCE_PLATFORM_FREEBSD32) || defined(NEFORCE_PLATFORM_MACOS32)
#        define NEFORCE_PLATFORM_POSIX32
#    endif
#endif

#if defined(NEFORCE_PLATFORM_FREEBSD) || defined(NEFORCE_PLATFORM_MACOS)
/**
 * @def NEFORCE_PLATFORM_BSD_LIKE
 * @brief 定义在使用BSD风格POSIX接口的平台编译
 */
#    define NEFORCE_PLATFORM_BSD_LIKE 1
#endif


#if !(defined(NEFORCE_PLATFORM_WINDOWS) || defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_FREEBSD) || \
      defined(NEFORCE_PLATFORM_MACOS))
#    error "NeForce: 不支持的操作系统"
#endif


#ifdef NEFORCE_PLATFORM_WINDOWS

#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif

#    ifndef NOMINMAX
#        define NOMINMAX
#    endif

#    ifdef bool
#        undef bool
#    endif

#    ifdef true
#        undef true
#    endif

#    ifdef false
#        undef false
#    endif

#    ifdef max
#        undef max
#    endif

#    ifdef min
#        undef min
#    endif

#endif

/** @} */ // PlatformDetection

/**
 * @defgroup CompilerDetection 编译器检测
 * @brief 检测和定义编译器的宏
 * @{
 */

#if defined(__clang__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_COMPILER_CLANG
 * @brief 定义使用Clang编译器编译
 */
#    define NEFORCE_COMPILER_CLANG 1
#endif

#if defined(__GNUC__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_COMPILER_GNUC
 * @brief 定义使用GNU编译器编译
 */
#    define NEFORCE_COMPILER_GNUC 1
#endif

#if defined(_MSC_VER) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_COMPILER_MSVC
 * @brief 定义使用Microsoft Visual C++编译器编译
 */
#    define NEFORCE_COMPILER_MSVC 1

#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_COMPILER_CLANG_CL 1
#    endif
#endif

#if defined(__GNUC__) && !defined(__clang__) && !defined(__INTEL_COMPILER) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_COMPILER_GCC
 * @brief 定义使用GCC编译器编译
 */
#    define NEFORCE_COMPILER_GCC 1
#endif

#if defined(__MINGW32__) || defined(__MINGW64__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_COMPILER_MINGW
 * @brief 定义使用MinGW编译器编译
 */
#    define NEFORCE_COMPILER_MINGW 1
#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_COMPILER_LLVM_MINGW
 * @brief 定义使用LLVM MinGW编译器编译
 */
#        define NEFORCE_COMPILER_LLVM_MINGW 1
#    endif
#endif

#if !(defined(NEFORCE_COMPILER_GNUC) || defined(NEFORCE_COMPILER_MSVC))
#    error "NeForce: 不支持的编译器"
#endif

#ifdef __clang_analyzer__
#    define NEFORCE_ANALYZER_CLANG 1
#endif

/** @} */ // CompilerDetection

/**
 * @defgroup ArchitectureDetection 架构检测
 * @brief CPU架构检测宏
 * @{
 */

#if defined(__i386__) || defined(__i386) || defined(_M_IX86) || defined(__X86__) || defined(_X86_) || \
        defined(__I86__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#    define NEFORCE_ARCH_X86_32 1 ///< 32位x86架构
#endif

#if defined(__x86_64__) || defined(__x86_64) || defined(_M_X64) || defined(__amd64__) || defined(__amd64) || \
        defined(_M_AMD64) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#    define NEFORCE_ARCH_X86_64 1 ///< 64位x86_64架构
#endif

#if defined(NEFORCE_ARCH_X86_32) || defined(NEFORCE_ARCH_X86_64)
#    define NEFORCE_ARCH_X86 1 ///< x86架构
#endif


#if (defined(__arm__) || defined(__arm) || defined(_ARM_) || defined(_M_ARM) || defined(__TARGET_ARCH_ARM)) && \
        !defined(__aarch64__) && !defined(_M_ARM64) && !defined(__ARM64_ARCH_8__)
#    define NEFORCE_ARCH_ARM32 1 ///< 32位ARM架构
#endif

#if defined(__aarch64__) || defined(__aarch64) || defined(_M_ARM64) || defined(__ARM64_ARCH_8__) || \
        defined(__ARM_ARCH_ISA_A64) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#    define NEFORCE_ARCH_AARCH64 1 ///< 64位AArch64架构
#endif

#if defined(NEFORCE_ARCH_ARM32) || defined(NEFORCE_ARCH_AARCH64)
#    define NEFORCE_ARCH_ARM 1 ///< ARM架构
#endif


#if defined(__riscv) || defined(__riscv__) || defined(riscv) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#    define NEFORCE_ARCH_RISCV 1 ///< RISC-V架构
#    if __riscv_xlen == 32 || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_ARCH_RISCV32 1 ///< 32位RISC-V
#    endif
#    if __riscv_xlen == 64 || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_ARCH_RISCV64 1 ///< 64位RISC-V
#    endif
#endif


#if defined(__loongarch__) || defined(__loongarch) || defined(__loongarch32) || defined(__loongarch64) || \
        defined(_LOONGARCH_SIM) || defined(_LOONGARCH) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#    define NEFORCE_ARCH_LOONGARCH 1 ///< LoongArch架构
#    if defined(__loongarch32) || _LOONGARCH_SIM == _ABILP32_SIM || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_ARCH_LOONGARCH32 1 ///< 32位LoongArch
#    endif
#    if defined(__loongarch64) || _LOONGARCH_SIM == _ABILP64_SIM || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_ARCH_LOONGARCH64 1 ///< 64位LoongArch
#    endif
#endif

#if !(defined(NEFORCE_ARCH_X86) || defined(NEFORCE_ARCH_ARM) || defined(NEFORCE_ARCH_RISCV) || \
      defined(NEFORCE_ARCH_LOONGARCH))
#    error "NeForce: 不支持的指令集"
#endif

/** @} */ // ArchitectureDetection

/**
 * @defgroup SimdDetection SIMD 指令集检测
 * @brief 检测硬件 SIMD 指令集支持
 * @{
 */

#if defined(NEFORCE_ARCH_X86)
#    if defined(__SSE2__) || defined(_M_X64) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_SSE2 1 ///< SSE2 指令集可用
#    endif
#    if defined(__AVX__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_AVX 1 ///< AVX 指令集可用
#    endif
#    if defined(__AVX2__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_AVX2 1 ///< AVX2 指令集可用
#    endif
#    if defined(__AVX512F__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_AVX512F 1 ///< AVX-512F 指令集可用
#    endif
#    if (defined(NEFORCE_COMPILER_MSVC) && (defined(__AVX__) || defined(__AVX2__) || defined(__AVX512F__))) || \
            defined(__SSSE3__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_SSSE3 1 ///< SSSE3 指令集可用
#    endif
#    if (defined(NEFORCE_COMPILER_MSVC) && (defined(__AVX__) || defined(__AVX2__) || defined(__AVX512F__))) || \
            defined(__SSE4_1__) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_SSE4_1 1 ///< SSE4.1 指令集可用
#    endif
#elif (defined(NEFORCE_ARCH_ARM) &&                                                                    \
       (defined(__ARM_NEON) || (defined(NEFORCE_ARCH_AARCH64) && !defined(NEFORCE_COMPILER_MSVC)))) || \
        defined(NEXUSFORCE_ENABLE_DOXYGEN)
#    define NEFORCE_SIMD_NEON 1 ///< ARM NEON 指令集可用
#endif

#if defined(NEFORCE_ARCH_ARM)
#    if defined(__ARM_FEATURE_SVE) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_SVE 1 ///< ARM SVE 指令集可用
#    endif
#    if defined(__ARM_FEATURE_SVE2) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_SVE2 1 ///< ARM SVE2 指令集可用
#    endif
#endif

#if defined(NEFORCE_ARCH_RISCV)
#    if (defined(__riscv_v_intrinsic) && (__riscv_v_intrinsic >= 11000)) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_RVV 1 ///< RISC-V RVV 指令集可用
#    endif
#endif

#if defined(NEFORCE_ARCH_LOONGARCH)
#    if defined(__loongarch_sx) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_LSX 1 ///< LoongArch LSX 指令集可用
#    endif
#    if defined(__loongarch_asx) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_LASX 1 ///< LoongArch LASX 指令集可用
#    endif
#endif

#if defined(NEFORCE_SIMD_SSE2) || defined(NEFORCE_SIMD_AVX2) || defined(NEFORCE_SIMD_NEON) ||  \
        defined(NEFORCE_SIMD_SVE) || defined(NEFORCE_SIMD_RVV) || defined(NEFORCE_SIMD_LSX) || \
        defined(NEFORCE_SIMD_LASX)
#    define NEFORCE_SUPPORT_SIMD 1 ///< SIMD 指令集可用
#endif

#if defined(NEFORCE_ARCH_X86)
#    if defined(__AES__) || (defined(_MSC_VER) && defined(NEFORCE_USING_AES_NI)) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_AES_NI 1 ///< Intel AES-NI 指令集可用
#    endif
#endif

#if defined(NEFORCE_ARCH_X86)
#    if defined(__PCLMUL__) || (defined(_MSC_VER) && defined(NEFORCE_USING_PCLMUL)) || \
            defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_PCLMUL 1 ///< PCLMULQDQ 指令集可用
#    endif
#    if (defined(__VAES__) && defined(__VPCLMULQDQ__)) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_VAES 1 ///< VAES 与 VPCLMULQDQ 指令集可用
#    endif
#endif

#if defined(NEFORCE_ARCH_ARM)
#    if defined(__ARM_FEATURE_AES) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#        define NEFORCE_SIMD_AES_ARM 1 ///< ARM AES 指令集可用
#    endif
#endif

#if defined(NEFORCE_SIMD_AES_NI) || defined(NEFORCE_SIMD_AES_ARM) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
#    define NEFORCE_SIMD_AES 1 ///< 硬件 AES 指令集可用
#endif

/** @} */ // SimdDetection

/**
 * @defgroup DataBusWidth 数据总线宽度
 * @brief 系统架构位宽检测
 * @{
 */

#if defined(NEFORCE_ARCH_X86_64) || defined(NEFORCE_ARCH_AARCH64) || defined(NEFORCE_ARCH_RISCV64) || \
        defined(NEFORCE_ARCH_LOONGARCH64) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_ARCH_BITS_64
 * @brief 定义在64位系统编译
 */
#    define NEFORCE_ARCH_BITS_64 1
#endif
#if defined(NEFORCE_ARCH_X86_32) || defined(NEFORCE_ARCH_ARM32) || defined(NEFORCE_ARCH_RISCV32) || \
        defined(NEFORCE_ARCH_LOONGARCH32) || defined(NEXUSFORCE_ENABLE_DOXYGEN)
/**
 * @def NEFORCE_ARCH_BITS_32
 * @brief 定义在32位系统编译
 */
#    define NEFORCE_ARCH_BITS_32 1
#endif

#if !(defined(NEFORCE_ARCH_BITS_64) || defined(NEFORCE_ARCH_BITS_32))
#    error "NeForce: 不支持的位宽"
#endif

/** @} */ // DataBusWidth


#if defined(NEFORCE_ARCH_X86) && defined(NEFORCE_USING_INTEL_TSX)
#    define NEFORCE_SUPPORT_INTEL_TSX 1
#endif

#ifdef NEFORCE_ARCH_BITS_64
#    define NEFORCE_SUPPORT_INTRINSIC_INT128 1
#endif

#if defined(NEFORCE_PLATFORM_LINUX) && (defined(NEFORCE_ARCH_X86_64) || defined(NEFORCE_ARCH_AARCH64))
#    define NEFORCE_SUPPORT_NATIVE_DUMP_LINUX 1
#endif

#if defined(NEFORCE_PLATFORM_FREEBSD) && (defined(NEFORCE_ARCH_X86_64) || defined(NEFORCE_ARCH_AARCH64))
#    define NEFORCE_SUPPORT_NATIVE_DUMP_FREEBSD 1
#endif

#if defined(NEFORCE_SUPPORT_NATIVE_DUMP_LINUX) || defined(NEFORCE_SUPPORT_NATIVE_DUMP_FREEBSD)
#    define NEFORCE_SUPPORT_NATIVE_DUMP_POSIX 1
#endif

#if defined(NEFORCE_PLATFORM_WINDOWS) || defined(NEFORCE_SUPPORT_NATIVE_DUMP_POSIX)
#    define NEFORCE_SUPPORT_NATIVE_DUMP 1
#endif


/**
 * @defgroup CxxStandardDetection C++标准检测
 * @brief 检测和定义C++语言标准的宏
 * @{
 */

#if (__cplusplus >= 202100L) || (_MSVC_LANG >= 202100L)
/**
 * @def NEFORCE_STANDARD_23
 * @brief 使用C++23或更高标准编译
 */
#    define NEFORCE_STANDARD_23 1
#endif
#if (__cplusplus >= 202002L) || defined(NEFORCE_STANDARD_23) || (_MSVC_LANG >= 202002L)
/**
 * @def NEFORCE_STANDARD_20
 * @brief 使用C++20或更高标准编译
 */
#    define NEFORCE_STANDARD_20 1
#endif
#if (__cplusplus >= 201703L) || defined(NEFORCE_STANDARD_20) || (_MSVC_LANG >= 201703L)
/**
 * @def NEFORCE_STANDARD_17
 * @brief 使用C++17或更高标准编译
 */
#    define NEFORCE_STANDARD_17 1
#endif
#if (__cplusplus >= 201402L) || defined(NEFORCE_STANDARD_17) || (_MSVC_LANG >= 201402L)
/**
 * @def NEFORCE_STANDARD_14
 * @brief 使用C++14或更高标准编译
 */
#    define NEFORCE_STANDARD_14 1
#endif
#if (__cplusplus >= 201103L) || defined(NEFORCE_STANDARD_14) || (_MSVC_LANG >= 201103L)
/**
 * @def NEFORCE_STANDARD_11
 * @brief 使用C++11或更高标准编译
 */
#    define NEFORCE_STANDARD_11 1
#endif
#if (__cplusplus >= 199711L) || defined(NEFORCE_STANDARD_11) || (_MSVC_LANG >= 199711L)
/**
 * @def NEFORCE_STANDARD_98
 * @brief 使用C++98或更高标准编译
 */
#    define NEFORCE_STANDARD_98 1
#endif

/** @} */ // CxxStandardDetection

#if defined(NEFORCE_COMPILER_GNUC) && !defined(NEFORCE_PLATFORM_WINDOWS)
#    define NEFORCE_VISIBILITY(LEVEL) __attribute__((visibility(LEVEL)))
#else
#    define NEFORCE_VISIBILITY(LEVEL)
#endif


#define __NEFORCE_GLOBAL_NAMESPACE__ neforce
#define NEFORCE_BEGIN_NAMESPACE__ namespace __NEFORCE_GLOBAL_NAMESPACE__ {
#define NEFORCE_END_NAMESPACE__ }
#define _NEFORCE ::__NEFORCE_GLOBAL_NAMESPACE__ ::

#define __NEFORCE_INNER_NAMESPACE__ inner
#define NEFORCE_BEGIN_INNER__ namespace __NEFORCE_INNER_NAMESPACE__ NEFORCE_VISIBILITY("hidden") {
#define NEFORCE_END_INNER__ }

#define __NEFORCE_FIBER_NAMESPACE__ fiber
#define NEFORCE_BEGIN_FIBER__ namespace __NEFORCE_FIBER_NAMESPACE__ {
#define NEFORCE_END_FIBER__ }

#define __NEFORCE_SIMD_NAMESPACE__ simd
#define NEFORCE_BEGIN_SIMD__ namespace __NEFORCE_SIMD_NAMESPACE__ {
#define NEFORCE_END_SIMD__ }

#define __NEFORCE_SCALAR_NAMESPACE__ scalar
#define NEFORCE_BEGIN_SCALAR__ namespace __NEFORCE_SCALAR_NAMESPACE__ {
#define NEFORCE_END_SCALAR__ }

#define __NEFORCE_SVE_NAMESPACE__ sve
#define NEFORCE_BEGIN_SVE__ namespace __NEFORCE_SVE_NAMESPACE__ {
#define NEFORCE_END_SVE__ }

#define __NEFORCE_CONSTANTS_NAMESPACE__ constants
#define NEFORCE_BEGIN_CONSTANTS__ namespace __NEFORCE_CONSTANTS_NAMESPACE__ {
#define NEFORCE_END_CONSTANTS__ }

#define __NEFORCE_THIS_THREAD_NAMESPACE__ this_thread
#define NEFORCE_BEGIN_THIS_THREAD__ namespace __NEFORCE_THIS_THREAD_NAMESPACE__ {
#define NEFORCE_END_THIS_THREAD__ }

#define __NEFORCE_RANGES_NAMESPACE__ ranges
#define NEFORCE_BEGIN_RANGES__ namespace __NEFORCE_RANGES_NAMESPACE__ {
#define NEFORCE_END_RANGES__ }

#define __NEFORCE_RANGES_VIEWS_NAMESPACE__ views
#define NEFORCE_BEGIN_RANGES_VIEWS__ namespace __NEFORCE_RANGES_VIEWS_NAMESPACE__ {
#define NEFORCE_END_RANGES_VIEWS__ }

#define __NEFORCE_LITERALS_NAMESPACE__ literals
#define NEFORCE_BEGIN_LITERALS__ inline namespace __NEFORCE_LITERALS_NAMESPACE__ {
#define NEFORCE_END_LITERALS__ }

#define __NEFORCE_REFLECT_NAMESPACE__ reflect
#define NEFORCE_BEGIN_REFLECT__ namespace __NEFORCE_REFLECT_NAMESPACE__ {
#define NEFORCE_END_REFLECT__ }

#define __NEFORCE_SERIALIZE_NAMESPACE__ serialize
#define NEFORCE_BEGIN_SERIALIZE__ namespace __NEFORCE_SERIALIZE_NAMESPACE__ {
#define NEFORCE_END_SERIALIZE__ }

#define __NEFORCE_DNS_NAMESPACE__ dns
#define NEFORCE_BEGIN_DNS__ namespace __NEFORCE_DNS_NAMESPACE__ {
#define NEFORCE_END_DNS__ }

#define __NEFORCE_ICMP_NAMESPACE__ icmp
#define NEFORCE_BEGIN_ICMP__ namespace __NEFORCE_ICMP_NAMESPACE__ {
#define NEFORCE_END_ICMP__ }

#define __NEFORCE_FTP_NAMESPACE__ ftp
#define NEFORCE_BEGIN_FTP__ namespace __NEFORCE_FTP_NAMESPACE__ {
#define NEFORCE_END_FTP__ }

#define __NEFORCE_HTTP_NAMESPACE__ http
#define NEFORCE_BEGIN_HTTP__ namespace __NEFORCE_HTTP_NAMESPACE__ {
#define NEFORCE_END_HTTP__ }

#define __NEFORCE_SMTP_NAMESPACE__ smtp
#define NEFORCE_BEGIN_SMTP__ namespace __NEFORCE_SMTP_NAMESPACE__ {
#define NEFORCE_END_SMTP__ }

#define __NEFORCE_TUI_NAMESPACE__ tui
#define NEFORCE_BEGIN_TUI__ namespace __NEFORCE_TUI_NAMESPACE__ {
#define NEFORCE_END_TUI__ }

#define __NEFORCE_COMPONENTS_NAMESPACE__ components
#define NEFORCE_BEGIN_COMPONENTS__ namespace __NEFORCE_COMPONENTS_NAMESPACE__ {
#define NEFORCE_END_COMPONENTS__ }


/**
 * @defgroup APIImpExpSpec API导入导出规范
 * @brief 动态库导入导出声明
 * @{
 */

#if defined(NEFORCE_COMPILER_MSVC)
/**
 * @def NEFORCE_API_EXPORT_DLL
 * @brief 在MSVC编译器下使用DLL导出
 */
#    define NEFORCE_API_EXPORT_DLL __declspec(dllexport)
/**
 * @def NEFORCE_API_IMPORT_DLL
 * @brief 在MSVC编译器下使用DLL导入
 */
#    define NEFORCE_API_IMPORT_DLL __declspec(dllimport)
#endif

#if defined(NEFORCE_COMPILER_GNUC) && !defined(NEFORCE_PLATFORM_WINDOWS)
/**
 * @def NEFORCE_API_EXPORT
 * @brief 在GNUC编译器下使用默认可见性
 */
#    define NEFORCE_API_EXPORT NEFORCE_VISIBILITY("default")
#endif

#if defined(NEFORCE_COMPILER_GNUC) && !defined(NEFORCE_PLATFORM_WINDOWS)
#    define NEFORCE_API NEFORCE_API_EXPORT
#else
#    if defined(NEFORCE_STATIC)
#        define NEFORCE_API
#    elif defined(NEFORCE_DLLEXPORTS)
#        define NEFORCE_API NEFORCE_API_EXPORT_DLL
#    else
#        define NEFORCE_API NEFORCE_API_IMPORT_DLL
#    endif
#endif

#define NEFORCE_C_API extern "C"

/** @} */ // APIImpExpSpec


#ifdef NEFORCE_STANDARD_11
#    define NEFORCE_CONSTEXPR11 constexpr
#else
#    define NEFORCE_CONSTEXPR11 inline
#endif // NEFORCE_STANDARD_11

#ifdef NEFORCE_STANDARD_14
#    define NEFORCE_CONSTEXPR14 constexpr
#else
#    define NEFORCE_CONSTEXPR14 inline
#endif // NEFORCE_STANDARD_14

#ifdef NEFORCE_STANDARD_17
#    define NEFORCE_CONSTEXPR17 constexpr
#    define NEFORCE_INLINE17 inline
#    define NEFORCE_NOEXCEPT17 noexcept
#else
#    define NEFORCE_CONSTEXPR17 inline
#    define NEFORCE_INLINE17
#    define NEFORCE_NOEXCEPT17
#endif // NEFORCE_STANDARD_17

#ifdef NEFORCE_STANDARD_20
#    define NEFORCE_CONSTEXPR20 constexpr
#    define NEFORCE_CONSTEVAL20 consteval
#else
#    define NEFORCE_CONSTEXPR20 inline
#    define NEFORCE_CONSTEVAL20 constexpr
#endif // NEFORCE_STANDARD_20

#ifdef NEFORCE_STANDARD_23
#    define NEFORCE_CONSTEXPR23 constexpr
#else
#    define NEFORCE_CONSTEXPR23 inline
#endif // NEFORCE_STANDARD_23


#ifdef NEFORCE_STANDARD_17
#    define NEFORCE_IF_CONSTEXPR if constexpr
#else
#    define NEFORCE_IF_CONSTEXPR if
#endif


#ifdef NEFORCE_STANDARD_17
#    define NEFORCE_NODISCARD [[nodiscard]]
#    define NEFORCE_LEAK_NODISCARD [[nodiscard("discard this return value will cause memory leaks.")]]
#else
#    define NEFORCE_NODISCARD
#    define NEFORCE_LEAK_NODISCARD
#endif

#ifdef NEFORCE_STANDARD_14
#    define NEFORCE_DEPRECATED [[deprecated]]
#    define NEFORCE_DEPRECATED_FOR(MSG) [[deprecated(MSG)]]
#    define NEFORCE_DEPRECATED_VERSION(TARGET, VERSION, INSTEAD) \
        [[deprecated(TARGET " will be removed after " VERSION ", using " INSTEAD " instead")]]
#else
#    define NEFORCE_DEPRECATED
#    define NEFORCE_DEPRECATED_FOR(MSG)
#    define NEFORCE_DEPRECATED_VERSION(TARGET, VERSION, INSTEAD)
#endif


#if defined(NEFORCE_COMPILER_GNUC) && !defined(NEFORCE_STANDARD_17)
#    define NEFORCE_UNUSED __attribute__((unused))
#elif defined(NEFORCE_STANDARD_17)
#    define NEFORCE_UNUSED [[maybe_unused]]
#else
#    define NEFORCE_UNUSED
#endif


/**
 * @defgroup PerformanceHints 性能优化提示
 * @brief 编译器性能优化相关的宏定义
 * @{
 */

/**
 * @def NEFORCE_OPTIMIZE(LEVEL)
 * @brief 为单个函数指定优化级别
 * @param LEVEL 优化级别，如 "O0", "O1", "O2", "O3", "Os", "Ofast"
 */
#ifdef NEFORCE_COMPILER_GCC
#    define NEFORCE_OPTIMIZE(LEVEL) __attribute__((optimize(LEVEL)))
#else
#    define NEFORCE_OPTIMIZE(LEVEL)
#endif


/**
 * @def NEFORCE_HOT
 * @brief 指定函数被编译器优化代码布局以提高缓存局部性
 */
#ifdef NEFORCE_COMPILER_GNUC
#    define NEFORCE_HOT __attribute__((hot))
#else
#    define NEFORCE_HOT
#endif

/**
 * @def NEFORCE_COLD
 * @brief 指定函数被编译器移出热点路径
 */
#ifdef NEFORCE_COMPILER_GNUC
#    define NEFORCE_COLD __attribute__((cold))
#else
#    define NEFORCE_COLD
#endif


/**
 * @def NEFORCE_NOINLINE
 * @brief 禁止编译器内联函数
 */
#if defined(NEFORCE_COMPILER_GNUC)
#    define NEFORCE_NOINLINE __attribute__((noinline))
#elif defined(NEFORCE_COMPILER_MSVC)
#    define NEFORCE_NOINLINE __declspec(noinline)
#else
#    define NEFORCE_NOINLINE
#endif


/**
 * @def NEFORCE_TARGET(ARCH)
 * @brief 为函数指定目标指令集
 * @param ARCH 指令集名称，如 "sse4.2", "avx2", "avx512f"
 */
#if defined(NEFORCE_COMPILER_GNUC) || defined(NEFORCE_COMPILER_CLANG)
#    define NEFORCE_TARGET(ARCH) __attribute__((target(ARCH)))
#else
#    define NEFORCE_TARGET(ARCH)
#endif

/**
 * @def NEFORCE_TARGET_CLONES(ARCH_LIST)
 * @brief 创建函数的多个版本，运行时自动选择最优版本
 * @param ARCH_LIST 以逗号分隔的指令集列表，如 "sse4.2,avx,avx2"
 */
#if defined(NEFORCE_COMPILER_GCC) && !defined(NEFORCE_COMPILER_CLANG)
#    define NEFORCE_TARGET_CLONES(ARCH_LIST) __attribute__((target_clones(ARCH_LIST)))
#else
#    define NEFORCE_TARGET_CLONES(ARCH_LIST)
#endif


/**
 * @def NEFORCE_ALWAYS_INLINE
 * @brief 强制编译器内联函数
 */
#ifdef NEFORCE_COMPILER_GNUC
#    define NEFORCE_ALWAYS_INLINE __attribute__((always_inline))
#elif defined(NEFORCE_COMPILER_MSVC)
#    define NEFORCE_ALWAYS_INLINE __forceinline
#else
#    define NEFORCE_ALWAYS_INLINE
#endif

/**
 * @def NEFORCE_ALWAYS_INLINE_INLINE
 * @brief 强制内联并显式添加 inline 关键字
 */
#ifdef NEFORCE_COMPILER_MSVC
#    define NEFORCE_ALWAYS_INLINE_INLINE NEFORCE_ALWAYS_INLINE
#else
#    define NEFORCE_ALWAYS_INLINE_INLINE NEFORCE_ALWAYS_INLINE inline
#endif


/**
 * @def NEFORCE_UNLIKELY
 * @brief 提示编译器该分支不太可能执行
 */
#ifdef NEFORCE_STANDARD_17
#    define NEFORCE_UNLIKELY [[unlikely]]
#else
#    define NEFORCE_UNLIKELY
#endif

/**
 * @def NEFORCE_LIKELY
 * @brief 提示编译器该分支很可能执行
 */
#ifdef NEFORCE_STANDARD_20
#    define NEFORCE_LIKELY [[likely]]
#else
#    define NEFORCE_LIKELY
#endif

/**
 * @def NEFORCE_NORETURN
 * @brief 标记函数不会返回
 */
#if defined(NEFORCE_STANDARD_11)
#    define NEFORCE_NORETURN [[noreturn]]
#elif defined(NEFORCE_COMPILER_GNUC)
#    define NEFORCE_NORETURN __attribute__((noreturn))
#elif defined(NEFORCE_COMPILER_MSVC)
#    define NEFORCE_NORETURN __declspec(noreturn)
#else
#    define NEFORCE_NORETURN
#endif


/**
 * @def NEFORCE_PURE_FUNCTION
 * @brief 标记函数为纯函数（仅依赖参数）
 */
#ifdef NEFORCE_COMPILER_GNUC
#    define NEFORCE_PURE_FUNCTION __attribute__((__pure__))
#else
#    define NEFORCE_PURE_FUNCTION
#endif

/**
 * @def NEFORCE_CONST_FUNCTION
 * @brief 标记函数为常量函数（只读全局状态）
 */
#ifdef NEFORCE_COMPILER_GNUC
#    define NEFORCE_CONST_FUNCTION __attribute__((__const__))
#else
#    define NEFORCE_CONST_FUNCTION
#endif


/**
 * @def NEFORCE_NOVTABLE
 * @brief 抑制虚表生成
 */
#if defined(NEFORCE_COMPILER_GNUC)
#    define NEFORCE_NOVTABLE __attribute__((novtable))
#elif defined(NEFORCE_COMPILER_MSVC)
#    define NEFORCE_NOVTABLE __declspec(novtable)
#else
#    define NEFORCE_NOVTABLE
#endif

/**
 * @def NEFORCE_ALLOCATOR
 * @brief MSVC 内存分配函数提示
 */
#ifdef NEFORCE_COMPILER_MSVC
#    define NEFORCE_ALLOCATOR __declspec(allocator)
#else
#    define NEFORCE_ALLOCATOR
#endif

/**
 * @def NEFORCE_ALLOC_OPTIMIZE
 * @brief 标记分配器函数，提示编译器进行优化
 */
#if defined(NEFORCE_COMPILER_GNUC)
#    define NEFORCE_ALLOC_OPTIMIZE NEFORCE_ALWAYS_INLINE
#elif defined(NEFORCE_COMPILER_MSVC)
#    define NEFORCE_ALLOC_OPTIMIZE NEFORCE_ALLOCATOR
#else
#    define NEFORCE_ALLOC_OPTIMIZE
#endif


/**
 * @def NEFORCE_RESTRICT
 * @brief 指示指针不与其他指针别名，以助编译器优化
 */
#if defined(NEFORCE_COMPILER_GNUC)
#    define NEFORCE_RESTRICT __restrict__
#else
#    define NEFORCE_RESTRICT __restrict
#endif


/**
 * @def NEFORCE_NO_TSAN
 * @brief 禁用线程检查 ThreadSanitizer
 */
#ifdef NEFORCE_COMPILER_CLANG
#    define NEFORCE_NO_TSAN __attribute__((no_sanitize("thread")))
#elif defined(NEFORCE_COMPILER_GCC)
#    define NEFORCE_NO_TSAN __attribute__((no_sanitize_thread))
#else
#    define NEFORCE_NO_TSAN
#endif

/**
 * @def NEFORCE_NO_ASAN
 * @brief 禁用地址检查 AddressSanitizer
 */
#ifdef NEFORCE_COMPILER_CLANG
#    define NEFORCE_NO_ASAN __attribute__((no_sanitize("address")))
#elif defined(NEFORCE_COMPILER_GCC)
#    define NEFORCE_NO_ASAN __attribute__((no_sanitize_address))
#else
#    define NEFORCE_NO_ASAN
#endif

/**
 * @def NEFORCE_NO_MSAN
 * @brief 禁用内存检查 MemorySanitizer
 */
#ifdef NEFORCE_COMPILER_CLANG
#    define NEFORCE_NO_MSAN __attribute__((no_sanitize("memory")))
#else
#    define NEFORCE_NO_MSAN
#endif

/**
 * @def NEFORCE_NO_UBSAN
 * @brief 禁用未定义行为检查 UndefinedBehaviorSanitizer
 */
#ifdef NEFORCE_COMPILER_CLANG
#    define NEFORCE_NO_UBSAN __attribute__((no_sanitize("undefined")))
#elif defined(NEFORCE_COMPILER_GCC)
#    define NEFORCE_NO_UBSAN __attribute__((no_sanitize_undefined))
#else
#    define NEFORCE_NO_UBSAN
#endif

/**
 * @def NEFORCE_HAS_ADDRESS_SANITIZER
 * @brief 是否由 AddressSanitizer 插桩
 */
#if defined(__SANITIZE_ADDRESS__)
#    define NEFORCE_HAS_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#    if __has_feature(address_sanitizer)
#        define NEFORCE_HAS_ADDRESS_SANITIZER 1
#    endif
#endif

/**
 * @def NEFORCE_HAS_MEMORY_SANITIZER
 * @brief 是否由 MemorySanitizer 插桩
 */
#if defined(__has_feature)
#    if __has_feature(memory_sanitizer)
#        define NEFORCE_HAS_MEMORY_SANITIZER 1
#    endif
#endif

/**
 * @def NEFORCE_HAS_THREAD_SANITIZER
 * @brief 是否由 ThreadSanitizer 插桩
 */
#if defined(__SANITIZE_THREAD__)
#    define NEFORCE_HAS_THREAD_SANITIZER 1
#elif defined(__has_feature)
#    if __has_feature(thread_sanitizer)
#        define NEFORCE_HAS_THREAD_SANITIZER 1
#    endif
#endif

/**
 * @def NEFORCE_SANITIZED_SCAN
 * @brief 是否需要使用不越界的标量扫描实现
 */
#if defined(NEFORCE_HAS_ADDRESS_SANITIZER) || defined(NEFORCE_HAS_MEMORY_SANITIZER) || \
        defined(NEFORCE_HAS_THREAD_SANITIZER)
#    define NEFORCE_SANITIZED_SCAN 1
#endif

/** @} */ // PerformanceHints

/**
 * @defgroup TypeRangeMacros 类型范围宏
 * @brief 用于遍历类型列表的宏
 *
 * 提供宏定义，用于在代码生成时遍历各种类型列表。
 * @{
 */

#ifdef NEFORCE_STANDARD_20
/**
 * @def NEFORCE_MACRO_RANGE_UNICODE_CHARS
 * @brief Unicode字符类型列表宏
 */
#    define NEFORCE_MACRO_RANGE_UNICODE_CHARS(MAC) \
        MAC(char8_t)                               \
        MAC(char16_t)                              \
        MAC(char32_t)
#else
#    define NEFORCE_MACRO_RANGE_UNICODE_CHARS(MAC) \
        MAC(char16_t)                              \
        MAC(char32_t)
#endif

/**
 * @def NEFORCE_MACRO_RANGE_CHARS
 * @brief 所有字符类型列表宏
 */
#define NEFORCE_MACRO_RANGE_CHARS(MAC) \
    MAC(char)                          \
    MAC(wchar_t)                       \
    NEFORCE_MACRO_RANGE_UNICODE_CHARS(MAC)

/**
 * @def NEFORCE_MACRO_RANGE_SIGNED_INT
 * @brief 有符号整数类型列表宏
 */
#define NEFORCE_MACRO_RANGE_SIGNED_INT(MAC) \
    MAC(signed char)                        \
    MAC(short)                              \
    MAC(int)                                \
    MAC(long)                               \
    MAC(long long)

/**
 * @def NEFORCE_MACRO_RANGE_UNSIGNED_INT
 * @brief 无符号整数类型列表宏
 */
#define NEFORCE_MACRO_RANGE_UNSIGNED_INT(MAC) \
    MAC(unsigned char)                        \
    MAC(unsigned short)                       \
    MAC(unsigned int)                         \
    MAC(unsigned long)                        \
    MAC(unsigned long long)

/**
 * @def NEFORCE_MACRO_RANGE_INT
 * @brief 所有整数类型列表宏
 */
#define NEFORCE_MACRO_RANGE_INT(MAC)    \
    NEFORCE_MACRO_RANGE_SIGNED_INT(MAC) \
    NEFORCE_MACRO_RANGE_UNSIGNED_INT(MAC)

/**
 * @def NEFORCE_MACRO_RANGE_FLOAT
 * @brief 浮点类型列表宏
 */
#define NEFORCE_MACRO_RANGE_FLOAT(MAC) \
    MAC(float)                         \
    MAC(double)                        \
    MAC(long double)

/**
 * @def NEFORCE_MACRO_RANGE_ARITHMETIC
 * @brief 所有算术类型列表宏
 */
#define NEFORCE_MACRO_RANGE_ARITHMETIC(MAC) \
    NEFORCE_MACRO_RANGE_CHARS(MAC)          \
    NEFORCE_MACRO_RANGE_INT(MAC)            \
    NEFORCE_MACRO_RANGE_FLOAT(MAC)

/**
 * @def NEFORCE_MACRO_RANGES_CV
 * @brief cv限定符列表宏
 */
#define NEFORCE_MACRO_RANGES_CV(MAC) \
    MAC(const)                       \
    MAC(volatile)                    \
    MAC(const volatile)

/**
 * @def NEFORCE_MACRO_RANGES_CV_REF
 * @brief cv和引用限定符列表宏
 */
#define NEFORCE_MACRO_RANGES_CV_REF(MAC) \
    MAC(&)                               \
    MAC(const&)                          \
    MAC(volatile&)                       \
    MAC(const volatile&)                 \
    MAC(&&)                              \
    MAC(const&&)                         \
    MAC(volatile&&)                      \
    MAC(const volatile&&)

/**
 * @def NEFORCE_MACRO_RANGES_CV_REF_NOEXCEPT
 * @brief cv、引用和noexcept限定符列表宏
 */
#define NEFORCE_MACRO_RANGES_CV_REF_NOEXCEPT(MAC) \
    MAC(noexcept)                                 \
    MAC(const noexcept)                           \
    MAC(volatile noexcept)                        \
    MAC(const volatile noexcept)                  \
    MAC(& noexcept)                               \
    MAC(const& noexcept)                          \
    MAC(volatile& noexcept)                       \
    MAC(const volatile& noexcept)                 \
    MAC(&& noexcept)                              \
    MAC(const&& noexcept)                         \
    MAC(volatile&& noexcept)                      \
    MAC(const volatile&& noexcept)

/** @} */ // TypeRangeMacros


#ifndef NEFORCE_CONCAT
#    define NEFORCE_DETAIL_CONCAT_IMPL(a, b) a##b
#    define NEFORCE_CONCAT(a, b) NEFORCE_DETAIL_CONCAT_IMPL(a, b)
#endif


#endif // NEFORCE_CORE_CONFIG_CPPCONFIG_HPP__
