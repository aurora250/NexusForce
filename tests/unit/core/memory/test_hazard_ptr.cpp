#include <NeForce/core/memory/hazard_ptr.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/duration.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct test_obj : hazard_pointer_obj_base {
        atomic<bool>* destroyed;
        explicit test_obj(atomic<bool>* d) :
        destroyed(d) {}
        ~test_obj() override {
            if (destroyed) {
                destroyed->store(true);
            }
        }
        void destroy() override {}
        void* get_ptr() const override { return const_cast<test_obj*>(this); }
    };
} // namespace


TEST(HazardPointerRecord, AcquireRelease) {
    hazard_pointer_record rec;
    EXPECT_TRUE(rec.try_acquire());
    EXPECT_FALSE(rec.try_acquire());
    rec.release();
    EXPECT_TRUE(rec.try_acquire());
    rec.release();
}

TEST(HazardPointerRecord, ProtectAndGet) {
    hazard_pointer_record rec;
    int x = 42;
    rec.protect(&x);
    EXPECT_EQ(rec.get_protected(), &x);
    rec.release();
}

TEST(HazardPointerDomain, AcquireRecord) {
    hazard_pointer_domain domain;
    auto* rec1 = domain.acquire_record();
    EXPECT_NE(rec1, nullptr);
    EXPECT_TRUE(rec1->active.load());
    auto* rec2 = domain.acquire_record();
    EXPECT_NE(rec2, nullptr);
    EXPECT_NE(rec1, rec2);
    rec1->release();
    rec2->release();
}

TEST(HazardPointerDomain, DefaultDomain) {
    auto& domain = hazard_pointer_domain::default_domain();
    auto* rec = domain.acquire_record();
    EXPECT_NE(rec, nullptr);
    rec->release();
}

TEST(HazardPointer, BasicLifecycle) {
    hazard_pointer_domain domain;
    int deleted = 0;
    atomic<int*> source{new int(12)};
    {
        hazard_pointer hp(domain);
        auto* protected_value = hp.protect(source);
        auto* retired = source.exchange(nullptr);
        EXPECT_EQ(protected_value, retired);
        domain.retire(retired, [&deleted](int* value) {
            ++deleted;
            delete value;
        });
        domain.reclaim();
        EXPECT_EQ(deleted, 0);
    }
    domain.reclaim();
    EXPECT_EQ(deleted, 1);
    domain.reclaim();
    EXPECT_EQ(deleted, 1);
}

TEST(HazardPointer, MoveAssignment) {
    hazard_pointer_domain domain;
    hazard_pointer hp1(domain);
    hazard_pointer hp2;
    hp2 = move(hp1);
    EXPECT_FALSE(static_cast<bool>(hp1));
    EXPECT_TRUE(static_cast<bool>(hp2));
}

TEST(HazardPointer, ProtectNullSrc) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    atomic<int*> src{nullptr};
    int* p = hp.protect(src);
    EXPECT_EQ(p, nullptr);
}

TEST(HazardPointer, ProtectValid) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int val = 10;
    atomic<int*> src{&val};
    int* p = hp.protect(src);
    EXPECT_EQ(p, &val);
}

TEST(HazardPointer, ProtectABA) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    atomic<int*> src{nullptr};
    int a = 1, b = 2;
    src.store(&a);
    thread t([&]() { src.store(&b); });
    int* p = hp.protect(src);
    EXPECT_TRUE(p == &a || p == &b);
    t.join();
}

TEST(HazardPointer, TryProtect) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int val = 20;
    atomic<int*> src{&val};
    int* ptr = nullptr;
    bool ok = hp.try_protect(ptr, src);
    EXPECT_TRUE(ok);
    EXPECT_EQ(ptr, &val);
}

TEST(HazardPointer, TryProtectChanged) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int a = 1, b = 2;
    atomic<int*> src{&a};
    thread t([&]() { src.store(&b); });
    int* ptr = nullptr;
    hp.try_protect(ptr, src);
    t.join();
    EXPECT_TRUE(ptr != nullptr);
}

TEST(HazardPointer, ResetProtection) {
    hazard_pointer_domain domain;
    hazard_pointer hp(domain);
    int val = 5;
    atomic<int*> src{&val};
    hp.protect(src);
    hp.reset_protection();
}

TEST(HazardPointerHolder, ProtectAndAccess) {
    hazard_pointer_domain domain;
    hazard_pointer_holder<int> holder(domain);
    int val = 30;
    atomic<int*> src{&val};
    int* p = holder.protect(src);
    EXPECT_EQ(holder.get(), &val);
    EXPECT_EQ(*holder, 30);
    EXPECT_EQ(holder.operator->(), &val);
    EXPECT_TRUE(static_cast<bool>(holder));
}

TEST(HazardPointerHolder, Reset) {
    hazard_pointer_domain domain;
    hazard_pointer_holder<int> holder(domain);
    int val = 40;
    atomic<int*> src{&val};
    holder.protect(src);
    holder.reset();
    EXPECT_EQ(holder.get(), nullptr);
    EXPECT_FALSE(static_cast<bool>(holder));
}

TEST(HazardPointerDomain, RetireAndReclaim) {
    hazard_pointer_domain domain;
    atomic<bool> destroyed{false};
    auto* obj = new test_obj(&destroyed);
    domain.retire(obj);
    domain.reclaim();
    EXPECT_TRUE(destroyed.load());
}

