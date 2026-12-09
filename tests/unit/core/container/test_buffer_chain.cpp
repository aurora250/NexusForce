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
