#include <NeForce/core/utility/packages.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(OptionalTest, DefaultConstruct) {
    optional<int> op;
    EXPECT_FALSE(op.has_value());
    EXPECT_FALSE(op);
    EXPECT_TRUE(op == none);
    EXPECT_TRUE(none == op);
}

TEST(OptionalTest, ValueConstruct) {
    optional<int> op(42);
    EXPECT_TRUE(op.has_value());
    EXPECT_TRUE(op);
    EXPECT_EQ(op.value(), 42);
    EXPECT_EQ(*op, 42);
}

TEST(OptionalTest, CopyConstruct) {
    optional<string> op1("hello");
    optional<string> op2(op1);
    EXPECT_EQ(op2.value(), "hello");
}

TEST(OptionalTest, MoveConstruct) {
    optional<string> op1("world");
    optional<string> op2(move(op1));
    EXPECT_EQ(op2.value(), "world");
    EXPECT_FALSE(op1.has_value());
}

TEST(OptionalTest, CopyAssignment) {
    optional<int> op1(10);
    optional<int> op2;
    op2 = op1;
    EXPECT_EQ(op2.value(), 10);
    op2 = op2;
    EXPECT_EQ(op2.value(), 10);
}

TEST(OptionalTest, MoveAssignment) {
    optional<int> op1(20);
    optional<int> op2;
    op2 = move(op1);
    EXPECT_EQ(op2.value(), 20);
    EXPECT_FALSE(op1.has_value());
    op2 = move(op2);
    EXPECT_EQ(op2.value(), 20);
}

TEST(OptionalTest, ValueAssignment) {
    optional<int> op;
    op = 5;
    EXPECT_EQ(op.value(), 5);
    op = 10;
    EXPECT_EQ(op.value(), 10);
    op = none;
    EXPECT_FALSE(op.has_value());
}

TEST(OptionalTest, ConvertibleValueConstruct) {
    optional<string> op("literal");
    EXPECT_EQ(op.value(), "literal");
}

TEST(OptionalTest, ExplicitConvertibleConstruct) {
    optional<double> op(3);
    EXPECT_DOUBLE_EQ(op.value(), 3.0);
}

TEST(OptionalTest, OptionalFromOptional) {
    optional<int> op1(1);
    optional<double> op2(op1);
    EXPECT_DOUBLE_EQ(op2.value(), 1.0);
    optional<int> empty;
    optional<double> op3(empty);
    EXPECT_FALSE(op3.has_value());
}

TEST(OptionalTest, OptionalAssignFromOptional) {
    optional<int> op1(1);
    optional<double> op2;
    op2 = op1;
    EXPECT_DOUBLE_EQ(op2.value(), 1.0);
    op2 = optional<int>();
    EXPECT_FALSE(op2.has_value());
}

TEST(OptionalTest, InPlaceConstruct) {
    optional<vector<int>> op(inplace_construct_tag{}, 3, 2);
    EXPECT_EQ(op.value(), (vector<int>{2, 2, 2}));
}

TEST(OptionalTest, InPlaceConstructInitList) {
    optional<vector<int>> op(inplace_construct_tag{}, std::initializer_list<int>{1, 2, 3});
    EXPECT_EQ(op.value(), (vector<int>{1, 2, 3}));
}

TEST(OptionalTest, Emplace) {
    optional<string> op;
    op.emplace("hello");
    EXPECT_EQ(op.value(), "hello");
    op.emplace(5, 'a');
    EXPECT_EQ(op.value(), "aaaaa");
}

TEST(OptionalTest, Reset) {
    optional<int> op(42);
    EXPECT_TRUE(op.has_value());
    op.reset();
    EXPECT_FALSE(op.has_value());
    op.reset();
    EXPECT_FALSE(op.has_value());
}

TEST(OptionalTest, ValueLvalue) {
    optional<int> op(10);
    EXPECT_EQ(op.value(), 10);
    op.value() = 20;
    EXPECT_EQ(op.value(), 20);
}

TEST(OptionalTest, ValueConstLvalue) {
    const optional<int> op(30);
    EXPECT_EQ(op.value(), 30);
}

TEST(OptionalTest, ValueRvalue) {
    optional<string> op("rvalue");
    string s = move(op).value();
    EXPECT_EQ(s, "rvalue");
}

