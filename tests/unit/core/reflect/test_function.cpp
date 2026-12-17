#include <NeForce/core/reflect/function.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

namespace {
    struct reflector_target {
        int value_ = 0;
        void set_value(int v) { value_ = v; }
        int get_value() const { return value_; }
        int add(int amount) { return value_ += amount; }
    };
    int reflect_free_double(int value) { return value * 2; }
    int reflect_free_calls = 0;
    void reflect_free_set(int* target, int value) {
        *target = value;
        ++reflect_free_calls;
    }
} // namespace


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

TEST(MetaFunctionTest, MemberAndStaticInvokersHandleAllQualifiers) {
    reflector_target target;
    meta_function void_member("set", inner::make_member_invoker(&reflector_target::set_value));
    meta_function int_member("add", inner::make_member_invoker(&reflector_target::add));
    meta_function const_member("get", inner::make_const_member_invoker(&reflector_target::get_value));
    meta_function free_int("double", inner::make_static_invoker(&reflect_free_double));
    meta_function free_void("set_free", inner::make_static_invoker(&reflect_free_set));

    vector<meta_any> args;
    args.emplace_back(41);
    EXPECT_FALSE(void_member.invoke(&target, args).has_value());
    EXPECT_EQ(target.value_, 41);
    auto added = int_member.invoke(&target, args);
    ASSERT_NE(added.cast<int>(), nullptr);
    EXPECT_EQ(*added.cast<int>(), 82);
    auto got = const_member.invoke(&target);
    ASSERT_NE(got.cast<int>(), nullptr);
    EXPECT_EQ(*got.cast<int>(), 82);

    vector<meta_any> free_args;
    free_args.emplace_back(21);
    auto doubled = free_int.invoke(nullptr, free_args);
    ASSERT_NE(doubled.cast<int>(), nullptr);
    EXPECT_EQ(*doubled.cast<int>(), 42);

    int out = 0;
    int* out_ptr = &out;
    vector<meta_any> void_args;
    void_args.emplace_back(out_ptr);
    void_args.emplace_back(17);
    EXPECT_FALSE(free_void.invoke(nullptr, void_args).has_value());
    EXPECT_EQ(out, 17);
    EXPECT_EQ(reflect_free_calls, 1);

    EXPECT_FALSE(void_member.invoke(&target, void_args).has_value());
    EXPECT_FALSE(int_member.invoke(&target, void_args).has_value());
    EXPECT_FALSE(const_member.invoke(&target, free_args).has_value());
    EXPECT_FALSE(free_int.invoke(nullptr, void_args).has_value());
    EXPECT_FALSE(free_void.invoke(nullptr, args).has_value());
    EXPECT_FALSE(void_member.invoke(&target).has_value());
}
