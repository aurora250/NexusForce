#include <NeForce/core/memory/standard_allocator.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/memory/weak_ptr.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
#include <helper/memory.hpp>
using namespace test;
using namespace neforce;

namespace {
    int delete_counter = 0;

    struct delete_counter_id {
        int id;
        delete_counter_id(int i = 0) :
        id(i) {}
    };

    void delete_delete_counter(delete_counter_id* p) {
        delete_counter++;
        delete p;
    }

    struct enable_test : enable_shared_from_this<enable_test> {
        int value;
        enable_test(int v = 0) :
        value(v) {}
    };
} // namespace


TEST(PointerCastTest, StaticCast) {
    unique_ptr<derived> d(new derived(100));
    auto b = static_pointer_cast<base, default_deleter<base>>(move(d));
    EXPECT_EQ(b->value, 100);
    EXPECT_EQ(d.get(), nullptr);
}

TEST(PointerCastTest, ConstCast) {
    unique_ptr<const int> p(new int(5));
    auto q = const_pointer_cast<int, default_deleter<int>>(move(p));
    *q = 10;
    EXPECT_EQ(*q, 10);
}

TEST(PointerCastTest, ReinterpretCast) {
    long* raw = new long(0x12345678);
    unique_ptr<long> p(raw);
    auto q = reinterpret_pointer_cast<unsigned long, default_deleter<unsigned long>>(move(p));
    EXPECT_EQ(q.get(), reinterpret_cast<unsigned long*>(raw));
}

TEST(PointerCastTest, DynamicCastSuccess) {
    unique_ptr<base> b(new derived(44));
    auto d = dynamic_pointer_cast<derived, default_deleter<derived>>(move(b));
    EXPECT_NE(d.get(), nullptr);
    EXPECT_EQ(d->value, 44);
}

TEST(PointerCastTest, DynamicCastFail) {
    unique_ptr<base> b(new base(44));
    auto d = dynamic_pointer_cast<derived, default_deleter<derived>>(move(b));
    EXPECT_EQ(d.get(), nullptr);
}

TEST(SharedPtrTest, DefaultConstruct) {
    shared_ptr<int> sp;
    EXPECT_FALSE(sp);
    EXPECT_EQ(sp.use_count(), 0);
    EXPECT_TRUE(sp.unique());
}

TEST(SharedPtrTest, NullptrConstruct) {
    shared_ptr<int> sp(nullptr);
    EXPECT_FALSE(sp);
    EXPECT_EQ(sp.use_count(), 0);
}

TEST(SharedPtrTest, RawPointerConstruct) {
    shared_ptr<int> sp(new int(42));
    EXPECT_TRUE(sp);
    EXPECT_EQ(*sp, 42);
    EXPECT_EQ(sp.use_count(), 1);
    EXPECT_TRUE(sp.unique());
}

TEST(SharedPtrTest, CustomDeleterConstruct) {
    delete_counter = 0;
    {
        shared_ptr<delete_counter_id> sp(new delete_counter_id(1), delete_delete_counter);
        EXPECT_EQ(sp->id, 1);
        EXPECT_EQ(delete_counter, 0);
    }
    EXPECT_EQ(delete_counter, 1);
}

TEST(SharedPtrTest, FromUniquePtr) {
    auto up = make_unique<int>(10);
    int* raw = up.get();
    shared_ptr<int> sp(move(up));
    EXPECT_FALSE(up);
    EXPECT_EQ(sp.get(), raw);
    EXPECT_EQ(*sp, 10);
}

TEST(SharedPtrTest, CopyConstruct) {
    shared_ptr<int> sp1(new int(5));
    shared_ptr<int> sp2(sp1);
    EXPECT_EQ(sp1.get(), sp2.get());
    EXPECT_EQ(sp1.use_count(), 2);
    EXPECT_EQ(sp2.use_count(), 2);
    EXPECT_FALSE(sp1.unique());
}

TEST(SharedPtrTest, CopyAssign) {
    shared_ptr<int> sp1(new int(5));
    shared_ptr<int> sp2;
    sp2 = sp1;
    EXPECT_EQ(sp1.get(), sp2.get());
    EXPECT_EQ(sp1.use_count(), 2);
    sp1 = sp1;
    EXPECT_EQ(sp1.use_count(), 2);
}