TEST(OptionalTest, ValueOnEmpty) {
    optional<int> op;
    EXPECT_THROW(op.value(), optional_exception);
    const optional<int> cop;
    EXPECT_THROW(cop.value(), optional_exception);
    EXPECT_THROW(move(op).value(), optional_exception);
}

TEST(OptionalTest, ValueOrLvalue) {
    optional<int> op;
    EXPECT_EQ(op.value_or(100), 100);
    op = 42;
    EXPECT_EQ(op.value_or(100), 42);
}

TEST(OptionalTest, ValueOrRvalue) {
    optional<string> op;
    string def = "default";
    EXPECT_EQ(move(op).value_or(def), def);
    op = "value";
    string s = move(op).value_or(def);
    EXPECT_EQ(s, "value");
}

TEST(OptionalTest, OperatorArrow) {
    optional<string> op("arrow");
    EXPECT_EQ(op->size(), 5u);
    op->clear();
    EXPECT_EQ(op->size(), 0u);
}

TEST(OptionalTest, OperatorDeref) {
    optional<int> op(7);
    EXPECT_EQ(*op, 7);
    *op = 8;
    EXPECT_EQ(*op, 8);
    const optional<int> cop(9);
    EXPECT_EQ(*cop, 9);
    optional<string> movable("move");
    string moved = *move(movable);
    EXPECT_EQ(moved, "move");
}

TEST(OptionalTest, OrElseLvalue) {
    optional<int> op;
    auto res = op.or_else([] { return optional<int>(10); });
    EXPECT_EQ(res.value(), 10);
    op = 5;
    auto res2 = op.or_else([] { return optional<int>(0); });
    EXPECT_EQ(res2.value(), 5);
}

TEST(OptionalTest, OrElseRvalue) {
    optional<string> op;
    auto res = move(op).or_else([] { return optional<string>("fallback"); });
    EXPECT_EQ(res.value(), "fallback");
    op = "keep";
    auto res2 = move(op).or_else([] { return optional<string>("ignored"); });
    EXPECT_EQ(res2.value(), "keep");
}

TEST(OptionalTest, AndThenLvalue) {
    optional<int> op(2);
    auto res = op.and_then([](int& x) { return to_string(x * 2); });
    EXPECT_EQ(res, "4");
    optional<int> empty;
    auto res2 = empty.and_then([](int&) { return string("nope"); });
    EXPECT_EQ(res2, string{});
}

TEST(OptionalTest, AndThenConstLvalue) {
    const optional<int> op(3);
    auto res = op.and_then([](const int& x) { return x * 3; });
    EXPECT_EQ(res, 9);
}

TEST(OptionalTest, AndThenRvalue) {
    optional<string> op("hello");
    auto res = move(op).and_then([](string&& s) { return s + " world"; });
    EXPECT_EQ(res, "hello world");
}

TEST(OptionalTest, TransformLvalue) {
    optional<int> op(2);
    auto res = op.transform([](int& x) { return x * 10; });
    ASSERT_TRUE(res.has_value());
    EXPECT_EQ(res.value(), 20);
}

TEST(OptionalTest, TransformConstLvalue) {
    const optional<int> op(5);
    auto res = op.transform([](const int& x) { return static_cast<double>(x) / 2.0; });
    ASSERT_TRUE(res.has_value());
    EXPECT_DOUBLE_EQ(res.value(), 2.5);
}

TEST(OptionalTest, TransformRvalue) {
    optional<string> op("test");
    auto res = move(op).transform([](string&& s) { return s.size(); });
    ASSERT_TRUE(res.has_value());
    EXPECT_EQ(res.value(), 4u);
}

TEST(OptionalTest, TransformEmpty) {
    optional<int> op;
    auto res = op.transform([](int&) { return 1; });
    EXPECT_FALSE(res.has_value());
}

TEST(OptionalTest, CompareEqual) {
    optional<int> a(1);
    optional<int> b(1);
    optional<int> c(2);
    optional<int> n;
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a != b);
    EXPECT_FALSE(a == c);
    EXPECT_TRUE(a != c);
    EXPECT_FALSE(a == n);
    EXPECT_TRUE(a != n);
    EXPECT_TRUE(n == n);
}

TEST(OptionalTest, CompareLess) {
    optional<int> a(1), b(2), n;
    EXPECT_TRUE(a < b);
    EXPECT_FALSE(a < n);
    EXPECT_FALSE(n < a);
    EXPECT_FALSE(n < n);
}

