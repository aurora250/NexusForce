#include <NeForce/core/container/buffer_chain.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class BufferChainTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(BufferChainTest, AppendAndTotalSize) {
    buffer_chain chain;
    chain.append("Hello", 5);
    EXPECT_EQ(chain.total_size(), 5u);
    chain.append(" World", 6);
    EXPECT_EQ(chain.total_size(), 11u);
}

TEST_F(BufferChainTest, AppendStringView) {
    buffer_chain chain;
    chain.append(string_view("test data"));
    EXPECT_EQ(chain.total_size(), 9u);
}

TEST_F(BufferChainTest, FlattenCombinesAll) {
    buffer_chain chain;
    chain.append("ABC", 3);
    chain.append("DEF", 3);
    chain.append("GHI", 3);

    auto result = chain.flatten();
    EXPECT_EQ(result, "ABCDEFGHI");
    EXPECT_EQ(result.size(), 9u);
}

TEST_F(BufferChainTest, EmptyChainFlatten) {
    buffer_chain chain;
    auto result = chain.flatten();
    EXPECT_TRUE(result.empty());
}

TEST_F(BufferChainTest, ChainAppend) {
    buffer_chain chain1;
    chain1.append("Part1", 5);

    buffer_chain chain2;
    chain2.append("Part2", 5);

    chain1.append(chain2);
    EXPECT_EQ(chain1.total_size(), 10u);
    EXPECT_EQ(chain2.total_size(), 5u);
}

TEST_F(BufferChainTest, ClearResetsChain) {
    buffer_chain chain;
    chain.append("Data", 4);
    chain.clear();
    EXPECT_EQ(chain.total_size(), 0u);
    EXPECT_TRUE(chain.flatten().empty());
}

TEST_F(BufferChainTest, IovecPreservesAddressesLengthsAndEmptySegments) {
    char first[] = {'a', '\0', 'c'};
    char second[] = {'d', 'e'};
    buffer_chain chain;
    chain.reserve(3);
    EXPECT_TRUE(chain.to_iovec().empty());
    chain.append(first, sizeof(first));
    chain.append(second, 0);
    chain.append(second, sizeof(second));
    ASSERT_EQ(chain.segment_count(), 3u);
    EXPECT_EQ(chain.total_size(), 5u);
    const auto entries = chain.to_iovec();
    ASSERT_EQ(entries.size(), 3u);
    EXPECT_EQ(entries[0].iov_base, static_cast<void*>(first));
    EXPECT_EQ(entries[0].iov_len, sizeof(first));
    EXPECT_EQ(entries[1].iov_base, static_cast<void*>(second));
    EXPECT_EQ(entries[1].iov_len, 0u);
    EXPECT_EQ(entries[2].iov_base, static_cast<void*>(second));
    EXPECT_EQ(entries[2].iov_len, sizeof(second));
    first[2] = 'z';
    const auto flattened = chain.flatten();
    ASSERT_EQ(flattened.size(), 5u);
    EXPECT_EQ(flattened[0], 'a');
    EXPECT_EQ(flattened[1], '\0');
    EXPECT_EQ(flattened[2], 'z');
    EXPECT_EQ(flattened[3], 'd');
    EXPECT_EQ(flattened[4], 'e');
}

TEST_F(BufferChainTest, AppendingChainsCopiesViewsAndSurvivesSourceClear) {
    char bytes[] = {'x', 'y'};
    buffer_chain first;
    buffer_chain second;
    second.append(bytes, sizeof(bytes));
    first.append(second);
    first.append(second);
    second.clear();
    EXPECT_EQ(first.segment_count(), 2u);
    EXPECT_EQ(first.flatten(), "xyxy");
    first.clear();
    first.clear();
    EXPECT_TRUE(first.empty());
    EXPECT_EQ(first.segment_count(), 0u);
    EXPECT_TRUE(first.to_iovec().empty());
    first.append(bytes + 1, 1);
    EXPECT_EQ(first.flatten(), "y");
}
