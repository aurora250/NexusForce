#include <NeForce/core/async/coroutine/task.hpp>
#ifdef NEFORCE_STANDARD_20
NEFORCE_BEGIN_NAMESPACE__

string async_error_category::message(const int32_t ev) const {
    switch (static_cast<async_error>(ev)) {
        case async_error::no_running_executor:
            return string("no running executor");
        case async_error::invalid_task:
            return string("invalid task");
        default:
            return string("unknown async error");
    }
}

const error_category& async_category() noexcept {
    static async_error_category category;
    return category;
}

NEFORCE_END_NAMESPACE__
#endif