TEST(OptionalTest, CompareWithNone) {
    optional<int> a;
    optional<int> b(1);
    EXPECT_TRUE(a == none);
    EXPECT_TRUE(none == a);
    EXPECT_FALSE(a != none);
    EXPECT_FALSE(a > none);
    EXPECT_FALSE(a < none);
    EXPECT_TRUE(a <= none);
    EXPECT_TRUE(a >= none);
    EXPECT_TRUE(none <= a);
    EXPECT_TRUE(none >= a);
    EXPECT_FALSE(b == none);
    EXPECT_TRUE(b != none);
    EXPECT_TRUE(b > none);
    EXPECT_TRUE(none < b);
    EXPECT_TRUE(b >= none);
    EXPECT_TRUE(none < b);
}

TEST(OptionalTest, Hash) {
    optional<int> a(42), b(42), c(43), n;
    EXPECT_EQ(a.to_hash(), b.to_hash());
    EXPECT_NE(a.to_hash(), c.to_hash());
    EXPECT_NE(a.to_hash(), n.to_hash());
}

TEST(OptionalTest, Swap) {
    optional<int> a(1), b(2);
    a.swap(b);
    EXPECT_EQ(a.value(), 2);
    EXPECT_EQ(b.value(), 1);
    optional<int> c;
    a.swap(c);
    EXPECT_FALSE(a.has_value());
    EXPECT_EQ(c.value(), 2);
    a.swap(a);
    EXPECT_FALSE(a.has_value());
}

TEST(OptionalTest, MakeOptionalValue) {
    auto op = make_optional<int>(42);
    static_assert(is_same_v<decltype(op), optional<int>>);
    EXPECT_EQ(op.value(), 42);
}

TEST(OptionalTest, MakeOptionalInPlace) {
    auto op = make_optional<string>(3, 'x');
    static_assert(is_same_v<decltype(op), optional<string>>);
    EXPECT_EQ(op.value(), "xxx");
}

TEST(OptionalTest, MakeOptionalInitList) {
    auto op = make_optional<vector<int>>({1, 2, 3});
    EXPECT_EQ(op.value(), (vector<int>{1, 2, 3}));
}

TEST(OptionalTest, ExternalGet) {
    optional<int> op(5);
    EXPECT_EQ(get(op), 5);
    get(op) = 10;
    EXPECT_EQ(get(op), 10);
    const optional<int> cop(7);
    EXPECT_EQ(get(cop), 7);
    EXPECT_EQ(get(optional<int>(3)), 3);
}

TEST(OptionalRefTest, DefaultConstruct) {
    optional<int&> ref;
    EXPECT_FALSE(ref.has_value());
}

TEST(OptionalRefTest, BindLvalue) {
    int x = 5;
    optional<int&> ref(x);
    EXPECT_TRUE(ref.has_value());
    EXPECT_EQ(ref.value(), 5);
    ref.value() = 10;
    EXPECT_EQ(x, 10);
}

TEST(OptionalRefTest, CopyConstruct) {
    int x = 3;
    optional<int&> a(x);
    optional<int&> b(a);
    EXPECT_EQ(b.value(), 3);
}

TEST(OptionalRefTest, MoveConstruct) {
    int x = 4;
    optional<int&> a(x);
    optional<int&> b(move(a));
    EXPECT_EQ(b.value(), 4);
}

TEST(OptionalRefTest, AssignCopy) {
    int x = 1, y = 2;
    optional<int&> a(x), b(y);
    a = b;
    EXPECT_EQ(a.value(), 2);
    a.value() = 5;
    EXPECT_EQ(y, 5);
}

TEST(OptionalRefTest, AssignValue) {
    int x = 0, y = 1;
    optional<int&> ref(x);
    ref = y;
    EXPECT_EQ(ref.value(), 1);
    ref.value() = 99;
    EXPECT_EQ(y, 99);
    EXPECT_EQ(x, 0);
}

TEST(OptionalRefTest, AssignNone) {
    int x = 10;
    optional<int&> ref(x);
    ref = none;
    EXPECT_FALSE(ref.has_value());
}

TEST(OptionalRefTest, Emplace) {
    int x = 7, y = 8;
    optional<int&> ref(x);
    ref.emplace(y);
    EXPECT_EQ(ref.value(), 8);
    ref.value() = 42;
    EXPECT_EQ(y, 42);
}

