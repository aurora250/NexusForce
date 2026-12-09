#include <NeForce/core/functional/shared_function.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    int plus_one(int x) { return x + 1; }
    int twice(int x) { return x * 2; }
} // namespace


TEST(SharedFunctionTest, IsFunctionAlias) {
    static_assert(is_same_v<shared_function<int(int)>, function<int(int)>>, "shared_function must alias function");
    static_assert(is_copy_constructible_v<shared_function<int(int)>>, "shared_function must be copyable");
}

TEST(SharedFunctionTest, CopiesShareCallableState) {
    shared_function<int(int)> f = &plus_one;
    shared_function<int(int)> copy = f;
    EXPECT_EQ(f(1), 2);
    EXPECT_EQ(copy(2), 3);

    copy = &twice;
    EXPECT_EQ(f(1), 2);
    EXPECT_EQ(copy(1), 2);
}
