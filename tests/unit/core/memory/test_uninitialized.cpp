#include <NeForce/core/algorithm/type_erase.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/memory/uninitialized.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct construct_counter {
        static size_t constructions;
        static size_t destructions;
        int value;

        construct_counter(int v = 0) :
        value(v) {
            ++constructions;
        }
        construct_counter(const construct_counter& other) :
        value(other.value) {
            ++constructions;
        }
        construct_counter(construct_counter&& other) noexcept :
        value(other.value) {
            other.value = -1;
            ++constructions;
        }
        ~construct_counter() { ++destructions; }

        static void reset() { constructions = destructions = 0; }
    };
    size_t construct_counter::constructions = 0;
    size_t construct_counter::destructions = 0;

    struct throw_on_copy {
        static size_t copy_count;
        static size_t throw_at;
        static size_t destructions;
        int value;

        throw_on_copy(int v = 0) :
        value(v) {}
        throw_on_copy(const throw_on_copy& other) :
        value(other.value) {
            if (++copy_count == throw_at) {
                throw exception("forced copy exception");
            }
        }
        throw_on_copy(throw_on_copy&& other) noexcept :
        value(other.value) {
            other.value = -1;
        }
        ~throw_on_copy() { ++destructions; }

        static void reset(size_t throw_at_val) {
            copy_count = 0;
            throw_at = throw_at_val;
            destructions = 0;
        }
    };
    size_t throw_on_copy::copy_count = 0;
    size_t throw_on_copy::throw_at = 0;
    size_t throw_on_copy::destructions = 0;

    class UninitializedMemoryTest : public ::testing::Test {
    protected:
        template <typename T>
        T* allocate(size_t n) {
            return static_cast<T*>(::malloc(n * sizeof(T)));
        }

        template <typename T>
        void deallocate(T* p) {
            ::free(p);
        }
    };
} // namespace


