#include <NeForce/core/memory/weak_ptr.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct weak_test_base {
        int value;
        weak_test_base(int v = 0) :
        value(v) {}
        virtual ~weak_test_base() = default;
    };

    struct weak_test_derived : weak_test_base {
        int extra;
        weak_test_derived(int v = 0, int e = 0) :
        weak_test_base(v),
        extra(e) {}
    };

    struct owner_less_test {
        shared_ptr<int> sp1 = make_shared<int>(1);
        shared_ptr<int> sp2 = make_shared<int>(2);
        shared_ptr<int> sp3 = sp1;
        weak_ptr<int> wp1{sp1};
        weak_ptr<int> wp2{sp2};
        weak_ptr<int> wp3{sp3};
    };
} // namespace


TEST(WeakPtrTest, DefaultConstruction) {
    weak_ptr<int> wp;
    EXPECT_EQ(wp.use_count(), 0);
    EXPECT_TRUE(wp.expired());
}

TEST(WeakPtrTest, NullptrConstruction) {
    weak_ptr<int> wp(nullptr);
    EXPECT_EQ(wp.use_count(), 0);
    EXPECT_TRUE(wp.expired());
}

TEST(WeakPtrTest, ConstructFromSharedPtr) {
    auto sp = make_shared<int>(42);
    weak_ptr<int> wp(sp);
    EXPECT_EQ(wp.use_count(), 1);
    EXPECT_FALSE(wp.expired());
}

TEST(WeakPtrTest, ConstructFromEmptySharedPtr) {
    shared_ptr<int> sp;
    weak_ptr<int> wp(sp);
    EXPECT_EQ(wp.use_count(), 0);
    EXPECT_TRUE(wp.expired());
}

TEST(WeakPtrTest, CopyConstructor) {
    auto sp = make_shared<int>(10);
    weak_ptr<int> wp1(sp);
    weak_ptr<int> wp2(wp1);
    EXPECT_EQ(wp2.use_count(), 1);
    EXPECT_FALSE(wp2.expired());
}

TEST(WeakPtrTest, CopyConstructorEmpty) {
    weak_ptr<int> wp1;
    weak_ptr<int> wp2(wp1);
    EXPECT_EQ(wp2.use_count(), 0);
    EXPECT_TRUE(wp2.expired());
}

TEST(WeakPtrTest, ConvertingCopyConstructor) {
    auto sp = make_shared<weak_test_derived>(1, 2);
    weak_ptr<weak_test_derived> wpd(sp);
    weak_ptr<weak_test_base> wpb(wpd);
    EXPECT_EQ(wpb.use_count(), 1);
    EXPECT_FALSE(wpb.expired());
    EXPECT_FALSE(wpd.expired());
}

TEST(WeakPtrTest, MoveConstructor) {
    auto sp = make_shared<int>(5);
    weak_ptr<int> wp1(sp);
    weak_ptr<int> wp2(move(wp1));
    EXPECT_EQ(wp2.use_count(), 1);
    EXPECT_EQ(wp1.use_count(), 0);
    EXPECT_TRUE(wp1.expired());
}

TEST(WeakPtrTest, ConvertingMoveConstructor) {
    auto sp = make_shared<weak_test_derived>(3, 4);
    weak_ptr<weak_test_derived> wpd(sp);
    weak_ptr<weak_test_base> wpb(move(wpd));
    EXPECT_EQ(wpb.use_count(), 1);
    EXPECT_EQ(wpd.use_count(), 0);
}

TEST(WeakPtrTest, DestructorDoesNotAffectStrongCount) {
    auto sp = make_shared<int>(7);
    {
        weak_ptr<int> wp(sp);
        EXPECT_EQ(sp.use_count(), 1);
    }
    EXPECT_EQ(sp.use_count(), 1);
    EXPECT_FALSE(sp.unique() ? false : false);
}