TEST(SharedPtrTest, MoveConstruct) {
    shared_ptr<int> sp1(new int(7));
    int* raw = sp1.get();
    shared_ptr<int> sp2(move(sp1));
    EXPECT_FALSE(sp1);
    EXPECT_EQ(sp2.get(), raw);
    EXPECT_EQ(sp2.use_count(), 1);
}

TEST(SharedPtrTest, MoveAssign) {
    shared_ptr<int> sp1(new int(7));
    shared_ptr<int> sp2(new int(8));
    int* raw = sp1.get();
    sp2 = move(sp1);
    EXPECT_FALSE(sp1);
    EXPECT_EQ(sp2.get(), raw);
    EXPECT_EQ(sp2.use_count(), 1);
}

TEST(SharedPtrTest, MoveSelfAssign) {
    shared_ptr<int> sp(new int(9));
    sp = move(sp);
    EXPECT_TRUE(sp);
    EXPECT_EQ(*sp, 9);
}

TEST(SharedPtrTest, ConvertingCopyConstruct) {
    shared_ptr<derived> d(new derived(1, 2));
    shared_ptr<base> b(d);
    EXPECT_EQ(d.get(), b.get());
    EXPECT_EQ(d.use_count(), 2);
}

TEST(SharedPtrTest, ConvertingMoveConstruct) {
    shared_ptr<derived> d(new derived(1, 2));
    derived* raw = d.get();
    shared_ptr<base> b(move(d));
    EXPECT_FALSE(d);
    EXPECT_EQ(b.get(), raw);
    EXPECT_EQ(b.use_count(), 1);
}

TEST(SharedPtrTest, AliasConstructCopy) {
    auto d = make_shared<derived>(10, 20);
    int* alias_ptr = &d->derived_val;
    shared_ptr<int> alias(d, alias_ptr);
    EXPECT_EQ(alias.get(), alias_ptr);
    EXPECT_EQ(d.use_count(), 2);
    EXPECT_EQ(alias.use_count(), 2);
    EXPECT_EQ(*alias, 20);
}

TEST(SharedPtrTest, AliasConstructMove) {
    shared_ptr<derived> d(new derived(10, 20));
    derived* raw = d.get();
    int* alias_ptr = &d->derived_val;
    shared_ptr<int> alias(move(d), alias_ptr);
    EXPECT_FALSE(d);
    EXPECT_EQ(alias.get(), alias_ptr);
    EXPECT_EQ(alias.use_count(), 1);
}

TEST(SharedPtrTest, ResetNoArg) {
    shared_ptr<int> sp(new int(1));
    sp.reset();
    EXPECT_FALSE(sp);
    EXPECT_EQ(sp.use_count(), 0);
}

TEST(SharedPtrTest, ResetWithRaw) {
    shared_ptr<int> sp(new int(1));
    sp.reset(new int(2));
    EXPECT_EQ(*sp, 2);
    EXPECT_EQ(sp.use_count(), 1);
}

TEST(SharedPtrTest, ResetWithDeleter) {
    delete_counter = 0;
    shared_ptr<delete_counter_id> sp;
    sp.reset(new delete_counter_id(3), delete_delete_counter);
    EXPECT_TRUE(sp);
    sp.reset();
    EXPECT_EQ(delete_counter, 1);
}

TEST(SharedPtrTest, UseCountAndUnique) {
    shared_ptr<int> sp1;
    EXPECT_EQ(sp1.use_count(), 0);
    EXPECT_TRUE(sp1.unique());
    sp1.reset(new int(1));
    EXPECT_EQ(sp1.use_count(), 1);
    EXPECT_TRUE(sp1.unique());
    shared_ptr<int> sp2 = sp1;
    EXPECT_EQ(sp1.use_count(), 2);
    EXPECT_FALSE(sp1.unique());
}

