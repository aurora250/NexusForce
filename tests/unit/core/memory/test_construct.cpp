#include <NeForce/core/memory/construct.hpp>
#include <NeForce/core/memory/standard_allocator.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct observed_value {
        int& alive_;
        int value_;

        observed_value(int& alive, int value) :
        alive_(alive),
        value_(value) {
            if (value < 0) {
                throw value;
            }
            ++alive_;
        }
        ~observed_value() { --alive_; }
    };
} // namespace


TEST(CoreConstructTest, ConstructsAtExactAddressAndDestroysHalfOpenRange) {
    using alloc = standard_allocator<observed_value>;
    auto* storage = alloc::allocate(3);
    int alive = 0;
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(construct(storage + i, alive, i), storage + i);
    }
    EXPECT_EQ(alive, 3);
    destroy(storage + 1, storage + 1);
    EXPECT_EQ(alive, 3);
    destroy(storage + 1, storage + 3);
    EXPECT_EQ(alive, 1);
    EXPECT_EQ(storage[0].value_, 0);
    destroy(storage);
    EXPECT_EQ(alive, 0);
    alloc::deallocate(storage, 3);
}

TEST(CoreConstructTest, FailedInitializationLeavesStorageReusable) {
    using alloc = standard_allocator<observed_value>;
    auto* storage = alloc::allocate();
    int alive = 0;
    EXPECT_THROW(construct(storage, alive, -1), int);
    EXPECT_EQ(alive, 0);
    auto* value = construct(storage, alive, 23);
    EXPECT_EQ(value->value_, 23);
    destroy(value);
    EXPECT_EQ(alive, 0);
    alloc::deallocate(storage);
}

TEST(CoreConstructTest, TemporaryGuardRestoresDestroyedValueAndReleases) {
    struct tracked {
        int value;
        int* alive;
        tracked(int v, int* counter) :
        value(v),
        alive(counter) {
            ++*alive;
        }
        tracked(tracked&& other) noexcept :
        value(other.value),
        alive(other.alive) {
            other.value = 0;
            ++*alive;
        }
        tracked& operator=(tracked&& other) noexcept {
            value = other.value;
            alive = other.alive;
            other.value = 0;
            return *this;
        }
        ~tracked() { --*alive; }
    };
    int alive = 0;
    {
        tracked value(41, &alive);
        ASSERT_EQ(alive, 1);
        {
            temporary_guard<tracked> guard(value);
            EXPECT_EQ(alive, 1);
        }
        EXPECT_EQ(alive, 1);
        EXPECT_EQ(value.value, 41);
    }
    EXPECT_EQ(alive, 0);

    int released_alive = 0;
    {
        alignas(tracked) byte_t storage[sizeof(tracked)];
        tracked* releasable = construct(reinterpret_cast<tracked*>(storage), 7, &released_alive);
        EXPECT_EQ(released_alive, 1);
        {
            temporary_guard<tracked> guard(*releasable);
            tracked restored = guard.release();
            EXPECT_EQ(restored.value, 7);
            EXPECT_EQ(released_alive, 2);
        }
        EXPECT_EQ(released_alive, 0);
    }
    EXPECT_EQ(released_alive, 0);
}