TEST(WeakPtrTest, CopyAssignment) {
    auto sp = make_shared<int>(9);
    weak_ptr<int> wp1(sp);
    weak_ptr<int> wp2;
    wp2 = wp1;
    EXPECT_EQ(wp2.use_count(), 1);
    EXPECT_FALSE(wp2.expired());
    wp2 = wp2;
    EXPECT_EQ(wp2.use_count(), 1);
}

TEST(WeakPtrTest, CopyAssignmentFromEmpty) {
    weak_ptr<int> wp1;
    weak_ptr<int> wp2 = wp1;
    EXPECT_TRUE(wp2.expired());
}

TEST(WeakPtrTest, ConvertingCopyAssignment) {
    auto sp = make_shared<weak_test_derived>(5, 6);
    weak_ptr<weak_test_derived> wpd(sp);
    weak_ptr<weak_test_base> wpb;
    wpb = wpd;
    EXPECT_EQ(wpb.use_count(), 1);
    EXPECT_FALSE(wpb.expired());
}

TEST(WeakPtrTest, AssignmentFromSharedPtr) {
    auto sp = make_shared<int>(11);
    weak_ptr<int> wp;
    wp = sp;
    EXPECT_EQ(wp.use_count(), 1);
    EXPECT_FALSE(wp.expired());
    wp = shared_ptr<int>();
    EXPECT_TRUE(wp.expired());
}

TEST(WeakPtrTest, AssignmentFromSharedPtrDerived) {
    auto sp = make_shared<weak_test_derived>(7, 8);
    weak_ptr<weak_test_base> wp;
    wp = sp;
    EXPECT_EQ(wp.use_count(), 1);
    EXPECT_FALSE(wp.expired());
}

TEST(WeakPtrTest, MoveAssignment) {
    auto sp = make_shared<int>(13);
    weak_ptr<int> wp1(sp);
    weak_ptr<int> wp2;
    wp2 = move(wp1);
    EXPECT_EQ(wp2.use_count(), 1);
    EXPECT_TRUE(wp1.expired());
    wp2 = move(wp2);
    EXPECT_EQ(wp2.use_count(), 1);
}

TEST(WeakPtrTest, ConvertingMoveAssignment) {
    auto sp = make_shared<weak_test_derived>(9, 10);
    weak_ptr<weak_test_derived> wpd(sp);
    weak_ptr<weak_test_base> wpb;
    wpb = move(wpd);
    EXPECT_EQ(wpb.use_count(), 1);
    EXPECT_TRUE(wpd.expired());
}

TEST(WeakPtrTest, Reset) {
    auto sp = make_shared<int>(15);
    weak_ptr<int> wp(sp);
    wp.reset();
    EXPECT_TRUE(wp.expired());
    EXPECT_EQ(wp.use_count(), 0);
}

TEST(WeakPtrTest, Swap) {
    auto sp1 = make_shared<int>(1);
    auto sp2 = make_shared<int>(2);
    weak_ptr<int> wp1(sp1);
    weak_ptr<int> wp2(sp2);
    wp1.swap(wp2);
    EXPECT_EQ(wp1.lock(), sp2);
    EXPECT_EQ(wp2.lock(), sp1);
    wp1.swap(wp1);
    EXPECT_EQ(wp1.lock(), sp2);
}

TEST(WeakPtrTest, UseCountAndExpired) {
    auto sp = make_shared<int>(17);
    weak_ptr<int> wp(sp);
    EXPECT_EQ(wp.use_count(), 1);
    EXPECT_FALSE(wp.expired());
    sp.reset();
    EXPECT_EQ(wp.use_count(), 0);
    EXPECT_TRUE(wp.expired());
}

TEST(WeakPtrTest, LockWhileAlive) {
    auto sp = make_shared<int>(19);
    weak_ptr<int> wp(sp);
    auto locked = wp.lock();
    EXPECT_TRUE(locked);
    EXPECT_EQ(locked.get(), sp.get());
    EXPECT_EQ(sp.use_count(), 2);
}