TEST(SharedPtrTest, Swap) {
    shared_ptr<int> sp1(new int(1));
    shared_ptr<int> sp2(new int(2));
    int* p1 = sp1.get();
    int* p2 = sp2.get();
    sp1.swap(sp2);
    EXPECT_EQ(sp1.get(), p2);
    EXPECT_EQ(sp2.get(), p1);
    EXPECT_EQ(*sp1, 2);
    EXPECT_EQ(*sp2, 1);
    sp1.swap(sp1);
    EXPECT_EQ(sp1.get(), p2);
    EXPECT_EQ(*sp1, 2);
}

TEST(SharedPtrTest, Dereference) {
    shared_ptr<derived> sp(new derived(3, 4));
    EXPECT_EQ(sp.get()->value, 3);
    EXPECT_EQ(sp->derived_val, 4);
    EXPECT_EQ(sp->value, 3);
}

TEST(SharedPtrTest, BoolConversion) {
    shared_ptr<int> empty;
    shared_ptr<int> full(new int(0));
    if (empty) {
        FAIL() << "empty should be false";
    }
    if (!full) {
        FAIL() << "full should be true";
    }
}

TEST(SharedPtrTest, OwnerEqual) {
    shared_ptr<int> sp1(new int(1));
    shared_ptr<int> sp2(sp1);
    shared_ptr<int> sp3(new int(1));
    EXPECT_TRUE(sp1.owner_equal(sp2));
    EXPECT_FALSE(sp1.owner_equal(sp3));
    EXPECT_TRUE(sp1.owner_equal(sp1));
}

TEST(SharedPtrTest, OwnerBefore) {
    shared_ptr<int> sp1(new int(1));
    shared_ptr<int> sp2(new int(2));
    shared_ptr<int> sp3;
    bool b12 = sp1.owner_before(sp2);
    bool b21 = sp2.owner_before(sp1);
    EXPECT_NE(b12, b21);
    EXPECT_FALSE(sp1.owner_before(sp3));
    EXPECT_TRUE(sp3.owner_before(sp1));
}

TEST(SharedPtrTest, ComparisonOperators) {
    shared_ptr<int> sp1(new int(1));
    shared_ptr<int> sp2(sp1);
    shared_ptr<int> sp3(new int(1));
    shared_ptr<int> sp4;

    EXPECT_TRUE(sp1 == sp2);
    EXPECT_FALSE(sp1 != sp2);
    EXPECT_NE(sp1, sp3);
    EXPECT_FALSE(sp1 == sp3);
    EXPECT_FALSE(sp1 == sp4);
    EXPECT_NE(sp1, sp4);

    EXPECT_EQ(sp1 < sp2, false);
    EXPECT_EQ(sp2 < sp1, false);
    bool b13 = sp1 < sp3;
    bool b31 = sp3 < sp1;
    EXPECT_NE(b13, b31);
    EXPECT_LE(sp1, sp1);
    EXPECT_GE(sp1, sp1);
    EXPECT_FALSE(sp1 < sp4);
    EXPECT_TRUE(sp4 < sp1);
}

TEST(MakeSharedTest, SingleObject) {
    auto sp = make_shared<int>(42);
    EXPECT_EQ(*sp, 42);
    EXPECT_EQ(sp.use_count(), 1);
}

TEST(MakeSharedTest, MultipleArgs) {
    struct complex_type {
        int x;
        double y;
        complex_type(int a, double b) :
        x(a),
        y(b) {}
    };

    auto sp = make_shared<complex_type>(1, 3.14);
    EXPECT_EQ(sp->x, 1);
    EXPECT_DOUBLE_EQ(sp->y, 3.14);
}

TEST(MakeSharedTest, Array) {
    auto sp = make_shared<int[]>(5);
    for (size_t i = 0; i < 5; ++i) {
        sp[i] = static_cast<int>(i * i);
    }
    EXPECT_EQ(sp[0], 0);
    EXPECT_EQ(sp[4], 16);
}

TEST(AllocateSharedTest, Basic) {
    allocator<int> alloc;
    auto sp = allocate_shared<int>(alloc, 33);
    EXPECT_EQ(*sp, 33);
    EXPECT_EQ(sp.use_count(), 1);
}