TEST(OptionalRefTest, Reset) {
    int x = 1;
    optional<int&> ref(x);
    ref.reset();
    EXPECT_FALSE(ref.has_value());
}

TEST(OptionalRefTest, ValueAccess) {
    int x = 100;
    optional<int&> ref(x);
    EXPECT_EQ(ref.value(), 100);
    ref.value() = 200;
    EXPECT_EQ(x, 200);
    const optional<int&> cref(x);
    EXPECT_EQ(cref.value(), 200);
}

TEST(OptionalRefTest, ValueOr) {
    int x = 50;
    optional<int&> ref(x);
    EXPECT_EQ(ref.value_or(0), 50);
    optional<int&> empty;
    EXPECT_EQ(empty.value_or(0), 0);
}

TEST(OptionalRefTest, OperatorArrow) {
    struct A {
        int val;
    };
    A a{42};
    optional<A&> ref(a);
    EXPECT_EQ(ref->val, 42);
    ref->val = 99;
    EXPECT_EQ(a.val, 99);
}

TEST(OptionalRefTest, OperatorDeref) {
    int x = 11;
    optional<int&> ref(x);
    EXPECT_EQ(*ref, 11);
    *ref = 22;
    EXPECT_EQ(x, 22);
}

TEST(OptionalRefTest, Compare) {
    int a = 1, b = 2;
    optional<int&> r1(a), r2(b), n;
    EXPECT_FALSE(r1 == r2);
    EXPECT_TRUE(r1 != r2);
    EXPECT_FALSE(r1 == n);
    EXPECT_TRUE(r1 != n);
    EXPECT_TRUE(n == n);
    EXPECT_TRUE(r1 < r2);
    EXPECT_FALSE(r1 < n);
    EXPECT_FALSE(n < r1);
}

TEST(OptionalRefTest, CompareNone) {
    int x = 0;
    optional<int&> r(x);
    EXPECT_FALSE(r == none);
    EXPECT_TRUE(none != r);
    EXPECT_TRUE(r > none);
    EXPECT_TRUE(none < r);
    EXPECT_FALSE(r < none);
}

TEST(OptionalRefTest, Hash) {
    int x = 42;
    optional<int&> r1(x);
    optional<int&> r2(r1);
    EXPECT_EQ(r1.to_hash(), r2.to_hash());
    optional<int&> n;
    EXPECT_NE(r1.to_hash(), n.to_hash());
}

TEST(OptionalRefTest, Swap) {
    int x = 5, y = 10;
    optional<int&> a(x), b(y);
    a.swap(b);
    EXPECT_EQ(a.value(), 10);
    EXPECT_EQ(b.value(), 5);
    a.swap(a);
    EXPECT_EQ(a.value(), 10);
}

TEST(OptionalRefTest, MonadicOrElse) {
    int x = 1;
    optional<int&> r(x);
    auto res = r.or_else([&x] { return optional<int&>(static_cast<int&>(x)); });
    EXPECT_TRUE(res.has_value());
    optional<int&> empty;
    auto fallback = empty.or_else([&] { return optional<int&>(x); });
    EXPECT_TRUE(fallback.has_value());
    EXPECT_EQ(fallback.value(), 1);
}

TEST(OptionalRefTest, AndThen) {
    int x = 3;
    optional<int&> r(x);
    auto res = r.and_then([](int& v) -> string { return to_string(v); });
    EXPECT_EQ(res, "3");
    optional<int&> empty;
    auto res2 = empty.and_then([](int&) -> string { return "none"; });
    EXPECT_EQ(res2, string{});
}

TEST(OptionalRefTest, Transform) {
    int x = 10;
    optional<int&> r(x);
    auto res = r.transform([](int& v) { return v * 2; });
    ASSERT_TRUE(res.has_value());
    EXPECT_EQ(res.value(), 20);
    optional<int&> empty;
    auto res2 = empty.transform([](int&) { return 1; });
    EXPECT_FALSE(res2.has_value());
}

TEST(OptionalTraitsTest, IsOptional) {
    EXPECT_TRUE(is_optional_v<optional<int>>);
    EXPECT_TRUE(is_optional_v<optional<int&>>);
    EXPECT_FALSE(is_optional_v<int>);
    EXPECT_FALSE(is_optional_v<none_t>);
}

