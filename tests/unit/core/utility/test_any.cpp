#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/any.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct small_type {
        int x;
        small_type(int val = 0) :
        x(val) {}
        bool operator==(const small_type& other) const { return x == other.x; }
    };

    struct large_type {
        double a, b, c, d, e, f, g, h;
        large_type(double v = 0.0) :
        a(v),
        b(v),
        c(v),
        d(v),
        e(v),
        f(v),
        g(v),
        h(v) {}
        bool operator==(const large_type& other) const { return a == other.a; }
    };

    bool fail_next_any_allocation = false;

    struct allocation_failing_large_type {
        int value;
        char padding[32];
        
        explicit allocation_failing_large_type(int input = 0) :
        value(input),
        padding{} {}

        allocation_failing_large_type(const allocation_failing_large_type& other) :
        value(other.value),
        padding{} {}

        allocation_failing_large_type(allocation_failing_large_type&& other) noexcept :
        value(other.value),
        padding{} {}

        static void* operator new(size_t bytes) {
            if (fail_next_any_allocation) {
                fail_next_any_allocation = false;
                throw value_exception("allocation failed");
            }
            return ::operator new(bytes);
        }
        static void operator delete(void* ptr) noexcept {
            ::operator delete(ptr);
        }
    };
} // namespace


TEST(AnyTest, DefaultConstructor) {
    any a;
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, ConstructorFromInt) {
    any a(42);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type(), typeid(int));
    EXPECT_EQ(any_cast<int>(a), 42);
}

TEST(AnyTest, ConstructorFromString) {
    any a(string("hello"));
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type(), typeid(string));
    EXPECT_EQ(any_cast<string>(a), "hello");
}

TEST(AnyTest, CopyConstructor) {
    any a(10);
    any b(a);
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 10);
    EXPECT_EQ(any_cast<int>(a), 10);
}

TEST(AnyTest, CopyConstructorEmpty) {
    any a;
    any b(a);
    EXPECT_FALSE(b.has_value());
}

TEST(AnyTest, CopyAssignment) {
    any a(3.14);
    any b;
    b = a;
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<double>(b), 3.14);
    b = b;
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<double>(b), 3.14);
}

TEST(AnyTest, MoveConstructor) {
    any a(100);
    any b(move(a));
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 100);
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, MoveAssignment) {
    any a(200);
    any b;
    b = move(a);
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 200);
    EXPECT_FALSE(a.has_value());
    b = move(b);
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 200);
}

TEST(AnyTest, InPlaceConstruct) {
    any a = make_any<string>(string("world"));
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<string>(a), "world");
}

TEST(AnyTest, InPlaceConstructMultipleArgs) {
    any a(pass_template_construct_tag<vector<int>>{}, vector<int>{1, 2, 3});
    EXPECT_TRUE(a.has_value());
    auto vec = any_cast<vector<int>>(a);
    EXPECT_EQ(vec, (vector<int>{1, 2, 3}));
}

TEST(AnyTest, InPlaceConstructWithInitializerList) {
    any a(pass_template_construct_tag<vector<int>>{}, std::initializer_list<int>{5, 6, 7});
    EXPECT_TRUE(a.has_value());
    auto vec = any_cast<vector<int>>(a);
    EXPECT_EQ(vec, (vector<int>{5, 6, 7}));
}

TEST(AnyTest, Emplace) {
    any a;
    auto& ref = a.emplace<small_type>(42);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type(), typeid(small_type));
    EXPECT_EQ(ref.x, 42);
    int& int_ref = a.emplace<int>(100);
    EXPECT_EQ(int_ref, 100);
}

TEST(AnyTest, EmplaceWithInitializerList) {
    any a;
    auto& ref = a.emplace<vector<int>>(std::initializer_list<int>{8, 9});
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(ref, (vector<int>{8, 9}));
}

TEST(AnyTest, Reset) {
    any a(5);
    EXPECT_TRUE(a.has_value());
    a.reset();
    EXPECT_FALSE(a.has_value());
    a.reset();
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, HasValue) {
    any a;
    EXPECT_FALSE(a.has_value());
    a = 10;
    EXPECT_TRUE(a.has_value());
    a.reset();
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, Type) {
    any a(1.2f);
    EXPECT_EQ(a.type(), typeid(float));
    any b;
    EXPECT_EQ(b.type(), typeid(void));
}

TEST(AnyTest, Swap) {
    any a(1);
    any b(string("swap"));
    a.swap(b);
    EXPECT_EQ(any_cast<string>(a), "swap");
    EXPECT_EQ(any_cast<int>(b), 1);
    any empty;
    a.swap(empty);
    EXPECT_FALSE(a.has_value());
    EXPECT_EQ(any_cast<string>(empty), "swap");
    empty.swap(empty);
    EXPECT_TRUE(empty.has_value());
}