TEST(EnableSharedFromThisTest, SharedFromThis) {
    auto sp = make_shared<enable_test>(55);
    EXPECT_EQ(sp.use_count(), 1);
    auto sp2 = sp->shared_from_this();
    EXPECT_EQ(sp2.get(), sp.get());
    EXPECT_EQ(sp.use_count(), 2);
}

TEST(EnableSharedFromThisTest, ConstSharedFromThis) {
    auto sp = make_shared<enable_test>(77);
    const auto& csp = sp;
    auto sp2 = csp->shared_from_this();
    EXPECT_EQ(sp2.get(), sp.get());
    EXPECT_EQ(sp.use_count(), 2);
}

TEST(EnableSharedFromThisTest, ThrowIfNotOwned) {
    enable_test et(99);
    EXPECT_THROW(et.shared_from_this(), memory_exception);
    EXPECT_THROW(static_cast<const enable_test&>(et).shared_from_this(), memory_exception);
}

TEST(PointerCastTest, StaticSharedCast) {
    shared_ptr<derived> d(new derived(1, 2));
    shared_ptr<base> b = static_pointer_cast<base>(d);
    EXPECT_EQ(b.get(), static_cast<base*>(d.get()));
    EXPECT_EQ(d.use_count(), 2);
}

TEST(PointerCastTest, ConstSharedCast) {
    shared_ptr<const int> ci(new int(5));
    shared_ptr<int> i = const_pointer_cast<int>(ci);
    EXPECT_EQ(i.get(), ci.get());
    *i = 6;
    EXPECT_EQ(*ci, 6);
}

TEST(PointerCastTest, ReinterpretSharedCast) {
    shared_ptr<int> i(new int(0x41424344));
    shared_ptr<char> c = reinterpret_pointer_cast<char>(i);
    EXPECT_EQ(c.get(), reinterpret_cast<char*>(i.get()));
    EXPECT_EQ(i.use_count(), 2);
}

TEST(PointerCastTest, DynamicSharedCastSuccess) {
    shared_ptr<base> b(new derived(10, 20));
    auto d = dynamic_pointer_cast<derived>(b);
    EXPECT_TRUE(d);
    EXPECT_EQ(d->derived_val, 20);
    EXPECT_EQ(b.use_count(), 2);
}

TEST(PointerCastTest, DynamicSharedCastFailure) {
    shared_ptr<base> b(new base(10));
    auto d = dynamic_pointer_cast<derived>(b);
    EXPECT_FALSE(d);
    EXPECT_EQ(b.use_count(), 1);
}

TEST(AtomicSharedPtrTest, ConstructAndLoad) {
    auto sp = make_shared<int>(100);
    atomic<shared_ptr<int>> atom(sp);
    auto loaded = atom.load();
    EXPECT_EQ(loaded.get(), sp.get());
    EXPECT_EQ(loaded.use_count(), 3);
}

TEST(AtomicSharedPtrTest, Store) {
    auto sp1 = make_shared<int>(10);
    auto sp2 = make_shared<int>(20);
    atomic<shared_ptr<int>> atom(sp1);
    atom.store(sp2);
    auto loaded = atom.load();
    EXPECT_EQ(*loaded, 20);
    EXPECT_EQ(loaded.use_count(), 3);
}

TEST(AtomicSharedPtrTest, Exchange) {
    auto sp1 = make_shared<int>(5);
    auto sp2 = make_shared<int>(8);
    atomic<shared_ptr<int>> atom(sp1);
    auto old = atom.exchange(sp2);
    EXPECT_EQ(*old, 5);
    auto current = atom.load();
    EXPECT_EQ(*current, 8);
}

TEST(AtomicSharedPtrTest, CompareExchangeStrong) {
    auto sp1 = make_shared<int>(1);
    auto sp2 = make_shared<int>(2);
    atomic<shared_ptr<int>> atom(sp1);
    shared_ptr<int> expected = sp1;
    bool result = atom.compare_exchange_strong(expected, sp2);
    EXPECT_TRUE(result);
    EXPECT_EQ(*atom.load(), 2);
    EXPECT_EQ(*expected, 1);
}