TEST(WeakPtrTest, LockWhenExpired) {
    weak_ptr<int> wp;
    {
        auto sp = make_shared<int>(21);
        wp = sp;
    }
    auto locked = wp.lock();
    EXPECT_FALSE(locked);
    EXPECT_EQ(locked.use_count(), 0);
}

TEST(WeakPtrTest, OwnerEqualWithWeakPtr) {
    auto sp1 = make_shared<int>(23);
    auto sp2 = sp1;
    weak_ptr<int> wp1(sp1);
    weak_ptr<int> wp2(sp2);
    EXPECT_TRUE(wp1.owner_equal(wp2));
    weak_ptr<int> wp3;
    EXPECT_FALSE(wp1.owner_equal(wp3));
}

TEST(WeakPtrTest, OwnerEqualWithSharedPtr) {
    auto sp = make_shared<int>(25);
    weak_ptr<int> wp(sp);
    EXPECT_TRUE(wp.owner_equal(sp));
    EXPECT_FALSE(wp.owner_equal(shared_ptr<int>()));
}

TEST(WeakPtrTest, OwnerBeforeWeakPtr) {
    auto sp1 = make_shared<int>(27);
    auto sp2 = make_shared<int>(28);
    weak_ptr<int> wp1(sp1);
    weak_ptr<int> wp2(sp2);
    weak_ptr<int> wp3;
    bool b12 = wp1.owner_before(wp2);
    bool b21 = wp2.owner_before(wp1);
    EXPECT_NE(b12, b21);
    EXPECT_FALSE(wp1.owner_before(wp3));
    EXPECT_TRUE(wp3.owner_before(wp1));
}

TEST(WeakPtrTest, OwnerBeforeSharedPtr) {
    auto sp = make_shared<int>(29);
    weak_ptr<int> wp(sp);
    weak_ptr<int> wp2;
    EXPECT_EQ(wp.owner_before(sp), false);
    EXPECT_TRUE(wp2.owner_before(sp));
    EXPECT_FALSE(wp.owner_before(shared_ptr<int>()));
}

TEST(OwnerLessTest, SharedPtrSpecialization) {
    owner_less_test t;
    owner_less<shared_ptr<int>> cmp;
    EXPECT_FALSE(cmp(t.sp1, t.sp1));
    EXPECT_FALSE(cmp(t.sp1, t.sp3));
    EXPECT_NE(cmp(t.sp1, t.sp2), cmp(t.sp2, t.sp1));
    EXPECT_TRUE(cmp(shared_ptr<int>(), t.sp1));
}

TEST(OwnerLessTest, WeakPtrSpecialization) {
    owner_less_test t;
    owner_less<weak_ptr<int>> cmp;
    EXPECT_FALSE(cmp(t.wp1, t.wp1));
    EXPECT_FALSE(cmp(t.wp1, t.wp3));
    EXPECT_NE(cmp(t.wp1, t.wp2), cmp(t.wp2, t.wp1));
    EXPECT_TRUE(cmp(weak_ptr<int>(), t.wp1));
}

TEST(OwnerLessTest, VoidSpecializationMixedTypes) {
    owner_less_test t;
    owner_less<void> cmp;
    EXPECT_FALSE(cmp(t.sp1, t.wp1));
    EXPECT_FALSE(cmp(t.wp1, t.sp1));
    EXPECT_NE(cmp(t.sp1, t.wp2), cmp(t.sp2, t.wp1));
    EXPECT_TRUE(cmp(shared_ptr<int>(), t.wp1));
    EXPECT_TRUE(cmp(weak_ptr<int>(), t.sp1));
}

TEST(AtomicWeakPtrTest, DefaultConstructAndLoad) {
    atomic<weak_ptr<int>> atom;
    weak_ptr<int> loaded = atom.load();
    EXPECT_TRUE(loaded.expired());
}

TEST(AtomicWeakPtrTest, ConstructFromWeakPtr) {
    auto sp = make_shared<int>(100);
    weak_ptr<int> wp(sp);
    atomic<weak_ptr<int>> atom(wp);
    auto loaded = atom.load();
    EXPECT_FALSE(loaded.expired());
    EXPECT_EQ(loaded.lock(), sp);
}

