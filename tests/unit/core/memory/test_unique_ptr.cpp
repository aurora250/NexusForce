#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
#include <helper/memory.hpp>
using namespace test;
using namespace neforce;

namespace {
    template <typename T>
    struct counting_deleter {
        T* count;
        explicit counting_deleter(T* c) :
        count(c) {}
        counting_deleter(const counting_deleter&) = default;
        counting_deleter(counting_deleter&&) noexcept = default;
        counting_deleter& operator=(const counting_deleter&) = default;
        counting_deleter& operator=(counting_deleter&&) noexcept = default;

        void operator()(T* p) const {
            ++(*count);
            delete p;
        }

        template <typename U>
        counting_deleter<U> rebind() && noexcept {
            return counting_deleter<U>(dynamic_cast<U*>(count));
        }
    };

    template <typename T>
    struct move_only_deleter {
        T* count;
        explicit move_only_deleter(T* c) :
        count(c) {}
        move_only_deleter(const move_only_deleter&) = delete;
        move_only_deleter(move_only_deleter&&) noexcept = default;
        move_only_deleter& operator=(const move_only_deleter&) = delete;
        move_only_deleter& operator=(move_only_deleter&&) noexcept = default;

        void operator()(T* p) const {
            ++(*count);
            delete p;
        }

        template <typename U>
        move_only_deleter<U> rebind() && noexcept {
            return move_only_deleter<U>(dynamic_cast<U*>(count));
        }
    };

    template <typename T>
    struct non_assignable_deleter {
        T* count;
        explicit non_assignable_deleter(T* c) :
        count(c) {}
        non_assignable_deleter(const non_assignable_deleter&) = default;
        non_assignable_deleter(non_assignable_deleter&&) noexcept = default;
        void operator=(const non_assignable_deleter&) = delete;
        void operator=(non_assignable_deleter&&) = delete;

        void operator()(T* p) const {
            ++(*count);
            delete p;
        }

        template <typename U>
        non_assignable_deleter<U> rebind() && noexcept {
            return non_assignable_deleter<U>(dynamic_cast<U*>(count));
        }
    };

    int construction_probe_created = 0;
    int construction_probe_destroyed = 0;
    int construction_probe_throw_at = 0;

    struct construction_probe {
        int value;

        construction_probe() :
        value(0) {
            ++construction_probe_created;
            if (construction_probe_created == construction_probe_throw_at) {
                throw value_exception("construction probe failed");
            }
        }

        ~construction_probe() { ++construction_probe_destroyed; }
    };
} // namespace


TEST(UniquePtrTest, DefaultConstruction) {
    unique_ptr<int> p;
    EXPECT_EQ(p.get(), nullptr);
    EXPECT_FALSE(p);
}

TEST(UniquePtrTest, NullptrConstruction) {
    unique_ptr<int> p(nullptr);
    EXPECT_EQ(p.get(), nullptr);
    EXPECT_FALSE(p);
}

TEST(UniquePtrTest, PointerConstruction) {
    int* raw = new int(5);
    unique_ptr<int> p(raw);
    EXPECT_EQ(p.get(), raw);
    EXPECT_TRUE(p);
    EXPECT_EQ(*p, 5);
}

TEST(UniquePtrTest, PointerDeleterConstructionCopy) {
    int count = 0;
    int* raw = new int(10);
    {
        counting_deleter<int> d(&count);
        unique_ptr<int, counting_deleter<int>> p(raw, move(d));
        EXPECT_EQ(p.get(), raw);
        EXPECT_EQ(*p, 10);
    }
    EXPECT_EQ(count, 1u);
}

TEST(UniquePtrTest, PointerDeleterConstructionMove) {
    int count = 0;
    int* raw = new int(10);
    {
        unique_ptr<int, move_only_deleter<int>> p(raw, move_only_deleter<int>{&count});
        EXPECT_EQ(p.get(), raw);
    }
    EXPECT_EQ(count, 1u);
}

TEST(UniquePtrTest, MoveConstruction) {
    int* raw = new int(20);
    unique_ptr<int> src(raw);
    unique_ptr<int> dst(move(src));
    EXPECT_EQ(dst.get(), raw);
    EXPECT_EQ(src.get(), nullptr);
    EXPECT_FALSE(src);
    EXPECT_TRUE(dst);
}

