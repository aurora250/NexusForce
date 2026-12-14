#include <NeForce/core/async/execution/work_guard.hpp>
#include <NeForce/core/typeinfo/type_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    void count_release(void* counter) noexcept { ++*static_cast<int*>(counter); }
} // namespace


TEST(CoreWorkHandleTest, EmptyAndRepeatedResetAreNoOps) {
    work_handle empty;
    EXPECT_FALSE(empty);
    empty.reset();
    int released = 0;
    {
        work_handle held(&released, count_release);
        ASSERT_TRUE(held);
        held.reset();
        held.reset();
        EXPECT_FALSE(held);
        EXPECT_EQ(released, 1);
    }
    EXPECT_EQ(released, 1);
}

TEST(CoreWorkHandleTest, MoveAssignmentReleasesOldWorkAndTransfersNewWork) {
    int first = 0;
    int second = 0;
    {
        work_handle destination(&first, count_release);
        work_handle source(&second, count_release);
        destination = neforce::move(source);
        EXPECT_FALSE(source);
        EXPECT_TRUE(destination);
        EXPECT_EQ(first, 1);
        EXPECT_EQ(second, 0);
        work_handle final_owner(neforce::move(destination));
        EXPECT_FALSE(destination);
        EXPECT_TRUE(final_owner);
    }
    EXPECT_EQ(first, 1);
    EXPECT_EQ(second, 1);
}