TEST(AnyTest, MakeAny) {
    auto a = make_any<small_type>(42);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<small_type>(a).x, 42);
}

TEST(AnyTest, MakeAnyWithInitializerList) {
    auto a = make_any<vector<int>>(std::initializer_list<int>{10, 11});
    EXPECT_EQ(any_cast<vector<int>>(a), (vector<int>{10, 11}));
}

TEST(AnyTest, AnyCastPointer) {
    any a(3.14);
    const any* ca = &a;
    const double* d = any_cast<double>(ca);
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(*d, 3.14);

    const int* i = any_cast<int>(ca);
    EXPECT_EQ(i, nullptr);
}

TEST(AnyTest, AnyCastNullptr) {
    any* p = nullptr;
    EXPECT_EQ(any_cast<int>(p), nullptr);
}

TEST(AnyTest, AnyCastReferenceSuccess) {
    any a(string("success"));
    string s = any_cast<string>(a);
    EXPECT_EQ(s, "success");
}

TEST(AnyTest, AnyCastReferenceWrongType) {
    any a(10);
    EXPECT_THROW(any_cast<string>(a), anycast_exception);
}

TEST(AnyTest, AnyCastReferenceEmpty) {
    any a;
    EXPECT_THROW(any_cast<int>(a), anycast_exception);
}

TEST(AnyTest, AnyCastNonCopyable) {
    any a(pass_template_construct_tag<double>{}, 5.0);
    double ref = any_cast<double>(a);
}

TEST(AnyTest, LargeObjectHeapStorage) {
    large_type big(1.0);
    any a(big);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<large_type>(a).a, 1.0);
    any b(a);
    EXPECT_EQ(any_cast<large_type>(b).a, 1.0);
    any c(move(a));
    EXPECT_EQ(any_cast<large_type>(c).a, 1.0);
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, SmallObjectInlineStorage) {
    small_type s(10);
    any a(s);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<small_type>(a).x, 10);
    any b(a);
    EXPECT_EQ(any_cast<small_type>(b).x, 10);
}

TEST(AnyTest, AssignmentFromValue) {
    any a;
    a = 42;
    EXPECT_EQ(any_cast<int>(a), 42);
    a = string("assign");
    EXPECT_EQ(any_cast<string>(a), "assign");
}

TEST(AnyTest, ClearViaAssignEmpty) {
    any a(100);
    any b;
    a = b;
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, ValueCategoriesSelfSwapAndPointerCastCoverRemainingBranches) {
    any empty;
    any moved_empty(move(empty));
    EXPECT_FALSE(moved_empty.has_value());
    any source;
    any target(1);
    target = move(source);
    EXPECT_FALSE(target.has_value());

    any full(7);
    full.swap(full);
    ASSERT_TRUE(full.has_value());
    EXPECT_EQ(any_cast<int>(full), 7);
    any left;
    any right;
    left.swap(right);
    EXPECT_FALSE(left.has_value());
    EXPECT_FALSE(right.has_value());
    any empty_left;
    any full_right(8);
    empty_left.swap(full_right);
    ASSERT_TRUE(empty_left.has_value());
    ASSERT_FALSE(full_right.has_value());
    EXPECT_EQ(any_cast<int>(empty_left), 8);

    any copy_target(11);
    any copy_source(12);
    copy_target = copy_source;
    EXPECT_EQ(any_cast<int>(copy_target), 12);
    any move_target(13);
    any move_source(14);
    move_target = move(move_source);
    EXPECT_EQ(any_cast<int>(move_target), 14);
    EXPECT_FALSE(move_source.has_value());

    any value(9);
    any* pointer = &value;
    ASSERT_NE(any_cast<int>(pointer), nullptr);
    EXPECT_EQ(*any_cast<int>(pointer), 9);
    EXPECT_EQ(any_cast<double>(pointer), nullptr);
    const any* const_pointer = &value;
    EXPECT_EQ(*any_cast<int>(const_pointer), 9);
}

