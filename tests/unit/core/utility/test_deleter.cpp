#include <NeForce/core/utility/deleter.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct tracked {
        static int destructions_;
        ~tracked() { ++destructions_; }
    };

    int tracked::destructions_ = 0;
} // namespace


TEST(DefaultDeleterTest, ScalarDeleteDestroysExactlyOnceAndAcceptsNull) {
    tracked::destructions_ = 0;
    default_deleter<tracked> destroy;
    destroy(nullptr);
    EXPECT_EQ(tracked::destructions_, 0);
    destroy(new tracked);
    EXPECT_EQ(tracked::destructions_, 1);
}

TEST(DefaultDeleterTest, ArrayDeleteDestroysEveryElement) {
    tracked::destructions_ = 0;
    default_deleter<tracked[]>{}(new tracked[4]);
    EXPECT_EQ(tracked::destructions_, 4);
    default_deleter<tracked[]>{}(new tracked[0]);
    EXPECT_EQ(tracked::destructions_, 4);
}

TEST(DefaultDeleterTest, ArrayDeleteAcceptsNull) {
    default_deleter<tracked[]>{}(static_cast<tracked*>(nullptr));
}