TEST(UniquePtrTest, MoveAssignment) {
    int* raw1 = new int(20);
    int* raw2 = new int(30);
    unique_ptr<int> p1(raw1);
    unique_ptr<int> p2(raw2);
    p1 = move(p2);
    EXPECT_EQ(p1.get(), raw2);
    EXPECT_EQ(p2.get(), nullptr);
    EXPECT_EQ(*p1, 30);
}

TEST(UniquePtrTest, NullptrAssignment) {
    unique_ptr<int> p(new int(5));
    p = nullptr;
    EXPECT_EQ(p.get(), nullptr);
    EXPECT_FALSE(p);
}

TEST(UniquePtrTest, CopyConstructionIsDeleted) { EXPECT_FALSE(is_copy_constructible<unique_ptr<int>>::value); }

TEST(UniquePtrTest, CopyAssignmentIsDeleted) { EXPECT_FALSE(is_copy_assignable<unique_ptr<int>>::value); }

TEST(UniquePtrTest, OperatorBool) {
    unique_ptr<int> p;
    EXPECT_FALSE(p);
    p.reset(new int(0));
    EXPECT_TRUE(p);
    p.reset();
    EXPECT_FALSE(p);
}

TEST(UniquePtrTest, OperatorDereference) {
    unique_ptr<int> p(new int(42));
    EXPECT_EQ(*p, 42);
    *p = 100;
    EXPECT_EQ(*p, 100);
}

TEST(UniquePtrTest, OperatorArrow) {
    unique_ptr<string> p(new string("hello"));
    EXPECT_EQ(p->size(), 5u);
    EXPECT_EQ(*p, "hello");
}

TEST(UniquePtrTest, Get) {
    int* raw = new int(99);
    unique_ptr<int> p(raw);
    EXPECT_EQ(p.get(), raw);
}

TEST(UniquePtrTest, Release) {
    int* raw = new int(7);
    unique_ptr<int> p(raw);
    int* released = p.release();
    EXPECT_EQ(released, raw);
    EXPECT_EQ(p.get(), nullptr);
    delete released;
}

TEST(UniquePtrTest, ResetNull) {
    unique_ptr<int> p(new int(1));
    p.reset();
    EXPECT_EQ(p.get(), nullptr);
}

TEST(UniquePtrTest, ResetPointer) {
    int* raw = new int(2);
    unique_ptr<int> p(new int(3));
    p.reset(raw);
    EXPECT_EQ(p.get(), raw);
    EXPECT_EQ(*p, 2);
}

TEST(UniquePtrTest, ResetPointerWithDeleter) {
    int count = 0;
    int* first = new int(10);
    int* second = new int(20);
    {
        counting_deleter<int> d(&count);
        unique_ptr<int, counting_deleter<int>> p(first, d);
        p.reset(second);
        EXPECT_EQ(p.get(), second);
    }
    EXPECT_EQ(count, 2u);
}

TEST(UniquePtrTest, Swap) {
    int* r1 = new int(1);
    int* r2 = new int(2);
    unique_ptr<int> p1(r1);
    unique_ptr<int> p2(r2);
    p1.swap(p2);
    EXPECT_EQ(p1.get(), r2);
    EXPECT_EQ(p2.get(), r1);
    EXPECT_EQ(*p1, 2);
    EXPECT_EQ(*p2, 1);
}

TEST(UniquePtrTest, FreeSwap) {
    int* r1 = new int(1);
    int* r2 = new int(2);
    unique_ptr<int> p1(r1);
    unique_ptr<int> p2(r2);
    swap(p1, p2);
    EXPECT_EQ(p1.get(), r2);
    EXPECT_EQ(p2.get(), r1);
}

TEST(UniquePtrTest, DestructorCallsDeleter) {
    int count = 0;
    {
        unique_ptr<int, counting_deleter<int>> p(new int(0), counting_deleter<int>{&count});
    }
    EXPECT_EQ(count, 1u);
}

TEST(UniquePtrDeleterTest, CopyDeleter) {
    int count = 0;
    counting_deleter d(&count);
    {
        unique_ptr<int, counting_deleter<int>> p(new int(0), d);
        unique_ptr<int, counting_deleter<int>> p2(move(p));
    }
    EXPECT_EQ(count, 1u);
}

TEST(UniquePtrDeleterTest, MoveOnlyDeleterMoveAssignment) {
    int count = 0;
    {
        unique_ptr<int, move_only_deleter<int>> p(new int(0), move_only_deleter<int>{&count});
        p = unique_ptr<int, move_only_deleter<int>>(new int(1), move_only_deleter<int>{&count});
    }
    EXPECT_EQ(count, 2u);
}