TEST_F(UninitializedMemoryTest, UninitializedCopyTrivial) {
    int src[] = {1, 2, 3, 4, 5};
    int* dest = allocate<int>(5);
    auto result = uninitialized_copy(begin(src), end(src), dest);
    EXPECT_EQ(result, dest + 5);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(dest[i], src[i]);
    }
    for (int i = 0; i < 5; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedCopyNonTrivial) {
    construct_counter::reset();
    construct_counter src[] = {10, 20, 30};
    construct_counter* dest = allocate<construct_counter>(3);
    auto result = uninitialized_copy(begin(src), end(src), dest);
    EXPECT_EQ(result, dest + 3);
    EXPECT_EQ(construct_counter::constructions, 6u);
    EXPECT_EQ(construct_counter::destructions, 0u);
    EXPECT_EQ(dest[0].value, 10);
    EXPECT_EQ(dest[1].value, 20);
    EXPECT_EQ(dest[2].value, 30);
    for (int i = 0; i < 3; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
    EXPECT_EQ(construct_counter::destructions, 3u);
}

TEST_F(UninitializedMemoryTest, UninitializedCopyForwardIterator) {
    list<int> src = {4, 5, 6};
    int* dest = allocate<int>(3);
    auto result = uninitialized_copy(src.begin(), src.end(), dest);
    EXPECT_EQ(result, dest + 3);
    EXPECT_EQ(dest[0], 4);
    EXPECT_EQ(dest[1], 5);
    EXPECT_EQ(dest[2], 6);
    for (int i = 0; i < 3; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedCopyExceptionSafety) {
    throw_on_copy::reset(3);
    throw_on_copy src[] = {1, 2, 3, 4, 5};
    throw_on_copy* dest = allocate<throw_on_copy>(5);
    EXPECT_THROW(uninitialized_copy(begin(src), end(src), dest), exception);
    EXPECT_EQ(throw_on_copy::destructions, 2u);
    for (int i = 0; i < 5; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedCopyNTrivial) {
    int src[] = {7, 8, 9, 10, 11};
    int* dest = allocate<int>(4);
    auto result = uninitialized_copy_n(begin(src), 4, dest);
    EXPECT_EQ(result, dest + 4);
    EXPECT_EQ(dest[0], 7);
    EXPECT_EQ(dest[1], 8);
    EXPECT_EQ(dest[2], 9);
    EXPECT_EQ(dest[3], 10);
    for (int i = 0; i < 4; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedCopyNZeroCount) {
    int src[] = {1, 2};
    int* dest = allocate<int>(1);
    auto result = uninitialized_copy_n(begin(src), 0, dest);
    EXPECT_EQ(result, dest);
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedCopyNNonTrivial) {
    construct_counter::reset();
    construct_counter src[] = {100, 200, 300};
    construct_counter* dest = allocate<construct_counter>(2);
    auto result = uninitialized_copy_n(begin(src), 2, dest);
    EXPECT_EQ(result, dest + 2);
    EXPECT_EQ(construct_counter::constructions, 5u);
    EXPECT_EQ(dest[0].value, 100);
    EXPECT_EQ(dest[1].value, 200);
    for (int i = 0; i < 2; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedCopyNExceptionSafety) {
    throw_on_copy::reset(2);
    throw_on_copy src[] = {1, 2, 3};
    throw_on_copy* dest = allocate<throw_on_copy>(3);
    EXPECT_THROW(uninitialized_copy_n(begin(src), 3, dest), exception);
    EXPECT_EQ(throw_on_copy::destructions, 1u);
    for (int i = 0; i < 3; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillTrivial) {
    int* dest = allocate<int>(4);
    uninitialized_fill(dest, dest + 4, 42);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(dest[i], 42);
    }
    for (int i = 0; i < 4; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillEmptyRange) {
    int* dest = allocate<int>(1);
    uninitialized_fill(dest, dest, 99);
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillNonTrivial) {
    construct_counter::reset();
    construct_counter* dest = allocate<construct_counter>(3);
    construct_counter val(55);
    auto new_val_constructions = construct_counter::constructions;
    uninitialized_fill(dest, dest + 3, val);
    EXPECT_EQ(construct_counter::constructions, new_val_constructions + 3);
    EXPECT_EQ(construct_counter::destructions, 0u);
    EXPECT_EQ(dest[0].value, 55);
    EXPECT_EQ(dest[1].value, 55);
    EXPECT_EQ(dest[2].value, 55);
    for (int i = 0; i < 3; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillExceptionSafety) {
    throw_on_copy::reset(2);
    throw_on_copy* dest = allocate<throw_on_copy>(3);
    throw_on_copy val(99);
    EXPECT_THROW(uninitialized_fill(dest, dest + 3, val), exception);
    EXPECT_EQ(throw_on_copy::destructions, 1u);
    for (int i = 0; i < 3; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillNTrivial) {
    int* dest = allocate<int>(5);
    auto result = uninitialized_fill_n(dest, 5, 13);
    EXPECT_EQ(result, dest + 5);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(dest[i], 13);
    }
    for (int i = 0; i < 5; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillNZero) {
    int* dest = allocate<int>(1);
    auto result = uninitialized_fill_n(dest, 0, 7);
    EXPECT_EQ(result, dest);
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillNNonTrivial) {
    construct_counter::reset();
    construct_counter* dest = allocate<construct_counter>(2);
    construct_counter val(77);
    auto init_constructions = construct_counter::constructions;
    auto result = uninitialized_fill_n(dest, 2, val);
    EXPECT_EQ(result, dest + 2);
    EXPECT_EQ(construct_counter::constructions, init_constructions + 2);
    EXPECT_EQ(dest[0].value, 77);
    EXPECT_EQ(dest[1].value, 77);
    for (int i = 0; i < 2; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedFillNExceptionSafety) {
    throw_on_copy::reset(3);
    throw_on_copy* dest = allocate<throw_on_copy>(4);
    throw_on_copy val(44);
    EXPECT_THROW(uninitialized_fill_n(dest, 4, val), exception);
    EXPECT_EQ(throw_on_copy::destructions, 2u);
    for (int i = 0; i < 4; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedMoveTrivial) {
    int src[] = {1, 2, 3, 4};
    int* dest = allocate<int>(4);
    auto result = uninitialized_move(begin(src), end(src), dest);
    EXPECT_EQ(result, dest + 4);
    EXPECT_EQ(dest[0], 1);
    EXPECT_EQ(dest[1], 2);
    EXPECT_EQ(dest[2], 3);
    EXPECT_EQ(dest[3], 4);
    for (int i = 0; i < 4; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedMoveNonTrivial) {
    construct_counter::reset();
    construct_counter src[] = {10, 20, 30};
    construct_counter* dest = allocate<construct_counter>(3);
    auto result = uninitialized_move(begin(src), end(src), dest);
    EXPECT_EQ(result, dest + 3);
    EXPECT_EQ(construct_counter::constructions, 6u);
    EXPECT_EQ(dest[0].value, 10);
    EXPECT_EQ(dest[1].value, 20);
    EXPECT_EQ(dest[2].value, 30);
    EXPECT_EQ(src[0].value, -1);
    EXPECT_EQ(src[1].value, -1);
    EXPECT_EQ(src[2].value, -1);
    for (int i = 0; i < 3; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedMoveEmptyRange) {
    int src[] = {1};
    int* dest = allocate<int>(1);
    auto result = uninitialized_move(src, src, dest);
    EXPECT_EQ(result, dest);
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedMoveNTrivial) {
    int src[] = {5, 6, 7, 8, 9};
    int* dest = allocate<int>(3);
    auto result = uninitialized_move_n(src, 3, dest);
    EXPECT_EQ(result, dest + 3);
    EXPECT_EQ(dest[0], 5);
    EXPECT_EQ(dest[1], 6);
    EXPECT_EQ(dest[2], 7);
    for (int i = 0; i < 3; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedMoveNNonTrivial) {
    construct_counter::reset();
    construct_counter src[] = {100, 200, 300};
    construct_counter* dest = allocate<construct_counter>(2);
    auto result = uninitialized_move_n(src, 2, dest);
    EXPECT_EQ(result, dest + 2);
    EXPECT_EQ(construct_counter::constructions, 5u);
    EXPECT_EQ(dest[0].value, 100);
    EXPECT_EQ(dest[1].value, 200);
    EXPECT_EQ(src[0].value, -1);
    EXPECT_EQ(src[1].value, -1);
    EXPECT_EQ(src[2].value, 300);
    for (int i = 0; i < 2; ++i) {
        destroy(dest + i);
    }
    deallocate(dest);
}

TEST_F(UninitializedMemoryTest, UninitializedMoveNZeroCount) {
    int src[] = {1};
    int* dest = allocate<int>(1);
    auto result = uninitialized_move_n(src, 0, dest);
    EXPECT_EQ(result, dest);
    deallocate(dest);
}