TEST(SharedPtrArrayTest, Subscript) {
    auto sp = make_shared<int[]>(3);
    sp[0] = 10;
    sp[1] = 20;
    sp[2] = 30;
    EXPECT_EQ(sp[0], 10);
    EXPECT_EQ(sp[1], 20);
    EXPECT_EQ(sp[2], 30);
}

TEST(SharedPtrExtraTest, ConvertingAssignmentWithExistingOwnerAndCustomReset) {
    shared_ptr<enable_test> first = make_shared<enable_test>(1);
    shared_ptr<enable_test> second = make_shared<enable_test>(2);
    first = second;
    EXPECT_EQ(first.get(), second.get());
    EXPECT_EQ(first.use_count(), 2);
    shared_ptr<enable_test> third = make_shared<enable_test>(3);
    first = move(third);
    EXPECT_FALSE(third);
    EXPECT_EQ(first->value, 3);

    delete_counter = 0;
    {
        shared_ptr<delete_counter_id> sp(new delete_counter_id(1));
        sp.reset(new delete_counter_id(2), delete_delete_counter);
        EXPECT_EQ(delete_counter, 0);
        EXPECT_EQ(sp->id, 2);
        sp.reset();
        EXPECT_EQ(delete_counter, 1);
    }
    EXPECT_EQ(delete_counter, 1);
}

TEST(SharedPtrExtraTest, MakeSharedFailurePathsDeallocateMemory) {
    struct throwing_default {
        throwing_default() { throw value_exception("construction failed"); }
    };
    EXPECT_THROW((void) make_shared<throwing_default>(), memory_exception);
    EXPECT_THROW((void) make_shared<throwing_default[]>(2), memory_exception);
    standard_allocator<throwing_default> allocator;
    EXPECT_THROW((void) allocate_shared<throwing_default>(allocator), memory_exception);
}

TEST(SharedPtrExtraTest, ConstSharedFromThisAndWeakFromThis) {
    auto sp = make_shared<enable_test>(12);
    const shared_ptr<enable_test> const_sp = sp;
    auto from_const = const_sp->shared_from_this();
    EXPECT_EQ(from_const.get(), sp.get());
    EXPECT_EQ(sp.use_count(), 3);
    auto weak_from = sp->weak_from_this();
    EXPECT_EQ(weak_from.lock(), sp);
    weak_from.reset();
    EXPECT_TRUE(weak_from.expired());
}

TEST(AtomicSharedPtrExtraTest, AcquireLoadAndFailedCompareExchange) {
    auto sp = make_shared<int>(5);
    atomic<shared_ptr<int>> atom(sp);
    auto loaded = atom.load(memory_order_acquire);
    EXPECT_EQ(*loaded, 5);
    auto other = make_shared<int>(9);
    shared_ptr<int> expected = other;
    EXPECT_FALSE(atom.compare_exchange_strong(expected, other));
    EXPECT_EQ(*expected, 5);
    EXPECT_EQ(*atom.load(memory_order_acquire), 5);
    shared_ptr<int> desired = make_shared<int>(7);
    EXPECT_TRUE(atom.compare_exchange_strong(expected, desired));
    EXPECT_EQ(*atom.load(memory_order_acquire), 7);
    EXPECT_TRUE(atom.is_lock_free() == false || atom.is_lock_free() == true);
}

TEST(SharedPtrTest, CopyAssignFromEmptyReleasesOwner) {
    auto sp = make_shared<int>(10);
    weak_ptr<int> watcher(sp);
    shared_ptr<int> empty;
    sp = empty;
    EXPECT_FALSE(sp);
    EXPECT_EQ(sp.get(), nullptr);
    EXPECT_EQ(sp.use_count(), 0);
    EXPECT_TRUE(sp.unique());
    EXPECT_TRUE(watcher.expired());
}

TEST(SharedPtrTest, ConvertingCopyConstructFromEmpty) {
    shared_ptr<derived> empty;
    shared_ptr<base> target(empty);
    EXPECT_FALSE(target);
    EXPECT_EQ(target.get(), nullptr);
    EXPECT_EQ(target.use_count(), 0);
}

