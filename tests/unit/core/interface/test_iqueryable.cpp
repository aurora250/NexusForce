#include <NeForce/core/interface/iqueryable.hpp>
#include <NeForce/core/iterator/query.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(IQueryableTest, ConstInterfaceComposesAndLeavesSourceAvailable) {
    vector<int> values{5, 2, -1, 4, 0};
    const auto query = ranges::from(values);
    const iqueryable<decltype(ranges::from(values))>& interface = query;
    const auto selected = interface.filter([](int item) { return item % 2 == 0; }).take(2).to_vector();
    EXPECT_EQ(selected, (vector<int>{2, 4}));
    EXPECT_EQ(query.to_vector(), values);
    EXPECT_TRUE(interface.take(0).to_vector().empty());
}

TEST(IQueryableTest, RvalueInterfaceKeepsAnOwningSourceAliveAcrossAdaptation) {
    auto query = ranges::from(vector<int>{2, 7, 11});
    using interface_t = iqueryable<decltype(query)>;
    auto result = static_cast<interface_t&&>(query).drop(1).transform([](int item) { return item + 1; });
    EXPECT_EQ(result.to_vector(), (vector<int>{8, 12}));
}

TEST(IQueryableTest, CoversAllLazyOperatorsAndTerminalCollectors) {
    vector<int> values{3, -1, 2, 3, 0};
    const auto query = ranges::from(values);
    using interface_t = iqueryable<decltype(ranges::from(values))>;
    const interface_t& it = query;
    EXPECT_EQ(it.take_while([](int v) { return v > 0; }).to_vector(), (vector<int>{3}));
    EXPECT_EQ(it.drop_while([](int v) { return v > 0; }).to_vector(), (vector<int>{-1, 2, 3, 0}));
    EXPECT_EQ(it.reverse().to_vector(), (vector<int>{0, 3, 2, -1, 3}));
    vector<int> extra{9, 8};
    EXPECT_EQ(it.concat(extra).to_vector(), (vector<int>{3, -1, 2, 3, 0, 9, 8}));
    EXPECT_EQ(it.slice(1, 4).to_vector(), (vector<int>{-1, 2, 3}));
    EXPECT_EQ(it.filter([](int v) { return v >= 0; }).to_vector().size(), 4U);
    EXPECT_EQ(it.transform([](int v) { return v * 2; }).to_vector(), (vector<int>{6, -2, 4, 6, 0}));
    vector<vector<int>> many_backing{{3, 4}, {-1, 0}, {2, 3}, {3, 4}, {0, 1}};
    vector<int> many_values{0, 1, 2, 3, 4};
    const auto many_query = ranges::from(many_values);
    using many_interface = iqueryable<decltype(ranges::from(many_values))>;
    const many_interface& many_it = many_query;
    EXPECT_EQ(many_it.transform_many([&](int v) -> const vector<int>& { return many_backing[static_cast<size_t>(v)]; })
                      .to_vector()
                      .size(),
              10U);
    EXPECT_EQ(it.distinct().to_vector(), (vector<int>{3, -1, 2, 0}));
    EXPECT_EQ(it.distinct_by([](int v) { return v % 2; }).to_vector(), (vector<int>{3, -1, 2}));
    EXPECT_EQ(it.order_by([](int v) { return v; }).to_vector(), (vector<int>{-1, 0, 2, 3, 3}));
    EXPECT_EQ(it.order_by_descending([](int v) { return v; }).to_vector(), (vector<int>{3, 3, 2, 0, -1}));
    const auto ordered = it.order_by([](int v) { return v % 2; });
    EXPECT_EQ(ordered.then_by([](int v) { return v; }).to_vector(), (vector<int>{-1, 0, 2, 3, 3}));
    EXPECT_EQ(ordered.then_by_descending([](int v) { return v; }).to_vector(), (vector<int>{-1, 2, 0, 3, 3}));
    EXPECT_GE(it.group_by([](int v) { return v % 2; }).to_vector().size(), 1U);
    EXPECT_EQ(it.group_by().to_vector().size() >= 1U, true);
    EXPECT_EQ(it.chunk(2).to_vector().size(), 3U);
    EXPECT_EQ(it.sliding(2).to_vector().size(), 4U);
    vector<int> other{7, 8, 9, 10, 11};
    auto zipped = it.zip(other).to_vector();
    ASSERT_EQ(zipped.size(), 5U);
    EXPECT_EQ(zipped[0].first, 3);
    EXPECT_EQ(zipped[4].second, 11);
    auto enumerated = it.enumerate().to_vector();
    ASSERT_EQ(enumerated.size(), 5U);
    EXPECT_EQ(enumerated[2].first, 2U);
    EXPECT_EQ(enumerated[2].second, 2);
    auto scanned = it.scan(0, [](int acc, int v) { return acc + v; }).to_vector();
    ASSERT_EQ(scanned.size(), 6U);
    EXPECT_EQ(scanned[0], 0);
    EXPECT_EQ(scanned.back(), 7);
    auto mapped = it.to_map([](int v) { return v; }, [](int v) { return v * 3; });
    EXPECT_EQ(mapped.size(), 4U);

    vector<pair<int, int>> pairs{{1, 10}, {2, 20}};
    const auto pair_query = ranges::from(pairs);
    const iqueryable<decltype(ranges::from(pairs))>& pair_it = pair_query;
    EXPECT_EQ(pair_it.keys().to_vector(), (vector<int>{1, 2}));
    EXPECT_EQ(pair_it.values().to_vector(), (vector<int>{10, 20}));

    auto rvalue_query = ranges::from(vector<int>{1, 2, 3});
    using rvalue_interface = iqueryable<decltype(rvalue_query)>;
    EXPECT_EQ(static_cast<rvalue_interface&&>(rvalue_query).reverse().to_vector(), (vector<int>{3, 2, 1}));
    auto r2 = ranges::from(vector<int>{4, 5});
    using r2_t = iqueryable<decltype(r2)>;
    EXPECT_EQ(static_cast<r2_t&&>(r2).take(1).to_vector(), (vector<int>{4}));
    auto r3 = ranges::from(vector<int>{6, 7});
    using r3_t = iqueryable<decltype(r3)>;
    EXPECT_EQ(static_cast<r3_t&&>(r3).slice(0, 1).to_vector(), (vector<int>{6}));
    auto r4 = ranges::from(vector<int>{8, 9});
    using r4_t = iqueryable<decltype(r4)>;
    EXPECT_EQ(static_cast<r4_t&&>(r4).zip(other).to_vector().size(), 2U);
}

#endif