TEST(OptionalTest, ConversionAssignCoversValueEmptyAndMoveBranches) {
    optional<int> source(5);
    optional<long> target;
    target = source;
    ASSERT_TRUE(target.has_value());
    EXPECT_EQ(target.value(), 5L);
    target = source;
    EXPECT_EQ(target.value(), 5L);
    target = optional<int>();
    EXPECT_FALSE(target.has_value());

    optional<int> move_source(7);
    optional<long> move_target;
    move_target = move(move_source);
    ASSERT_TRUE(move_target.has_value());
    EXPECT_EQ(move_target.value(), 7L);
    optional<int> move_source2(8);
    move_target = move(move_source2);
    EXPECT_EQ(move_target.value(), 8L);
    move_target = move(optional<int>());
    EXPECT_FALSE(move_target.has_value());
}

TEST(OptionalTest, MonadicEmptyConstAndRvalueBranches) {
    const optional<int> empty_const;
    EXPECT_EQ(empty_const.and_then([](const int& value) { return value * 2; }), 0);
    auto transformed_const = empty_const.transform([](const int& value) { return value * 2; });
    EXPECT_FALSE(transformed_const.has_value());
    const optional<int> empty_const_rvalue;
    EXPECT_EQ(move(empty_const_rvalue).and_then([](const int& value) { return value; }), 0);

    optional<int> empty_rvalue;
    EXPECT_EQ(move(empty_rvalue).and_then([](int&& value) { return value + 1; }), 0);
    optional<int> empty_rvalue2;
    auto transformed_rvalue = move(empty_rvalue2).transform([](int&& value) { return value + 1; });
    EXPECT_FALSE(transformed_rvalue.has_value());
}

TEST(OptionalTest, SwapHandlesEmptyLeftAndSelfAndOptionalRefValueThrows) {
    optional<int> empty;
    optional<int> full(9);
    empty.swap(full);
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(empty.value(), 9);
    EXPECT_FALSE(full.has_value());
    empty.swap(empty);
    EXPECT_EQ(empty.value(), 9);

    optional<int&> empty_ref;
    EXPECT_THROW(empty_ref.value(), optional_exception);
    const optional<int&> const_empty_ref;
    EXPECT_THROW(const_empty_ref.value(), optional_exception);
}

TEST(OptionalTest, ValueConstructorsAndConversionsCoverReferenceAndMovePaths) {
    const int constant_value = 1;
    optional<int> copied_value(constant_value);
    ASSERT_TRUE(copied_value);
    EXPECT_EQ(*copied_value, 1);
    optional<int> moved_from(2);
    optional<int> moved_value(move(moved_from));
    ASSERT_TRUE(moved_value);
    EXPECT_EQ(*moved_value, 2);

    optional<int> empty_source;
    optional<int> empty_copy(empty_source);
    EXPECT_FALSE(empty_copy);
    optional<int> empty_move_source;
    optional<int> empty_move(move(empty_move_source));
    EXPECT_FALSE(empty_move);

    optional<int> convert_source(3);
    optional<long> converted_move(move(convert_source));
    ASSERT_TRUE(converted_move);
    EXPECT_EQ(*converted_move, 3L);
    optional<int> convert_empty;
    optional<long> converted_empty(move(convert_empty));
    EXPECT_FALSE(converted_empty);

    int referenced = 4;
    optional<int&> reference(referenced);
    optional<int> from_reference(reference);
    ASSERT_TRUE(from_reference);
    EXPECT_EQ(*from_reference, 4);
    optional<int> from_empty_reference{optional<int&>()};
    EXPECT_FALSE(from_empty_reference);

    optional<int> assign_full(5);
    assign_full = reference;
    ASSERT_TRUE(assign_full);
    EXPECT_EQ(*assign_full, 4);
    optional<int> assign_empty;
    assign_empty = reference;
    ASSERT_TRUE(assign_empty);
    EXPECT_EQ(*assign_empty, 4);
    assign_full = optional<int&>();
    EXPECT_FALSE(assign_full);
}

TEST(OptionalTest, ValueAndDereferenceQualifiersCoverConstAndRvalue) {
    optional<int> value(1);
    const optional<int>& const_value = value;
    EXPECT_EQ(const_value.value(), 1);
    EXPECT_EQ(value.value(), 1);
    EXPECT_EQ(static_cast<const optional<int>&&>(const_value).value(), 1);
    EXPECT_EQ(move(value).value(), 1);
    EXPECT_EQ(*const_value, 1);
    EXPECT_EQ(*value, 1);
    const optional<int> const_rvalue(2);
    EXPECT_EQ(static_cast<const optional<int>&&>(const_rvalue).value(), 2);
    EXPECT_EQ(*static_cast<const optional<int>&&>(const_rvalue), 2);

    optional<int> empty;
    const optional<int>& const_empty = empty;
    EXPECT_THROW(const_empty.value(), optional_exception);
    EXPECT_THROW(empty.value(), optional_exception);
    const optional<int> const_empty_rvalue;
    EXPECT_THROW(static_cast<const optional<int>&&>(const_empty_rvalue).value(), optional_exception);
}

