#ifndef NEFORCE_CORE_TIME_HARDWARE_COUNTER_HPP__
#define NEFORCE_CORE_TIME_HARDWARE_COUNTER_HPP__

/**
 * @file hardware_counter.hpp
 * @brief 硬件计数器
 *
 * 此文件提供了硬件计数器，按目标架构选择后端。
 */

#include "NeForce/core/time/tsc.hpp"
#if defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_PLATFORM_WINDOWS) && defined(NEFORCE_COMPILER_MSVC)
#    include <intrin.h>
#    ifdef NEFORCE_COMPILER_CLANG_CL
#        include <intrin0.inl.h>
#    endif
#endif
NEFORCE_BEGIN_NAMESPACE__

/**
 * @defgroup HardwareCounter 硬件计数器
 * @brief 硬件计数器 tick 读取与校准换算
 * @{
 */

/**
 * @struct hardware_counter
 * @brief 多平台硬件计数器
 *
 * 按编译目标选择硬件计数器后端：
 * - x86：TSC
 * - AArch64：CNTVCT_EL0
 * - RISC-V64：time CSR
 * - LoongArch64：rdtime
 *
 * @warning 硬件计数器不具备墙上时钟语义，不能用于日志时间、事件时间戳、跨线程或跨机器排序
 */
struct NEFORCE_API hardware_counter {
    /**
     * @brief 查询当前编译目标是否包含硬件计数器后端
     * @return 提供了可用后端时返回 true
     */
    NEFORCE_NODISCARD static constexpr bool has_backend() noexcept {
#if defined(NEFORCE_ARCH_X86) ||                                                                                     \
        (defined(NEFORCE_ARCH_AARCH64) && (!defined(NEFORCE_PLATFORM_WINDOWS) || defined(NEFORCE_COMPILER_MSVC))) || \
        (defined(NEFORCE_ARCH_RISCV) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX)) ||         \
        (defined(NEFORCE_ARCH_LOONGARCH) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX))
        return true;
#else
        return false;
#endif
    }

    /**
     * @brief 初始化并校准硬件计数器
     * @return 硬件计数器是否可用于计时
     * @note 幂等且线程安全
     */
    static bool initialize() noexcept;

    /**
     * @brief 查询计数器是否可用于计时
     * @return 已成功初始化并完成校准后返回 true
     */
    NEFORCE_NODISCARD static bool is_available() noexcept;

    /**
     * @brief 读取带指令顺序保证的原始计数器
     * @return 当前计数器的原始 tick，没有后端的平台固定返回 0
     * @note 屏障不保证此前存储对其他核心可见，需要存储可见性时调用方需额外执行存储屏障
     */
    NEFORCE_ALWAYS_INLINE static uint64_t read_serialized() noexcept {
#if defined(NEFORCE_ARCH_X86)
        return tsc_counter::read_serialized();
#elif defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_PLATFORM_WINDOWS) && defined(NEFORCE_COMPILER_MSVC)
        ::_ReadWriteBarrier();
        ::__isb(0xF);
        const uint64_t ticks = static_cast<uint64_t>(::_ReadStatusReg(0x5F02));
        ::__isb(0xF);
        ::_ReadWriteBarrier();
        return ticks;
#elif defined(NEFORCE_ARCH_AARCH64) && !defined(NEFORCE_PLATFORM_WINDOWS)
        uint64_t value = 0;
        asm volatile("isb\n\tmrs %0, cntvct_el0\n\tisb" : "=r"(value)::"memory");
        return value;
#elif defined(NEFORCE_ARCH_RISCV) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX)
        uint64_t value = 0;
        asm volatile("fence\n\trdtime %0\n\tfence" : "=r"(value)::"memory");
        return value;
#elif defined(NEFORCE_ARCH_LOONGARCH) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX)
        uint64_t value = 0;
        asm volatile("dbar 0\n\trdtime.d %0, $zero\n\tdbar 0" : "=r"(value)::"memory");
        return value;
#else
        return 0;
#endif
    }

    /**
     * @brief 读取无任何顺序保证的原始计数器
     * @return 当前计数器的原始 tick，没有后端的平台固定返回 0
     * @warning 不保证指令顺序
     */
    NEFORCE_ALWAYS_INLINE static uint64_t read_relaxed() noexcept {
#if defined(NEFORCE_ARCH_X86)
        return tsc_counter::read_relaxed();
#elif defined(NEFORCE_ARCH_AARCH64) && defined(NEFORCE_PLATFORM_WINDOWS) && defined(NEFORCE_COMPILER_MSVC)
        return static_cast<uint64_t>(::_ReadStatusReg(0x5F02));
#elif defined(NEFORCE_ARCH_AARCH64) && !defined(NEFORCE_PLATFORM_WINDOWS)
        uint64_t value = 0;
        asm volatile("mrs %0, cntvct_el0" : "=r"(value));
        return value;
#elif defined(NEFORCE_ARCH_RISCV) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX)
        uint64_t value = 0;
        asm volatile("rdtime %0" : "=r"(value));
        return value;
#elif defined(NEFORCE_ARCH_LOONGARCH) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX)
        uint64_t value = 0;
        asm volatile("rdtime.d %0, $zero" : "=r"(value));
        return value;
#else
        return 0;
#endif
    }

    /**
     * @brief 获取校准后的计数器频率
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

/** @} */ // HardwareCounter

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_TIME_HARDWARE_COUNTER_HPP__
