#include <NeForce/core/async/io/registered_buffer.hpp>
NEFORCE_BEGIN_NAMESPACE__

void registered_buffer::release() noexcept {
    if (owner_ != nullptr) {
        owner_->release_buffer(index_);
        owner_ = nullptr;
        index_ = 0;
        view_ = memory_view<char>{};
    }
}

registered_buffer::registered_buffer(registered_buffer&& other) noexcept :
owner_(other.owner_),
index_(other.index_),
view_(other.view_) {
    other.owner_ = nullptr;
    other.index_ = 0;
    other.view_ = memory_view<char>{};
}

registered_buffer& registered_buffer::operator=(registered_buffer&& other) noexcept {
    if (this != &other) {
        release();
        owner_ = other.owner_;
        index_ = other.index_;
        view_ = other.view_;
        other.owner_ = nullptr;
        other.index_ = 0;
        other.view_ = memory_view<char>{};
    }
    return *this;
}

registered_buffer::~registered_buffer() { release(); }

expected<registered_buffer, error_code> registered_buffer::acquire(reactor& ctx) {
    if (ctx.buffer_pool_size() == 0) {
        return unexpected<error_code>(make_error_code(errc::resource_unavailable_try_again));
    }
    uint32_t index = 0;
    void* data = nullptr;
    size_t size = 0;
    if (!ctx.acquire_buffer(index, data, size)) {
        return unexpected<error_code>(make_error_code(errc::resource_unavailable_try_again));
    }
    registered_buffer buffer;
    buffer.owner_ = &ctx;
    buffer.index_ = index;
    buffer.view_ = memory_view<char>(static_cast<char*>(data), size);
    return buffer;
}

NEFORCE_END_NAMESPACE__
