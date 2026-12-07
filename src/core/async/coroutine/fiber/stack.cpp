#include <NeForce/core/async/coroutine/fiber/stack.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/system/sysinfo.hpp>
#if defined(NEFORCE_PLATFORM_WINDOWS)
#    include <windows.h>
#else
#    include <sys/mman.h>
#    include <unistd.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FIBER__

namespace {
    size_t page_size() noexcept {
        static const size_t page = sysinfo::instance().get_system_info().page_size;
        return page;
    }

    size_t align_up(const size_t value, const size_t alignment) noexcept {
        return (value + alignment - 1) & ~(alignment - 1);
    }

#ifdef NEFORCE_PLATFORM_POSIX
    int map_flags() noexcept {
#    if defined(MAP_ANONYMOUS)
        return MAP_PRIVATE | MAP_ANONYMOUS;
#    else
        return MAP_PRIVATE | MAP_ANON;
#    endif
    }
#endif
} // namespace

stack_block virtual_stack_allocator::allocate(const size_t minimum) {
    const size_t page = page_size();
    const size_t requested = minimum < minimum_stack_size ? minimum_stack_size : minimum;
    const size_t writable = align_up(requested, page);
    const size_t total = writable + page;

#if defined(NEFORCE_PLATFORM_WINDOWS)
    void* allocation = ::VirtualAlloc(nullptr, total, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (allocation == nullptr) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::not_enough_memory)));
    }
    DWORD previous = 0;
    if (::VirtualProtect(allocation, page, PAGE_NOACCESS, &previous) == 0) {
        static_cast<void>(::VirtualFree(allocation, 0, MEM_RELEASE));
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::not_enough_memory)));
    }
#else
    void* allocation = ::mmap(nullptr, total, PROT_READ | PROT_WRITE, map_flags(), -1, 0);
    if (allocation == MAP_FAILED) {
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::not_enough_memory)));
    }
    if (::mprotect(allocation, page, PROT_NONE) != 0) {
        static_cast<void>(::munmap(allocation, total));
        NEFORCE_THROW_EXCEPTION(system_exception(make_error_code(errc::not_enough_memory)));
    }
#endif

    stack_block block{};
    block.base = static_cast<char*>(allocation) + page;
    block.size = writable;
    block.allocation = allocation;
    block.allocation_size = total;
    return block;
}

void virtual_stack_allocator::release(const stack_block block) noexcept {
    if (block.allocation == nullptr) {
        return;
    }
#if defined(NEFORCE_PLATFORM_WINDOWS)
    static_cast<void>(::VirtualFree(block.allocation, 0, MEM_RELEASE));
#else
    static_cast<void>(::munmap(block.allocation, block.allocation_size));
#endif
}

NEFORCE_END_FIBER__
NEFORCE_END_NAMESPACE__
