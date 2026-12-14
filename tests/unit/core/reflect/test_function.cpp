#include <NeForce/core/reflect/function.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

TEST(MetaFunctionTest, MissingInvokerAndRejectedInvocationReturnEmpty) {
    const meta_function empty("empty", {});
    EXPECT_EQ(empty.name(), "empty");
    EXPECT_FALSE(empty.invoke(nullptr).has_value());
    const meta_function failing(
            "failure", [](void*, const vector<meta_any>&) -> meta_any { throw value_exception("invalid argument"); });
    EXPECT_FALSE(failing.invoke(nullptr).has_value());
}

TEST(MetaFunctionTest, InvokerReceivesOriginalObjectAndArgumentCount) {
    int target = 0;
    meta_function assign("assign", [](void* instance, const vector<meta_any>& arguments) {
        *static_cast<int*>(instance) = static_cast<int>(arguments.size());
        return meta_any(*static_cast<int*>(instance));
    });
    assign.set_arg_hints(1, 3);
    EXPECT_EQ(assign.min_args(), 1u);
    EXPECT_EQ(assign.max_args(), 3u);
    vector<meta_any> arguments;
    arguments.emplace_back(11);
    arguments.emplace_back(12);
    auto result = assign.invoke(&target, arguments);
    EXPECT_EQ(target, 2);
    ASSERT_NE(result.cast<int>(), nullptr);
    EXPECT_EQ(*result.cast<int>(), 2);
}
