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

#endif
