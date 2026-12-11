#ifndef NEFORCE_CORE_MEMORY_SECURE_ALLOCATOR_HPP__
#define NEFORCE_CORE_MEMORY_SECURE_ALLOCATOR_HPP__
#include "NeForce/core/memory/standard_allocator.hpp"
NEFORCE_BEGIN_NAMESPACE__

template <typename T>
class secure_allocator {
public:
    using value_type = T;
    using pointer = T*;
    using size_type = typename standard_allocator<T>::size_type;
    using is_always_equal = true_type;

    /**
     * @struct rebind
     * @brief 重新绑定到其他元素类型
     * @tparam U 新的元素类型
     */
    template <typename U>
    struct rebind {
        using other = secure_allocator<U>;
    };

public:
    secure_allocator() noexcept = default;
    ~secure_allocator() noexcept = default;

    template <typename U>
    secure_allocator(const secure_allocator<U>& /*unused*/) noexcept {}

    /**
     * @brief 分配内存
     * @param n 元素数量
     * @return 指向分配内存的指针
     * @throws allocate_exception 分配失败时抛出
     */
    NEFORCE_ALLOC_NODISCARD NEFORCE_CONSTEXPR20 static pointer allocate(const size_type n) {
        return standard_allocator<T>::allocate(n);
    }

    /**
     * @brief 分配单个元素内存
     * @return 指向分配内存的指针
     * @throws allocate_exception 分配失败时抛出
     */
    NEFORCE_ALLOC_NODISCARD NEFORCE_CONSTEXPR20 static pointer allocate() {
        return standard_allocator<T>::allocate(1);
    }

    /**
     * @brief 清零后释放内存
     * @param p 内存指针
     * @param n 先前分配的元素数量
     */
    NEFORCE_CONSTEXPR20 static void deallocate(pointer p, const size_type n) noexcept {
        memory_set(p, n, initialize<T>());
        standard_allocator<T>::deallocate(p, n);
    }

    /**
     * @brief 获取可分配的最大元素数量
     * @return 最大元素数量
     */
    NEFORCE_NODISCARD static constexpr size_type max_size() noexcept {
        return standard_allocator<T>::max_size();
    }

    /**
     * @brief 复制容器时选择分配器
     * @return 自身副本
     */
    NEFORCE_NODISCARD NEFORCE_CONSTEXPR20 secure_allocator select_on_container_copy_construction() const noexcept {
        return *this;
    }
};

template <typename T, typename U>
NEFORCE_NODISCARD bool operator==(const secure_allocator<T>& /*unused*/,
                                  const secure_allocator<U>& /*unused*/) noexcept {
    return true;
}

template <typename T, typename U>
NEFORCE_NODISCARD bool operator!=(const secure_allocator<T>& /*unused*/,
                                  const secure_allocator<U>& /*unused*/) noexcept {
    return false;
}

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_MEMORY_SECURE_ALLOCATOR_HPP__