TEST(HazardPointerDomain, RetireRespectsProtected) {
    hazard_pointer_domain domain;
    atomic<bool> destroyed{false};
    auto* obj = new test_obj(&destroyed);
    atomic<test_obj*> src{obj};
    hazard_pointer hp(domain);
    hp.protect(src);
    domain.retire(obj);
    domain.reclaim();
    EXPECT_FALSE(destroyed.load());
    hp.reset_protection();
    domain.reclaim();
    EXPECT_TRUE(destroyed.load());
}

TEST(HazardPointerDomain, ThresholdReclaim) {
    hazard_pointer_domain domain;
    vector<test_obj*> objs;
    atomic<int> destroyCount{0};
    for (int i = 0; i < 105; ++i) {
        auto* obj = new test_obj(nullptr);
        obj->destroyed = nullptr;
        domain.retire(obj);
    }
    domain.reclaim();
}

TEST(HazardPointer, MultiThreadProtect) {
    hazard_pointer_domain domain;
    atomic<test_obj*> src{nullptr};
    atomic<bool> destroyed{false};
    test_obj* obj = new test_obj(&destroyed);
    src.store(obj);
    vector<thread> threads;
    atomic<int> readers{0};
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&]() {
            hazard_pointer hp(domain);
            test_obj* p = hp.protect(src);
            if (p) {
                readers.fetch_add(1);
                this_thread::sleep_for(milliseconds(10));
            }
        });
    }
    this_thread::sleep_for(milliseconds(5));
    domain.retire(obj);
    src.store(nullptr);
    domain.reclaim();
    domain.reclaim();
    for (auto& t: threads) {
        t.join();
    }
    domain.reclaim();
    EXPECT_TRUE(destroyed.load());
}

TEST(HazardPointer, MakeHazardPointer) {
    auto hp = make_hazard_pointer();
    EXPECT_TRUE(static_cast<bool>(hp));
}

TEST(HazardPointerDomain, DestructorCleansRecords) {
    auto* domain = new hazard_pointer_domain();
    domain->acquire_record();
    delete domain;
}

TEST(HazardPointerRetireList, ClearAndMoveSemantics) {
    atomic<bool> destroyed{false};
    retire_list list;
    list.add(new test_obj(&destroyed));
    EXPECT_EQ(list.count, 1u);
    retire_list moved(move(list));
    EXPECT_EQ(list.count, 0u);
    EXPECT_EQ(moved.count, 1u);
    moved.clear();
    EXPECT_EQ(moved.count, 0u);
    EXPECT_TRUE(destroyed.load());

    atomic<bool> other_destroyed{false};
    retire_list target;
    retire_list source;
    source.add(new test_obj(&other_destroyed));
    target = move(source);
    EXPECT_EQ(target.count, 1u);
    EXPECT_EQ(source.count, 0u);
    target = move(target);
    EXPECT_EQ(target.count, 1u);
    target.clear();
    EXPECT_TRUE(other_destroyed.load());
}

TEST(HazardPointer, DefaultMovedFromAndSelfAssignment) {
    hazard_pointer empty;
    EXPECT_FALSE(static_cast<bool>(empty));
    atomic<int*> source{nullptr};
    int value = 1;
    source.store(&value);
    EXPECT_EQ(empty.protect(source), nullptr);
    int* protected_ptr = nullptr;
    EXPECT_FALSE(empty.try_protect(protected_ptr, source));
    EXPECT_EQ(protected_ptr, nullptr);

    hazard_pointer_domain domain;
    hazard_pointer first(domain);
    ASSERT_TRUE(static_cast<bool>(first));
    first.protect(source);
    hazard_pointer second(domain);
    second.protect(source);
    second = move(first);
    EXPECT_TRUE(static_cast<bool>(second));
    EXPECT_FALSE(static_cast<bool>(first));
    second = move(second);
    EXPECT_TRUE(static_cast<bool>(second));

    hazard_pointer third(domain);
    third.protect(source);
    third.swap(second);
    EXPECT_TRUE(static_cast<bool>(third));
    EXPECT_TRUE(static_cast<bool>(second));
}

TEST(HazardPointerDomain, ReclaimWithEmptyActiveRecordAndNullRetire) {
    hazard_pointer_domain domain;
    auto* rec = domain.acquire_record();
    ASSERT_NE(rec, nullptr);
    EXPECT_EQ(rec->get_protected(), nullptr);
    domain.reclaim();
    rec->release();
    auto* reused = domain.acquire_record();
    EXPECT_EQ(reused, rec);
    reused->release();
    domain.retire(static_cast<test_obj*>(nullptr));
    domain.reclaim();
}

TEST(HazardPointerHolder, DefaultHolderAndNullProtect) {
    hazard_pointer_holder<int> holder;
    EXPECT_EQ(holder.get(), nullptr);
    EXPECT_FALSE(static_cast<bool>(holder));
    holder.reset();
    hazard_pointer_domain domain;
    hazard_pointer_holder<int> domain_holder(domain);
    atomic<int*> src{nullptr};
    EXPECT_EQ(domain_holder.protect(src), nullptr);
    EXPECT_FALSE(static_cast<bool>(domain_holder));
}

TEST(HazardPointerDomain, RetireAtExactThresholdReclaimsImmediately) {
    hazard_pointer_domain domain;
    domain.reclaim();
    atomic<int> destroyed{0};
    auto deleter = [&destroyed](test_obj* obj) {
        destroyed.fetch_add(1);
        delete obj;
    };
    for (int i = 0; i < 99; ++i) {
        domain.retire(new test_obj(nullptr), deleter);
    }
    EXPECT_EQ(destroyed.load(), 0);
    domain.retire(new test_obj(nullptr), deleter);
    EXPECT_EQ(destroyed.load(), 100);
    domain.reclaim();
}