TEST(UniquePtrDeleterTest, GetDeleterRef) {
    int count = 0;
    counting_deleter<int> d(&count);
    unique_ptr<int, counting_deleter<int>> p(new int(0), d);
    EXPECT_EQ(p.get_deleter().count, &count);
    const auto& cp = p;
    EXPECT_EQ(cp.get_deleter().count, &count);
}

TEST(UniquePtrConversionTest, DerivedToBaseConversion) {
    unique_ptr<derived> d(new derived(10));
    unique_ptr<base> b(move(d));
    EXPECT_EQ(b->value, 10);
    EXPECT_EQ(d.get(), nullptr);
}

TEST(UniquePtrConversionTest, ConversionWithDeleter) {
    derived count = 0;
    unique_ptr<derived, counting_deleter<derived>> d(new derived(10), counting_deleter<derived>{&count});
    unique_ptr<base, counting_deleter<base>> b = dynamic_pointer_cast<base, counting_deleter<base>>(move(d));
    EXPECT_EQ(b->value, 10);
    EXPECT_EQ(d.get(), nullptr);
    b.reset();
    EXPECT_EQ(count.value, 1u);
}

TEST(UniquePtrConversionTest, InvalidConversionDisabled) {
    struct other {};
    static_assert(!is_constructible<unique_ptr<base>, unique_ptr<other>>::value, "cannot convert unrelated pointers");
    static_assert(!is_constructible<unique_ptr<int>, unique_ptr<derived>>::value, "cannot convert unrelated pointers");
}

TEST(UniquePtrConversionTest, MoveAssignmentConversion) {
    unique_ptr<derived> d(new derived(20));
    unique_ptr<base> b;
    b = move(d);
    EXPECT_EQ(b->value, 20);
    EXPECT_EQ(d.get(), nullptr);
}

TEST(UniquePtrArrayTest, DefaultConstruction) {
    unique_ptr<int[]> p;
    EXPECT_EQ(p.get(), nullptr);
}

TEST(UniquePtrArrayTest, ArrayPointerConstruction) {
    int* raw = new int[3];
    raw[0] = 1;
    raw[1] = 2;
    raw[2] = 3;
    unique_ptr<int[]> p(raw);
    EXPECT_EQ(p.get(), raw);
    EXPECT_TRUE(p);
    EXPECT_EQ(p[0], 1);
    EXPECT_EQ(p[1], 2);
    EXPECT_EQ(p[2], 3);
}

TEST(UniquePtrArrayTest, MoveConstruction) {
    int* raw = new int[2]{10, 20};
    unique_ptr<int[]> src(raw);
    unique_ptr<int[]> dst(move(src));
    EXPECT_EQ(dst.get(), raw);
    EXPECT_EQ(src.get(), nullptr);
    EXPECT_EQ(dst[0], 10);
    EXPECT_EQ(dst[1], 20);
}

TEST(UniquePtrArrayTest, MoveAssignment) {
    int* raw1 = new int[1]{5};
    int* raw2 = new int[1]{6};
    unique_ptr<int[]> p1(raw1);
    unique_ptr<int[]> p2(raw2);
    p1 = move(p2);
    EXPECT_EQ(p1.get(), raw2);
    EXPECT_EQ(p2.get(), nullptr);
}

TEST(UniquePtrArrayTest, NullptrAssignment) {
    unique_ptr<int[]> p(new int[1]{7});
    p = nullptr;
    EXPECT_EQ(p.get(), nullptr);
}

TEST(UniquePtrArrayTest, OperatorIndex) {
    unique_ptr<int[]> p(new int[2]{100, 200});
    EXPECT_EQ(p[0], 100);
    EXPECT_EQ(p[1], 200);
    p[0] = 111;
    EXPECT_EQ(p[0], 111);
}

TEST(UniquePtrArrayTest, Release) {
    int* raw = new int[2]{9, 10};
    unique_ptr<int[]> p(raw);
    int* released = p.release();
    EXPECT_EQ(released, raw);
    EXPECT_EQ(p.get(), nullptr);
    delete[] released;
}