TEST(SharedPtrTest, AliasConstructFromEmpty) {
    shared_ptr<derived> empty;
    shared_ptr<int> alias(empty, static_cast<int*>(nullptr));
    EXPECT_FALSE(alias);
    EXPECT_EQ(alias.get(), nullptr);
    EXPECT_EQ(alias.use_count(), 0);
}

TEST(SharedPtrTest, ConvertingCopyAssignFromNonEmpty) {
    auto source = make_shared<derived>(1, 2);
    shared_ptr<base> target;
    target = source;
    EXPECT_EQ(target.get(), source.get());
    EXPECT_EQ(target.use_count(), 2);
    EXPECT_EQ(source.use_count(), 2);
    target = source;
    EXPECT_EQ(target.use_count(), 2);
    EXPECT_EQ(source.use_count(), 2);
    EXPECT_EQ(target->value, 1);
}

TEST(SharedPtrTest, ConvertingCopyAssignReplacesExistingOwner) {
    shared_ptr<base> target(new base(5));
    weak_ptr<base> watcher(target);
    auto source = make_shared<derived>(6, 7);
    target = source;
    EXPECT_EQ(target.get(), source.get());
    EXPECT_EQ(target.use_count(), 2);
    EXPECT_EQ(source.use_count(), 2);
    EXPECT_TRUE(watcher.expired());
}

TEST(SharedPtrTest, ConvertingCopyAssignFromEmpty) {
    shared_ptr<base> target(new base(5));
    weak_ptr<base> watcher(target);
    shared_ptr<derived> empty;
    target = empty;
    EXPECT_FALSE(target);
    EXPECT_EQ(target.get(), nullptr);
    EXPECT_EQ(target.use_count(), 0);
    EXPECT_TRUE(watcher.expired());
}

TEST(SharedPtrTest, ConvertingMoveAssignFromNonEmpty) {
    auto source = make_shared<derived>(8, 9);
    derived* raw = source.get();
    shared_ptr<base> target;
    target = move(source);
    EXPECT_FALSE(source);
    EXPECT_EQ(target.get(), raw);
    EXPECT_EQ(target.use_count(), 1);
    EXPECT_EQ(target->value, 8);
}

TEST(SharedPtrTest, ConvertingMoveAssignReplacesExistingOwner) {
    shared_ptr<base> target(new base(5));
    weak_ptr<base> watcher(target);
    auto source = make_shared<derived>(10, 11);
    derived* raw = source.get();
    target = move(source);
    EXPECT_FALSE(source);
    EXPECT_EQ(target.get(), raw);
    EXPECT_EQ(target.use_count(), 1);
    EXPECT_TRUE(watcher.expired());
}

TEST(SharedPtrTest, ConvertingMoveAssignFromEmpty) {
    shared_ptr<base> target(new base(5));
    weak_ptr<base> watcher(target);
    shared_ptr<derived> empty;
    target = move(empty);
    EXPECT_FALSE(target);
    EXPECT_FALSE(empty);
    EXPECT_EQ(target.get(), nullptr);
    EXPECT_EQ(target.use_count(), 0);
    EXPECT_TRUE(watcher.expired());
}

TEST(EnableSharedFromThisTest, ConstObjectSharedFromThisSuccess) {
    auto sp = make_shared<enable_test>(123);
    const enable_test& ref = *sp;
    auto from_const = ref.shared_from_this();
    EXPECT_EQ(from_const.get(), sp.get());
    EXPECT_TRUE(from_const);
    EXPECT_EQ(sp.use_count(), 2);
}

TEST(EnableSharedFromThisTest, NullRawPointerSkipsOwnerBinding) {
    enable_test* null_ptr = nullptr;
    shared_ptr<enable_test> sp(null_ptr);
    EXPECT_FALSE(sp);
    EXPECT_EQ(sp.use_count(), 1);
    shared_ptr<enable_test> reset_target;
    reset_target.reset(null_ptr);
    EXPECT_FALSE(reset_target);
    EXPECT_EQ(reset_target.use_count(), 1);
}

