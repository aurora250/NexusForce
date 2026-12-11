#include <NeForce/core/async/coroutine/frame_alloc.hpp>
#ifdef NEFORCE_STANDARD_20
#    include <NeForce/core/memory/memory_pool.hpp>
#    include <NeForce/core/typeinfo/type_traits.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t frame_alignment = 64;
    constexpr size_t frame_header = sizeof(void*);
} // namespace


void* coroutine_frame_alloc::operator new(const size_t size) {
    auto* raw = static_cast<byte_t*>(system_memory_pool().allocate(size + frame_alignment + frame_header));
    const auto base = reinterpret_cast<uintptr_t>(raw) + frame_header;
    const auto aligned = (base + (frame_alignment - 1)) & ~static_cast<uintptr_t>(frame_alignment - 1);
    auto* frame = reinterpret_cast<byte_t*>(aligned);
    *reinterpret_cast<void**>(frame - frame_header) = raw;
    return frame;
}

void coroutine_frame_alloc::operator delete(void* ptr, const size_t /*size*/) noexcept {
    if (ptr == nullptr) {
        return;
    }
    auto* frame = static_cast<byte_t*>(ptr);
    system_memory_pool().deallocate(*reinterpret_cast<void**>(frame - frame_header));
}

NEFORCE_END_NAMESPACE__
#endif
