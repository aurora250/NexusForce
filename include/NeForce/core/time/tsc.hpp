#ifndef NEFORCE_CORE_TIME_TSC_HPP__
#define NEFORCE_CORE_TIME_TSC_HPP__

/**
 * @file tsc.hpp
 * @brief x86 时间戳计数器
 *
 * 此文件提供了 x86 时间戳计数器（Time Stamp Counter）的 tick 读取与校准换算能力。
 */

#include "NeForce/core/time/duration.hpp"
#if defined(NEFORCE_ARCH_X86) && defined(NEFORCE_COMPILER_MSVC)
#    include <emmintrin.h>
#    include <intrin.h>
#    ifdef NEFORCE_COMPILER_CLANG_CL
#        include <intrin0.inl.h>
#    endif
#endif
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup TscCounter TSC 计数器
 * @brief x86 时间戳计数器的校准与原始 tick 读取
 * @{
 */

/**
 * @struct tsc_counter
 * @brief x86 TSC 硬件计数器
 *
 * 使用流程：
 * - 程序启动阶段调用 initialize()
 * - 使用前通过 is_available() 判断是否可以计时
 * - 在区间两端用 read_serialized() 读取原始 tick，区间结束后统一调用 to_nanoseconds() 换算
 *
 * @warning TSC 不具备墙上时钟语义，不能用于日志时间、事件时间戳、跨线程或跨机器排序
 * @warning TSC 只在同一核心上保证区间可比，线程迁移或跨 socket 比较可能得到错误结果
 */
struct NEFORCE_API tsc_counter {
    /**
     * @brief 初始化并校准硬件计数器
     * @return 硬件计数器是否可用于计时
     * @note 幂等且线程安全
     */
    static bool initialize() noexcept;

    /**
     * @brief 查询计数器是否可用于计时
     * @return 已成功初始化且满足 invariant TSC 要求时返回 true
     */
    NEFORCE_NODISCARD static bool is_available() noexcept;

    /**
     * @brief 读取带完整指令顺序保证的原始 TSC
     * @return 当前 TSC 的原始 tick，不支持的架构固定返回 0
     * @note 屏障不保证此前存储对其他核心可见，需要存储可见性时调用方需额外执行存储屏障
     */
    NEFORCE_ALWAYS_INLINE static uint64_t read_serialized() noexcept {
#ifdef NEFORCE_ARCH_X86
#    ifdef NEFORCE_COMPILER_MSVC
        ::_ReadWriteBarrier();
        ::_mm_lfence();
        const uint64_t ticks = static_cast<uint64_t>(::__rdtsc());
        ::_mm_lfence();
        ::_ReadWriteBarrier();
        return ticks;
#    else
        uint32_t low = 0;
        uint32_t high = 0;
        asm volatile("lfence\n\trdtsc\n\tlfence" : "=a"(low), "=d"(high)::"memory");
        return (static_cast<uint64_t>(high) << 32) | static_cast<uint64_t>(low);
#    endif
#else
        return 0;
#endif
    }

    /**
     * @brief 读取无任何顺序保证的原始 TSC
     * @return 当前 TSC 的原始 tick，不支持的架构固定返回 0
     * @warning 不保证指令顺序
     */
    NEFORCE_ALWAYS_INLINE static uint64_t read_relaxed() noexcept {
#ifdef NEFORCE_ARCH_X86
#    ifdef NEFORCE_COMPILER_MSVC
        return static_cast<uint64_t>(::__rdtsc());
#    else
        uint32_t low = 0;
        uint32_t high = 0;
        asm volatile("rdtsc" : "=a"(low), "=d"(high));
        return (static_cast<uint64_t>(high) << 32) | static_cast<uint64_t>(low);
#    endif
#else
        return 0;
#endif
    }

    /**
     * @brief 获取校准后的 TSC 频率
     * @return 每秒 tick 数，计数器不可用时返回 0
     */
    NEFORCE_NODISCARD static uint64_t ticks_per_second() noexcept;

    /**
     * @brief 将 tick 差值换算为纳秒
     * @param ticks 两个 tick 的差值
     * @return 纳秒数，计数器不可用时返回 0，超出 int64 范围时饱和到该类型最大值
     */
    NEFORCE_NODISCARD static nanoseconds to_nanoseconds(uint64_t ticks) noexcept;
};

/** @} */ // TscCounter

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_TIME_TSC_HPP__
