#include <NeForce/core/memory/new.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreMemoryNewTest, RestartsObjectLifetimeAtTheSameAddress) {
    struct record {
        const int number_;
    };

    alignas(record) unsigned char storage[sizeof(record)];
    auto* first = new (static_cast<void*>(storage)) record{4};
    EXPECT_EQ(launder(first), first);
    EXPECT_EQ(assume_lifetime<record>(storage)->number_, 4);
    first->~record();

    auto* next = new (static_cast<void*>(storage)) record{-8};
    auto* active = assume_lifetime<record>(storage);
    EXPECT_EQ(active, next);
    EXPECT_EQ(active->number_, -8);
    active->~record();
}

TEST(CoreMemoryNewTest, LaunderPreservesConstQualification) {
    const int number = 17;
    static_assert(is_same_v<decltype(launder(&number)), const int*>);
    EXPECT_EQ(launder(&number), &number);
}
