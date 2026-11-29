#include <NeForce/core/async/execution/executor.hpp>
NEFORCE_BEGIN_NAMESPACE__

inline_executor& make_inline_executor() noexcept {
    static inline_executor executor;
    return executor;
}

NEFORCE_END_NAMESPACE__
