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

    struct reinit_arguments {
        int* alive;
        int value;
    };

    struct reinit_value {
        int* alive;
        int value;

        explicit reinit_value(const reinit_arguments& args) noexcept :
        alive(args.alive),
        value(args.value) {
            ++*alive;
        }
        ~reinit_value() { --*alive; }
    };

    struct throwing_argument {
        int* alive;
        int value;

        throwing_argument(int* counter, int initial) noexcept :
        alive(counter),
        value(initial) {
            ++*alive;
        }
        throwing_argument(const throwing_argument& other) :
        alive(other.alive),
        value(other.value) {
            if (value < 0) {
                throw value;
            }
            ++*alive;
        }
        ~throwing_argument() { --*alive; }
    };

    struct throwing_target {
        int value;

        explicit throwing_target(throwing_argument arg) :
        value(arg.value) {
            if (value > 100) {
                throw value;
            }
        }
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

TEST(CoreConstructTest, ReinitializeDestroysOldAndConstructsNewInPlace) {
    using alloc = standard_allocator<reinit_value>;
    int old_alive = 0;
    int new_alive = 0;
    auto* old_storage = alloc::allocate();
    auto* new_storage = alloc::allocate();
    auto* old_value = construct(old_storage, reinit_arguments{&old_alive, 17});
    EXPECT_EQ(old_alive, 1);
    reinit_arguments args{&new_alive, 29};
    reinitialize(new_storage, old_value, args);
    EXPECT_EQ(old_alive, 0);
    EXPECT_EQ(new_alive, 1);
    EXPECT_EQ(new_storage->value, 29);
    EXPECT_EQ(new_storage->alive, &new_alive);
    destroy(new_storage);
    EXPECT_EQ(new_alive, 0);
    alloc::deallocate(old_storage);
    alloc::deallocate(new_storage);
}

TEST(CoreConstructTest, PropagatesArgumentCopyAndConstructorExceptions) {
    using alloc = standard_allocator<throwing_target>;
    auto* storage = alloc::allocate();
    int alive = 0;

    throwing_argument good(&alive, 5);
    throwing_target* value = construct(storage, good);
    EXPECT_EQ(value->value, 5);
    EXPECT_EQ(alive, 1);
    destroy(value);
    EXPECT_EQ(alive, 1);

    throwing_argument bad_argument(&alive, -1);
    EXPECT_THROW(construct(storage, bad_argument), int);
    EXPECT_EQ(alive, 2);

    throwing_argument bad_target(&alive, 200);
    EXPECT_THROW(construct(storage, bad_target), int);
    EXPECT_EQ(alive, 3);

    alloc::deallocate(storage);
}