TEST(AnyTest, CopySwapAndTypeCoverInternalAndExternalManagers) {
    any float_value(1.5f);
    any float_copy(float_value);
    EXPECT_EQ(any_cast<float>(float_copy), 1.5f);
    any float_swap(1);
    float_swap.swap(float_value);
    EXPECT_EQ(any_cast<float>(float_swap), 1.5f);
    EXPECT_EQ(any_cast<int>(float_value), 1);

    any small(small_type(3));
    any small_copy(small);
    EXPECT_EQ(any_cast<small_type>(small_copy).x, 3);
    any small_swap(1);
    small_swap.swap(small);
    EXPECT_EQ(any_cast<small_type>(small_swap).x, 3);

    any large(large_type(4.0));
    EXPECT_EQ(large.type(), typeid(large_type));
    any large_copy(large);
    EXPECT_DOUBLE_EQ(any_cast<large_type>(large_copy).a, 4.0);
    any large_swap(1);
    large_swap.swap(large);
    EXPECT_DOUBLE_EQ(any_cast<large_type>(large_swap).a, 4.0);

    any text(string("text"));
    any text_copy(text);
    EXPECT_EQ(any_cast<string>(text_copy), "text");
    any text_swap(1);
    text_swap.swap(text);
    EXPECT_EQ(any_cast<string>(text_swap), "text");

    any vec(vector<int>{1, 2});
    any vec_copy(vec);
    EXPECT_EQ(any_cast<vector<int>>(vec_copy), (vector<int>{1, 2}));
    any vec_swap(1);
    vec_swap.swap(vec);
    EXPECT_EQ(any_cast<vector<int>>(vec_swap), (vector<int>{1, 2}));
}

TEST(AnyTest, ThrowingTypesCoverInternalAndExternalManagerBoundaries) {
    struct small_payload {
        int value;
        bool throw_construct;
        bool throw_copy;
        small_payload(int input, bool construct_flag, bool copy_flag) :
        value(input),
        throw_construct(construct_flag),
        throw_copy(copy_flag) {
            if (throw_construct) {
                throw value_exception("construct failed");
            }
        }
        small_payload(const small_payload& other) :
        value(other.value),
        throw_construct(other.throw_construct),
        throw_copy(other.throw_copy) {
            if (throw_copy) {
                throw value_exception("copy failed");
            }
        }
        small_payload(small_payload&& other) noexcept :
        value(other.value),
        throw_construct(other.throw_construct),
        throw_copy(other.throw_copy) {}
    };
    struct large_payload {
        int value;
        bool throw_construct;
        bool throw_copy;
        char padding[32];
        large_payload(int input, bool construct_flag, bool copy_flag) :
        value(input),
        throw_construct(construct_flag),
        throw_copy(copy_flag),
        padding{} {
            if (throw_construct) {
                throw value_exception("construct failed");
            }
        }
        large_payload(const large_payload& other) :
        value(other.value),
        throw_construct(other.throw_construct),
        throw_copy(other.throw_copy),
        padding{} {
            if (throw_copy) {
                throw value_exception("copy failed");
            }
        }
        large_payload(large_payload&& other) noexcept :
        value(other.value),
        throw_construct(other.throw_construct),
        throw_copy(other.throw_copy),
        padding{} {}
    };

    any small_normal(pass_template_construct_tag<small_payload>{}, 1, false, false);
    EXPECT_EQ(any_cast<small_payload>(small_normal).value, 1);
    EXPECT_THROW((void) any(pass_template_construct_tag<small_payload>{}, 2, true, false), value_exception);
    any small_copy_source(pass_template_construct_tag<small_payload>{}, 3, false, false);
    any small_copy(small_copy_source);
    EXPECT_EQ(any_cast<small_payload>(small_copy).value, 3);
    any small_throw_source(pass_template_construct_tag<small_payload>{}, 4, false, true);
    EXPECT_THROW(any small_throw_copy(small_throw_source), value_exception);

    any large_normal(pass_template_construct_tag<large_payload>{}, 5, false, false);
    EXPECT_EQ(any_cast<large_payload>(large_normal).value, 5);
    EXPECT_THROW((void) any(pass_template_construct_tag<large_payload>{}, 6, true, false), value_exception);
    any large_copy_source(pass_template_construct_tag<large_payload>{}, 7, false, false);
    any large_copy(large_copy_source);
    EXPECT_EQ(any_cast<large_payload>(large_copy).value, 7);
    any large_throw_source(pass_template_construct_tag<large_payload>{}, 8, false, true);
    EXPECT_THROW(any large_throw_copy(large_throw_source), value_exception);
}

TEST(AnyTest, CastFailureExceptionCloneCoversExceptionFactoryPath) {
    any empty;
    try {
        (void) any_cast<int>(empty);
        FAIL();
    } catch (const exception& caught) {
        auto* copy = caught.clone();
        ASSERT_NE(copy, nullptr);
        delete copy;
    }
}