TEST(MakeSharedTest, ArrayOfNontrivialElements) {
    auto sp = make_shared<derived[]>(3);
    sp[1].value = 7;
    sp[1].derived_val = 8;
    sp[2].value = 9;
    EXPECT_EQ(sp[0].value, 0);
    EXPECT_EQ(sp[1].value, 7);
    EXPECT_EQ(sp[1].derived_val, 8);
    EXPECT_EQ(sp[2].value, 9);
}

TEST(AllocateSharedTest, NontrivialConstructionSuccess) {
    struct nontrivial_value {
        int value;
        explicit nontrivial_value(int v) :
        value(v) {}
    };
    standard_allocator<nontrivial_value> allocator;
    auto sp = allocate_shared<nontrivial_value>(allocator, 33);
    EXPECT_EQ(sp->value, 33);
    EXPECT_EQ(sp.use_count(), 1);
}

TEST(AtomicSharedPtrTest, DefaultConstructLoadsEmpty) {
    atomic<shared_ptr<int>> atom;
    auto loaded = atom.load();
    EXPECT_FALSE(loaded);
    EXPECT_EQ(loaded.use_count(), 0);
    shared_ptr<int> converted = atom;
    EXPECT_FALSE(converted);
    EXPECT_EQ(converted.use_count(), 0);
}

TEST(AtomicSharedPtrTest, ExplicitMemoryOrdersAndAssignments) {
    auto first = make_shared<int>(1);
    auto second = make_shared<int>(2);
    auto third = make_shared<int>(3);
    atomic<shared_ptr<int>> atom(first);
    atom.store(second, memory_order_release);
    EXPECT_EQ(first.use_count(), 1);
    auto loaded = atom.load(memory_order_relaxed);
    EXPECT_EQ(*loaded, 2);
    EXPECT_EQ(second.use_count(), 3);

    atom = third;
    EXPECT_EQ(second.use_count(), 2);
    auto exchanged = atom.exchange(first, memory_order_acq_rel);
    EXPECT_EQ(*exchanged, 3);
    auto current = atom.load(memory_order_acquire);
    EXPECT_EQ(*current, 1);
    EXPECT_EQ(first.use_count(), 3);
    current.reset();
    atom = nullptr;
    EXPECT_FALSE(atom.load());
    EXPECT_EQ(first.use_count(), 1);
}

TEST(AtomicSharedPtrTest, CompareExchangeSamePointerDifferentOwnerFails) {
    auto holder = make_shared<int>(5);
    shared_ptr<int> null_alias(holder, static_cast<int*>(nullptr));
    atomic<shared_ptr<int>> atom(move(null_alias));
    shared_ptr<int> expected;
    shared_ptr<int> desired;
    EXPECT_FALSE(atom.compare_exchange_strong(expected, desired));
    EXPECT_EQ(expected.get(), nullptr);
    EXPECT_EQ(expected.use_count(), 3);
    EXPECT_EQ(holder.use_count(), 3);
}

TEST(AtomicSharedPtrTest, ContendedLoadsPreserveOwner) {
    auto owner = make_shared<int>(77);
    atomic<shared_ptr<int>> atom(owner);
    atomic<bool> failed{false};
    auto worker = [&atom, &failed] {
        for (int i = 0; i < 20000; ++i) {
            auto loaded = atom.load(memory_order_acquire);
            if (!loaded || *loaded != 77) {
                failed.store(true, memory_order_relaxed);
            }
        }
    };
    thread t1(worker);
    thread t2(worker);
    thread t3(worker);
    thread t4(worker);
    t1.join();
    t2.join();
    t3.join();
    t4.join();
    EXPECT_FALSE(failed.load(memory_order_relaxed));
    EXPECT_EQ(owner.use_count(), 2);
    auto loaded = atom.load();
    EXPECT_EQ(*loaded, 77);
}

TEST(PointerCastTest, DynamicSharedCastFromEmpty) {
    shared_ptr<base> empty;
    auto d = dynamic_pointer_cast<derived>(empty);
    EXPECT_FALSE(d);
    EXPECT_EQ(d.get(), nullptr);
    EXPECT_EQ(d.use_count(), 0);
}