TEST(OptionalTest, MonadicQualifiersCoverConstAndRvalueBranches) {
    const optional<int> const_value(2);
    const optional<int> const_empty;
    EXPECT_EQ(const_value.and_then([](const int& x) { return x * 2; }), 4);
    EXPECT_EQ(const_empty.and_then([](const int& x) { return x * 2; }), 0);
    const optional<int> const_move_value(3);
    const optional<int> const_move_empty;
    EXPECT_EQ(static_cast<const optional<int>&&>(const_move_value).and_then([](const int&& x) { return x * 2; }), 6);
    EXPECT_EQ(static_cast<const optional<int>&&>(const_move_empty).and_then([](const int&& x) { return x * 2; }), 0);

    auto const_transformed = const_value.transform([](const int& x) { return x + 1; });
    ASSERT_TRUE(const_transformed);
    EXPECT_EQ(*const_transformed, 3);
    EXPECT_FALSE(const_empty.transform([](const int& x) { return x + 1; }).has_value());
    auto const_move_transformed = static_cast<const optional<int>&&>(const_move_value).transform([](const int&& x) {
        return x + 1;
    });
    ASSERT_TRUE(const_move_transformed);
    EXPECT_EQ(*const_move_transformed, 4);
    EXPECT_FALSE(static_cast<const optional<int>&&>(const_move_empty)
                         .transform([](const int&& x) { return x + 1; })
                         .has_value());
}

TEST(OptionalTest, ComparisonOperatorsCoverAllEmptyAndValueCombinations) {
    optional<int> empty;
    optional<int> empty_other;
    optional<int> one(1);
    optional<int> same_one(1);
    optional<int> two(2);
    EXPECT_TRUE(empty.equal_to(empty_other));
    EXPECT_FALSE(empty.equal_to(one));
    EXPECT_FALSE(one.equal_to(empty));
    EXPECT_TRUE(one.equal_to(same_one));
    EXPECT_FALSE(one.equal_to(two));
    EXPECT_FALSE(empty.less_than(empty_other));
    EXPECT_FALSE(empty.less_than(one));
    EXPECT_FALSE(one.less_than(empty));
    EXPECT_FALSE(one.less_than(one));
    EXPECT_TRUE(one.less_than(two));
    EXPECT_FALSE(two.less_than(one));

    EXPECT_TRUE(empty == none);
    EXPECT_FALSE(empty != none);
    EXPECT_FALSE(empty > none);
    EXPECT_FALSE(empty < none);
    EXPECT_TRUE(empty >= none);
    EXPECT_TRUE(empty <= none);
    EXPECT_TRUE(none == empty);
    EXPECT_FALSE(none != empty);
    EXPECT_FALSE(none > empty);
    EXPECT_FALSE(none < empty);
    EXPECT_TRUE(none >= empty);
    EXPECT_TRUE(none <= empty);
    EXPECT_FALSE(one == none);
    EXPECT_TRUE(one != none);
    EXPECT_TRUE(one > none);
    EXPECT_FALSE(one < none);
    EXPECT_TRUE(one >= none);
    EXPECT_FALSE(one <= none);
    EXPECT_FALSE(none == one);
    EXPECT_TRUE(none != one);
    EXPECT_FALSE(none > one);
    EXPECT_TRUE(none < one);
    EXPECT_FALSE(none >= one);
    EXPECT_TRUE(none <= one);
}