TEST(UniquePtrArrayTest, Reset) {
    int* raw1 = new int[2]{1, 2};
    int* raw2 = new int[3]{3, 4, 5};
    unique_ptr<int[]> p(raw1);
    p.reset(raw2);
    EXPECT_EQ(p.get(), raw2);
    EXPECT_EQ(p[0], 3);
}

TEST(UniquePtrArrayTest, ResetNull) {
    unique_ptr<int[]> p(new int[1]{0});
    p.reset(nullptr);
    EXPECT_EQ(p.get(), nullptr);
}

TEST(UniquePtrArrayTest, Swap) {
    int* r1 = new int[1]{10};
    int* r2 = new int[1]{20};
    unique_ptr<int[]> p1(r1);
    unique_ptr<int[]> p2(r2);
    p1.swap(p2);
    EXPECT_EQ(p1.get(), r2);
    EXPECT_EQ(p2.get(), r1);
}

TEST(UniquePtrArrayTest, BoolConversion) {
    unique_ptr<int[]> p;
    EXPECT_FALSE(p);
    p.reset(new int[1]);
    EXPECT_TRUE(p);
}

TEST(UniquePtrArrayTest, DeleterInvocation) {
    int count = 0;
    {
        unique_ptr<int[], counting_deleter<int>> p(new int(1), counting_deleter<int>{&count});
    }
    EXPECT_EQ(count, 1u);
}

TEST(UniquePtrArrayTest, DerivedArrayDisabled) {
    static_assert(!is_constructible<unique_ptr<base[]>, unique_ptr<derived[]>>::value,
                  "array conversion is not allowed");
}

TEST(UniquePtrComparisonTest, EqualSamePointer) {
    int* raw = new int(0);
    unique_ptr<int> a(raw);
    unique_ptr<int> b;
    EXPECT_EQ(a, a);
    EXPECT_NE(a, b);
    EXPECT_EQ(b, nullptr);
    EXPECT_EQ(nullptr, b);
    EXPECT_NE(a, nullptr);
    EXPECT_NE(nullptr, a);
}

TEST(UniquePtrComparisonTest, NullptrComparisons) {
    unique_ptr<int> p;
    EXPECT_TRUE(p == nullptr);
    EXPECT_FALSE(p != nullptr);
    EXPECT_FALSE(p < nullptr);
    EXPECT_FALSE(p > nullptr);
    EXPECT_TRUE(p <= nullptr);
    EXPECT_TRUE(p >= nullptr);

    unique_ptr<int> q(new int(0));
    EXPECT_FALSE(q == nullptr);
    EXPECT_TRUE(q != nullptr);
    EXPECT_FALSE(q < nullptr);
    EXPECT_TRUE(nullptr < q);
    EXPECT_TRUE(q > nullptr);
    EXPECT_TRUE(q >= nullptr);
    EXPECT_FALSE(nullptr > q);
}

TEST(MakeUniqueTest, SingleObject) {
    auto p = make_unique<int>(42);
    EXPECT_EQ(*p, 42);
    EXPECT_TRUE(p);
}

TEST(MakeUniqueTest, MultipleArgs) {
    auto p = make_unique<pair<int, double>>(1, 2.5);
    EXPECT_EQ(p->first, 1);
    EXPECT_DOUBLE_EQ(p->second, 2.5);
}

TEST(MakeUniqueTest, UnboundedArray) {
    auto p = make_unique<int[]>(5);
    p[0] = 1;
    p[4] = 2;
    EXPECT_EQ(p[0], 1);
    EXPECT_EQ(p[4], 2);
}

TEST(UniquePtrHashTest, HashValue) {
    int* raw = new int(42);
    unique_ptr<int> p(raw);
    hash<unique_ptr<int>> hasher;
    EXPECT_EQ(hasher(p), hash<int*>()(raw));
}

TEST(UniquePtrHashTest, NullHash) {
    unique_ptr<int> p;
    hash<unique_ptr<int>> hasher;
    EXPECT_EQ(hasher(p), hash<int*>()(nullptr));
}

TEST(UniquePtrEdgeTest, SelfMoveAssignment) {
    int* raw = new int(5);
    unique_ptr<int> p(raw);
    p = move(p);
    EXPECT_EQ(p.get(), raw);
    EXPECT_EQ(*p, 5);
}

TEST(UniquePtrEdgeTest, ResetWithNullDeleter) {
    unique_ptr<int> p(new int(5));
    p.reset();
    EXPECT_EQ(p.get(), nullptr);
}

