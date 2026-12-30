#ifndef NEFORCE_SRC_CORE_TIME_TSC_DETAIL_HPP__
#define NEFORCE_SRC_CORE_TIME_TSC_DETAIL_HPP__
#include <NeForce/core/typeinfo/types.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__
namespace tsc_detail {
    struct cpuid_info {
        uint32_t max_extended_leaf{0};
        uint32_t leaf1_edx{0};
        uint32_t leaf7_edx{0};
    };

    inline bool is_invariant_tsc_supported(const cpuid_info& info) noexcept {
        return info.max_extended_leaf >= 0x80000007U && (info.leaf1_edx & (1U << 4)) != 0 &&
               (info.leaf7_edx & (1U << 8)) != 0;
    }
} // namespace tsc_detail
NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_CORE_TIME_TSC_DETAIL_HPP__