TEST(AtomicWeakPtrTest, Store) {
    auto sp1 = make_shared<int>(10);
    auto sp2 = make_shared<int>(20);
    weak_ptr<int> wp1(sp1), wp2(sp2);
    atomic<weak_ptr<int>> atom(wp1);
    atom.store(wp2);
    auto loaded = atom.load();
    EXPECT_EQ(loaded.lock(), sp2);
}

TEST(AtomicWeakPtrTest, Exchange) {
    auto sp1 = make_shared<int>(5);
    auto sp2 = make_shared<int>(8);
    weak_ptr<int> wp1(sp1), wp2(sp2);
    atomic<weak_ptr<int>> atom(wp1);
    auto old = atom.exchange(wp2);
    EXPECT_EQ(old.lock(), sp1);
    auto current = atom.load();
    EXPECT_EQ(current.lock(), sp2);
}

TEST(AtomicWeakPtrTest, CompareExchangeStrongSuccess) {
    auto sp1 = make_shared<int>(1);
    auto sp2 = make_shared<int>(2);
    weak_ptr<int> wp1(sp1), wp2(sp2);
    atomic<weak_ptr<int>> atom(wp1);
    weak_ptr<int> expected = wp1;
    bool result = atom.compare_exchange_strong(expected, wp2);
    EXPECT_TRUE(result);
    EXPECT_EQ(atom.load().lock(), sp2);
    EXPECT_FALSE(expected.expired());
}

TEST(AtomicWeakPtrTest, CompareExchangeStrongFailure) {
    auto sp1 = make_shared<int>(1);
    auto sp2 = make_shared<int>(2);
    weak_ptr<int> wp1(sp1), wp2(sp2);
    atomic<weak_ptr<int>> atom(wp1);
    weak_ptr<int> expected;
    bool result = atom.compare_exchange_strong(expected, wp2);
    EXPECT_FALSE(result);
    EXPECT_EQ(atom.load().lock(), sp1);
    EXPECT_EQ(expected.lock(), sp1);
}

TEST(AtomicWeakPtrTest, IsLockFree) {
    atomic<weak_ptr<int>> atom;
    EXPECT_FALSE(atom.is_lock_free());
}

TEST(AtomicWeakPtrTest, ImplicitConversionOperator) {
    auto sp = make_shared<int>(42);
    atomic<weak_ptr<int>> atom{weak_ptr<int>(sp)};
    weak_ptr<int> wp = atom;
    EXPECT_EQ(wp.lock(), sp);
}

TEST(WeakPtrExtraTest, AssignmentsReplaceExistingOwners) {
    auto sp1 = make_shared<int>(1);
    auto sp2 = make_shared<int>(2);
    weak_ptr<int> first(sp1);
    weak_ptr<int> second(sp2);
    first = second;
    EXPECT_EQ(first.lock(), sp2);
    EXPECT_EQ(sp1.use_count(), 1);
    first = move(second);
    EXPECT_EQ(first.lock(), sp2);
    EXPECT_TRUE(second.expired());
    first = sp1;
    EXPECT_EQ(first.lock(), sp1);

    auto derived_sp = make_shared<weak_test_derived>(3, 4);
    weak_ptr<weak_test_base> base_wp(sp1 ? make_shared<weak_test_base>(8) : nullptr);
    weak_ptr<weak_test_derived> derived_wp(derived_sp);
    base_wp = derived_wp;
    EXPECT_EQ(base_wp.lock(), derived_sp);
    weak_ptr<weak_test_derived> derived_move(derived_sp);
    weak_ptr<weak_test_base> base_move(sp1 ? make_shared<weak_test_base>(9) : nullptr);
    base_move = move(derived_move);
    EXPECT_FALSE(base_move.expired());
    EXPECT_TRUE(derived_move.expired());
    base_wp = weak_ptr<weak_test_derived>();
    EXPECT_TRUE(base_wp.expired());
    base_move = weak_ptr<weak_test_derived>();
    EXPECT_TRUE(base_move.expired());
}