TEST(UniquePtrEdgeTest, MoveFromReleasedPointer) {
    unique_ptr<int> p(new int(7));
    int* raw = p.release();
    unique_ptr<int> q(raw);
    EXPECT_EQ(*q, 7);
    EXPECT_EQ(p.get(), nullptr);
}

TEST(UniquePtrEdgeTest, DeleterWithReference) {
    int count = 0;
    counting_deleter<int> d(&count);
    using ref_deleter = counting_deleter<int>&;
    {
        unique_ptr<int, ref_deleter> p(new int(0), d);
    }
    EXPECT_EQ(count, 1u);
}

TEST(UniquePtrEdgeTest, NonAssignableDeleterConstruction) {
    int count = 0;
    non_assignable_deleter<int> d(&count);
    unique_ptr<int, non_assignable_deleter<int>> p(new int(0), d);
    EXPECT_EQ(p.get_deleter().count, &count);
}

TEST(UniquePtrTest, ResetFromEmptyAndNull) {
    unique_ptr<int> p;
    p.reset();
    EXPECT_EQ(p.get(), nullptr);
    p.reset(nullptr);
    EXPECT_EQ(p.get(), nullptr);
    int* raw = new int(5);
    p.reset(raw);
    EXPECT_EQ(p.get(), raw);
    EXPECT_EQ(*p, 5);
    p.reset(nullptr);
    EXPECT_EQ(p.get(), nullptr);
    EXPECT_FALSE(p);
}

TEST(UniquePtrArrayTest, NullptrConstruction) {
    unique_ptr<int[]> p(nullptr);
    EXPECT_EQ(p.get(), nullptr);
    EXPECT_FALSE(p);
}

TEST(UniquePtrConversionTest, DynamicCastFailureKeepsSource) {
    unique_ptr<base> source(new base(7));
    base* raw = source.get();
    auto d = dynamic_pointer_cast<derived, default_deleter<derived>>(move(source));
    EXPECT_FALSE(d);
    EXPECT_EQ(d.get(), nullptr);
    EXPECT_EQ(source.get(), raw);
    EXPECT_EQ(source->value, 7);
}

TEST(UniquePtrConversionTest, DynamicCastFromEmpty) {
    unique_ptr<base> empty;
    auto d = dynamic_pointer_cast<derived, default_deleter<derived>>(move(empty));
    EXPECT_FALSE(d);
    EXPECT_EQ(d.get(), nullptr);
    EXPECT_EQ(empty.get(), nullptr);
}

TEST(MakeUniqueTest, NontrivialConstruction) {
    construction_probe_created = 0;
    construction_probe_destroyed = 0;
    construction_probe_throw_at = 0;
    {
        auto p = make_unique<construction_probe>();
        EXPECT_EQ(construction_probe_created, 1);
        EXPECT_EQ(construction_probe_destroyed, 0);
        EXPECT_EQ(p->value, 0);
    }
    EXPECT_EQ(construction_probe_destroyed, 1);
}

TEST(MakeUniqueTest, ThrowingConstructionPropagates) {
    construction_probe_created = 0;
    construction_probe_destroyed = 0;
    construction_probe_throw_at = 1;
    EXPECT_THROW((void) make_unique<construction_probe>(), value_exception);
    EXPECT_EQ(construction_probe_created, 1);
    EXPECT_EQ(construction_probe_destroyed, 0);
    construction_probe_throw_at = 0;
}

TEST(MakeUniqueTest, ArrayNontrivialElementsConstruct) {
    construction_probe_created = 0;
    construction_probe_destroyed = 0;
    construction_probe_throw_at = 0;
    {
        auto p = make_unique<construction_probe[]>(2);
        EXPECT_EQ(construction_probe_created, 2);
        EXPECT_EQ(construction_probe_destroyed, 0);
        EXPECT_EQ(p[0].value, 0);
    }
    EXPECT_EQ(construction_probe_destroyed, 2);
}

TEST(MakeUniqueTest, ArrayThrowingElementDestroysConstructed) {
    construction_probe_created = 0;
    construction_probe_destroyed = 0;
    construction_probe_throw_at = 2;
    EXPECT_THROW((void) make_unique<construction_probe[]>(3), value_exception);
    EXPECT_EQ(construction_probe_created, 2);
    EXPECT_EQ(construction_probe_destroyed, 1);
    construction_probe_throw_at = 0;
}
