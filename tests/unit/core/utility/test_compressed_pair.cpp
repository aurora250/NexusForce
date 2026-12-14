#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/utility/compressed_pair.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct empty_base {};
} // namespace


TEST(CoreCompressedPairTest, EmptyBaseConstructsAndSwapsValues) {
    using pair_type = compressed_pair<empty_base, int>;
    static_assert(is_base_of_v<empty_base, pair_type>);
    pair_type first;
    pair_type second(default_construct_tag{}, -5);
    EXPECT_EQ(first.value, 0);
    EXPECT_EQ(&first.get_base(), static_cast<empty_base*>(&first));
    EXPECT_TRUE(second.less_than(first));
    first.swap(second);
    EXPECT_EQ(first.value, -5);
    EXPECT_EQ(second.value, 0);
    const pair_type copied(first);
    EXPECT_TRUE(copied.equal_to(first));
    EXPECT_EQ(copied.to_hash(), first.to_hash());
}

TEST(CoreCompressedPairTest, StatefulBaseParticipatesInSwapAndOrdering) {
    using pair_type = compressed_pair<int, int>;
    pair_type first(exact_arg_construct_tag{}, 1, 90);
    pair_type second(exact_arg_construct_tag{}, 2, 0);
    EXPECT_TRUE(first.less_than(second));
    first.swap(second);
    EXPECT_EQ(first.get_base(), 2);
    EXPECT_EQ(second.get_base(), 1);
    EXPECT_EQ(first.value, 0);
    EXPECT_EQ(second.value, 90);
    EXPECT_FALSE(first.equal_to(second));
    first = second;
    EXPECT_TRUE(first.equal_to(second));
}

TEST(CoreCompressedPairTest, MoveTransfersUniquePayload) {
    using pair_type = compressed_pair<empty_base, unique_ptr<int>>;
    pair_type source(default_construct_tag{}, make_unique<int>(-7));
    pair_type destination(move(source));
    EXPECT_FALSE(source.value);
    ASSERT_TRUE(destination.value);
    EXPECT_EQ(*destination.value, -7);
}