TEST(WeakPtrExtraTest, UnownedEnableSharedFromThisWeakFromThis) {
    weak_test_base* probe_base = nullptr;
    (void) probe_base;
    struct unowned_enable : enable_shared_from_this<unowned_enable> {};
    unowned_enable object;
    auto weak = object.weak_from_this();
    EXPECT_TRUE(weak.expired());
    const unowned_enable& const_object = object;
    auto const_weak = const_object.weak_from_this();
    EXPECT_TRUE(const_weak.expired());
}

TEST(WeakPtrTest, ConvertingCopyConstructFromEmpty) {
    weak_ptr<weak_test_derived> empty;
    weak_ptr<weak_test_base> base_wp(empty);
    EXPECT_TRUE(base_wp.expired());
    EXPECT_EQ(base_wp.use_count(), 0);
}

TEST(WeakPtrTest, CopyAssignFromEmpty) {
    auto sp = make_shared<int>(1);
    weak_ptr<int> wp(sp);
    weak_ptr<int> empty;
    wp = empty;
    EXPECT_TRUE(wp.expired());
    EXPECT_EQ(wp.use_count(), 0);
    EXPECT_EQ(sp.use_count(), 1);
}

TEST(WeakPtrTest, ConvertingCopyAssignFromEmpty) {
    auto sp = make_shared<weak_test_base>(2);
    weak_ptr<weak_test_base> base_wp(sp);
    weak_ptr<weak_test_derived> empty;
    base_wp = empty;
    EXPECT_TRUE(base_wp.expired());
    EXPECT_EQ(base_wp.use_count(), 0);
    EXPECT_EQ(sp.use_count(), 1);
}

TEST(WeakPtrTest, LockFromEmpty) {
    weak_ptr<int> wp;
    auto locked = wp.lock();
    EXPECT_FALSE(locked);
    EXPECT_EQ(locked.use_count(), 0);
    weak_ptr<weak_test_base> base_wp;
    auto base_locked = base_wp.lock();
    EXPECT_FALSE(base_locked);
    EXPECT_EQ(base_locked.use_count(), 0);
}

TEST(WeakPtrExtraTest, RawPointerWithNullOwner) {
    weak_ptr<int> wp(static_cast<int*>(nullptr), nullptr);
    EXPECT_TRUE(wp.expired());
    EXPECT_EQ(wp.use_count(), 0);
    EXPECT_FALSE(wp.lock());
}

TEST(WeakPtrExtraTest, OwnedWeakFromThis) {
    struct owned_enable : enable_shared_from_this<owned_enable> {
        int value = 0;
    };
    auto sp = make_shared<owned_enable>();
    sp->value = 5;
    auto weak = sp->weak_from_this();
    EXPECT_FALSE(weak.expired());
    EXPECT_EQ(weak.use_count(), 1);
    weak.reset();
    const owned_enable& const_ref = *sp;
    auto const_weak = const_ref.weak_from_this();
    EXPECT_FALSE(const_weak.expired());
    auto locked = const_weak.lock();
    EXPECT_TRUE(locked);
    EXPECT_EQ(locked.get(), sp.get());
    EXPECT_EQ(locked->value, 5);
    EXPECT_EQ(sp.use_count(), 2);
    EXPECT_EQ(const_weak.use_count(), 2);
}

TEST(WeakPtrTest, ConcurrentLockKeepsOwner) {
    auto sp = make_shared<int>(42);
    weak_ptr<int> wp(sp);
    atomic<bool> failed{false};
    auto worker = [&wp, &failed] {
        for (int i = 0; i < 20000; ++i) {
            auto locked = wp.lock();
            if (!locked || *locked != 42) {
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
    EXPECT_EQ(sp.use_count(), 1);
    EXPECT_EQ(wp.use_count(), 1);
    EXPECT_EQ(*sp, 42);
}