TEST(OptionalRefTest, QualifiersAndConvertingBindingsCoverAllBranches) {
    int first = 1;
    optional<int&> reference(first);
    const optional<int&>& const_reference = reference;
    EXPECT_EQ(const_reference.value(), 1);
    EXPECT_EQ(reference.value(), 1);
    EXPECT_EQ(*const_reference, 1);
    EXPECT_EQ(*reference, 1);

    optional<int&> empty;
    const optional<int&>& const_empty = empty;
    EXPECT_THROW(const_empty.value(), optional_exception);
    EXPECT_THROW(empty.value(), optional_exception);

    int fallback = 2;
    EXPECT_EQ(empty.value_or(fallback), 2);
    EXPECT_EQ(move(empty).value_or(fallback), 2);
    EXPECT_EQ(reference.value_or(3), 1);
    EXPECT_EQ(move(reference).value_or(3), 1);

    EXPECT_TRUE(empty.or_else([&] { return optional<int&>(fallback); }).has_value());
    auto const_fallback = reference.or_else([&] { return optional<int&>(fallback); });
    ASSERT_TRUE(const_fallback.has_value());
    EXPECT_EQ(const_fallback.value(), 1);
    optional<int&> move_empty;
    EXPECT_TRUE(move(move_empty).or_else([&] { return optional<int&>(fallback); }).has_value());
    optional<int&> move_reference(first);
    auto move_fallback = move(move_reference).or_else([&] { return optional<int&>(fallback); });
    ASSERT_TRUE(move_fallback.has_value());
    EXPECT_EQ(move_fallback.value(), 1);

    EXPECT_EQ(const_reference.and_then([](int& x) { return x + 1; }), 2);
    EXPECT_EQ(const_empty.and_then([](int& x) { return x + 1; }), 0);
    EXPECT_EQ(static_cast<const optional<int&>&&>(const_reference).and_then([](auto&& x) { return x + 1; }), 2);
    EXPECT_EQ(static_cast<const optional<int&>&&>(const_empty).and_then([](auto&& x) { return x + 1; }), 0);
    optional<int&> move_and_reference(first);
    optional<int&> move_and_empty;
    EXPECT_EQ(move(move_and_reference).and_then([](auto&& x) { return x + 1; }), 2);
    EXPECT_EQ(move(move_and_empty).and_then([](auto&& x) { return x + 1; }), 0);

    auto const_transformed = const_reference.transform([](int& x) { return x + 1; });
    ASSERT_TRUE(const_transformed);
    EXPECT_EQ(*const_transformed, 2);
    EXPECT_FALSE(const_empty.transform([](int& x) { return x + 1; }).has_value());
    auto const_move_transformed = static_cast<const optional<int&>&&>(const_reference).transform([](auto&& x) {
        return x + 1;
    });
    ASSERT_TRUE(const_move_transformed);
    EXPECT_EQ(*const_move_transformed, 2);
    EXPECT_FALSE(static_cast<const optional<int&>&&>(const_empty)
                         .transform([](auto&& x) { return x + 1; })
                         .has_value());
    optional<int&> move_transform_reference(first);
    optional<int&> move_transform_empty;
    auto move_transformed = move(move_transform_reference).transform([](auto&& x) { return x + 1; });
    ASSERT_TRUE(move_transformed);
    EXPECT_EQ(*move_transformed, 2);
    EXPECT_FALSE(move(move_transform_empty).transform([](auto&& x) { return x + 1; }).has_value());
}

TEST(OptionalRefTest, ConvertingReferenceTypesAndComparisonsCoverBothStates) {
    struct optional_ref_base {
        int value;
    };
    struct optional_ref_derived : optional_ref_base {
        explicit optional_ref_derived(int input) :
        optional_ref_base{input} {}
    };
    optional_ref_derived first(3);
    optional<optional_ref_base&> implicit_base(first);
    EXPECT_EQ(&implicit_base.value(), static_cast<optional_ref_base*>(&first));

    optional<int&> empty;
    optional<int&> empty_other;
    int one_value = 1;
    int same_value = 1;
    int two_value = 2;
    optional<int&> one(one_value);
    optional<int&> same_one(same_value);
    optional<int&> two(two_value);
    EXPECT_TRUE(empty.equal_to(empty_other));
    EXPECT_FALSE(empty.equal_to(one));
    EXPECT_FALSE(one.equal_to(empty));
    EXPECT_TRUE(one.equal_to(same_one));
    EXPECT_FALSE(one.equal_to(two));
    EXPECT_FALSE(empty.less_than(empty_other));
    EXPECT_FALSE(empty.less_than(one));
    EXPECT_FALSE(one.less_than(empty));
    EXPECT_FALSE(one.less_than(one));
    EXPECT_TRUE(one.less_than(two));
    EXPECT_FALSE(two.less_than(one));
    EXPECT_FALSE(one == two);
    EXPECT_TRUE(one != two);
    EXPECT_FALSE(one == empty);
    EXPECT_TRUE(one != empty);
    EXPECT_TRUE(empty == empty_other);
    EXPECT_TRUE(one < two);
    EXPECT_FALSE(one < empty);
    EXPECT_FALSE(empty < one);
    EXPECT_TRUE(empty == none);
    EXPECT_FALSE(empty != none);
    EXPECT_FALSE(empty > none);
    EXPECT_FALSE(empty < none);
    EXPECT_TRUE(empty >= none);
    EXPECT_TRUE(empty <= none);
    EXPECT_FALSE(none == one);
    EXPECT_TRUE(none != one);
    EXPECT_FALSE(none > one);
    EXPECT_TRUE(none < one);
    EXPECT_FALSE(none >= one);
    EXPECT_TRUE(none <= one);
}

