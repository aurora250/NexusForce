#include <NeForce/core/async/coroutine/generator.hpp>
#include <gtest/gtest.h>
using namespace neforce;
#ifdef NEFORCE_STANDARD_20

namespace {
    generator<int> iota_gen(int from, int to) {
        for (int i = from; i < to; ++i) {
            co_yield i;
        }
    }

    generator<int> empty_gen() { co_return; }
} // namespace


TEST(Generator, BasicIteration) {
    auto gen = iota_gen(0, 5);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2, 3, 4}));
}

TEST(Generator, Empty) {
    auto gen = empty_gen();
    int count = 0;
    for (auto v: gen) {
        (void) v;
        ++count;
    }
    EXPECT_EQ(count, 0);
}

TEST(Generator, MoveSemantics) {
    auto gen1 = iota_gen(0, 3);
    auto gen2 = move(gen1);
    vector<int> values;
    for (auto v: gen2) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2}));
}

TEST(Generator, Map) {
    auto gen = iota_gen(1, 4).map([](int x) { return x * 10; });
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{10, 20, 30}));
}

TEST(Generator, Filter) {
    auto gen = iota_gen(0, 10).filter([](int x) { return x % 2 == 0; });
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 2, 4, 6, 8}));
}

TEST(Generator, Take) {
    auto gen = iota_gen(0, 100).take(3);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2}));
}

TEST(Generator, Skip) {
    auto gen = iota_gen(0, 10).skip(7);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{7, 8, 9}));
}

TEST(Generator, Chain) {
    auto gen = iota_gen(0, 3).chain(iota_gen(5, 7));
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 1, 2, 5, 6}));
}

TEST(Generator, Fold) {
    auto gen = iota_gen(1, 5);
    int result = gen.fold(0, [](int acc, int v) { return acc + v; });
    EXPECT_EQ(result, 10);
}

TEST(Generator, ForEach) {
    auto gen = iota_gen(0, 3);
    int sum = 0;
    gen.for_each([&sum](int v) { sum += v; });
    EXPECT_EQ(sum, 3);
}

TEST(Generator, NestedPipeline) {
    auto gen = iota_gen(0, 20).filter([](int x) { return x % 2 == 0; }).map([](int x) { return x * 2; }).take(3);
    vector<int> values;
    for (auto v: gen) {
        values.push_back(v);
    }
    EXPECT_EQ(values, (vector<int>{0, 4, 8}));
}

#endif