TEST(AnyTest, MemberThrowingTypesCoverConstructorAndCopyCleanupPaths) {
    struct member_throwing_copy {
        bool throw_copy;
        explicit member_throwing_copy(bool flag = false) :
        throw_copy(flag) {}
        member_throwing_copy(const member_throwing_copy& other) :
        throw_copy(other.throw_copy) {
            if (throw_copy) {
                throw value_exception("member copy failed");
            }
        }
        member_throwing_copy(member_throwing_copy&& other) noexcept :
        throw_copy(other.throw_copy) {}
    };
    struct small_member_payload {
        member_throwing_copy member;
        explicit small_member_payload(bool flag) :
        member(flag) {}
        explicit small_member_payload(const member_throwing_copy& arg) :
        member(arg) {}
        small_member_payload(const small_member_payload& other) :
        member(other.member) {}
        small_member_payload(small_member_payload&& other) noexcept :
        member(move(other.member)) {}
    };
    struct large_member_payload {
        member_throwing_copy member;
        char padding[32];
        explicit large_member_payload(bool flag) :
        member(flag),
        padding{} {}
        explicit large_member_payload(const member_throwing_copy& arg) :
        member(arg),
        padding{} {}
        large_member_payload(const large_member_payload& other) :
        member(other.member),
        padding{} {}
        large_member_payload(large_member_payload&& other) noexcept :
        member(move(other.member)),
        padding{} {}
    };

    member_throwing_copy normal_member(false);
    member_throwing_copy throwing_member(true);
    any small_normal(pass_template_construct_tag<small_member_payload>{}, normal_member);
    EXPECT_EQ(any_cast<small_member_payload>(small_normal).member.throw_copy, false);
    EXPECT_THROW((void) any(pass_template_construct_tag<small_member_payload>{}, throwing_member), value_exception);
    any small_copy_source(pass_template_construct_tag<small_member_payload>{}, false);
    any small_copy(small_copy_source);
    EXPECT_FALSE(any_cast<small_member_payload>(small_copy).member.throw_copy);
    any small_throw_source(pass_template_construct_tag<small_member_payload>{}, true);
    EXPECT_THROW(any small_throw_copy(small_throw_source), value_exception);

    any large_normal(pass_template_construct_tag<large_member_payload>{}, normal_member);
    EXPECT_EQ(any_cast<large_member_payload>(large_normal).member.throw_copy, false);
    EXPECT_THROW((void) any(pass_template_construct_tag<large_member_payload>{}, throwing_member), value_exception);
    any large_copy_source(pass_template_construct_tag<large_member_payload>{}, false);
    any large_copy(large_copy_source);
    EXPECT_FALSE(any_cast<large_member_payload>(large_copy).member.throw_copy);
    any large_throw_source(pass_template_construct_tag<large_member_payload>{}, true);
    EXPECT_THROW(any large_throw_copy(large_throw_source), value_exception);
}

TEST(AnyTest, ByValueThrowingArgumentsAndAllocationFailuresCoverBoundaryPaths) {
    struct throwing_argument {
        bool throw_copy;
        int value;
        throwing_argument(bool flag, int input) :
        throw_copy(flag),
        value(input) {}
        throwing_argument(const throwing_argument& other) :
        throw_copy(other.throw_copy),
        value(other.value) {
            if (throw_copy) {
                throw value_exception("argument copy failed");
            }
        }
        throwing_argument(throwing_argument&& other) :
        throw_copy(other.throw_copy),
        value(other.value) {
            if (throw_copy) {
                throw value_exception("argument move failed");
            }
        }
    };
    struct small_argument_payload {
        int value;
        explicit small_argument_payload(throwing_argument arg) :
        value(arg.value) {}
        small_argument_payload(const small_argument_payload&) = default;
        small_argument_payload(small_argument_payload&&) noexcept = default;
    };
    struct large_argument_payload {
        int value;
        char padding[32];
        explicit large_argument_payload(throwing_argument arg) :
        value(arg.value),
        padding{} {}
        large_argument_payload(const large_argument_payload&) = default;
        large_argument_payload(large_argument_payload&&) noexcept = default;
    };

    throwing_argument normal_argument(false, 1);
    any small_normal(pass_template_construct_tag<small_argument_payload>{}, normal_argument);
    EXPECT_EQ(any_cast<small_argument_payload>(small_normal).value, 1);
    throwing_argument throwing_argument_value(true, 2);
    EXPECT_THROW((void) any(pass_template_construct_tag<small_argument_payload>{}, throwing_argument_value),
                 value_exception);
    any large_normal(pass_template_construct_tag<large_argument_payload>{}, normal_argument);
    EXPECT_EQ(any_cast<large_argument_payload>(large_normal).value, 1);
    EXPECT_THROW((void) any(pass_template_construct_tag<large_argument_payload>{}, throwing_argument_value),
                 value_exception);

    any allocation_normal(pass_template_construct_tag<allocation_failing_large_type>{}, 5);
    EXPECT_EQ(any_cast<allocation_failing_large_type>(allocation_normal).value, 5);
    fail_next_any_allocation = true;
    EXPECT_THROW((void) any(pass_template_construct_tag<allocation_failing_large_type>{}, 6), value_exception);
    fail_next_any_allocation = false;
    any allocation_copy_source(pass_template_construct_tag<allocation_failing_large_type>{}, 7);
    any allocation_copy(allocation_copy_source);
    EXPECT_EQ(any_cast<allocation_failing_large_type>(allocation_copy).value, 7);
}