TEST(OptionalTest, AssignmentAndSwapCoverAllValueStateTransitions) {
    optional<int> source(2);
    optional<int> copy_target(1);
    copy_target = source;
    ASSERT_TRUE(copy_target);
    EXPECT_EQ(*copy_target, 2);
    optional<int> copy_nonempty(3);
    copy_nonempty = optional<int>();
    EXPECT_FALSE(copy_nonempty);
    optional<int> copy_empty;
    copy_empty = optional<int>();
    EXPECT_FALSE(copy_empty);

    optional<int> move_source(4);
    optional<int> move_target(5);
    move_target = move(move_source);
    ASSERT_TRUE(move_target);
    EXPECT_EQ(*move_target, 4);
    EXPECT_FALSE(move_source.has_value());
    optional<int> move_nonempty(6);
    move_nonempty = move(optional<int>());
    EXPECT_FALSE(move_nonempty);

    optional<int> left_empty;
    optional<int> right_empty;
    left_empty.swap(right_empty);
    EXPECT_FALSE(left_empty.has_value());
    EXPECT_FALSE(right_empty.has_value());
}

TEST(OptionalRefTest, MoveAssignmentRebindsReference) {
    int first = 1;
    int second = 2;
    optional<int&> target(first);
    optional<int&> source(second);
    target = move(source);
    ASSERT_TRUE(target.has_value());
    EXPECT_EQ(&target.value(), &second);
}

TEST(OptionalTest, AssignmentAndConstructionCoverRemainingSourceStates) {
    optional<string> text("first");
    text = "second";
    ASSERT_TRUE(text);
    EXPECT_EQ(*text, "second");

    optional<int> empty_source;
    optional<long> convert_target(1);
    convert_target = empty_source;
    EXPECT_FALSE(convert_target);

    optional<int> copy_target(1);
    copy_target = empty_source;
    EXPECT_FALSE(copy_target);

    optional<int&> empty_reference;
    optional<int> empty_from_reference(empty_reference);
    EXPECT_FALSE(empty_from_reference);
    optional<int> from_reference_target(1);
    from_reference_target = empty_reference;
    EXPECT_FALSE(from_reference_target);
}

TEST(OptionalTest, ValueFailureExceptionCloneCoversExceptionFactoryPath) {
    const optional<int> empty;
    try {
        (void) empty.value();
        FAIL();
    } catch (const exception& caught) {
        auto* copy = caught.clone();
        ASSERT_NE(copy, nullptr);
        delete copy;
    }
}

TEST(OptionalTest, EngagedValueAssignmentCoversThrowingConversionPath) {
    struct optional_source {
        bool throw_construct;
        int value;
    };
    struct optional_target {
        int value;
        optional_target(const optional_source& source) :
        value(source.value) {
            if (source.throw_construct) {
                throw value_exception("construct failed");
            }
        }
        optional_target(const optional_target&) = default;
        optional_target(optional_target&&) noexcept = default;
        optional_target& operator=(const optional_target&) = default;
        optional_target& operator=(optional_target&&) noexcept = default;
        optional_target& operator=(const optional_source& source) {
            value = source.value;
            return *this;
        }
    };

    optional_target initial(optional_source{false, 1});
    optional<optional_target> target(initial);
    optional_source normal{false, 2};
    target = normal;
    ASSERT_TRUE(target);
    EXPECT_EQ(target->value, 2);
    optional_source throwing{true, 3};
    EXPECT_THROW(target = throwing, value_exception);
    ASSERT_TRUE(target);
    EXPECT_EQ(target->value, 2);
}
