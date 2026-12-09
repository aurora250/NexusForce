#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct counting_alloc_state {
        size_t allocations{0};
        size_t deallocations{0};

        void reset() noexcept {
            allocations = 0;
            deallocations = 0;
        }

        NEFORCE_NODISCARD size_t live() const noexcept { return allocations - deallocations; }
    };

    counting_alloc_state& counting_state() {
        static counting_alloc_state state;
        return state;
    }

    template <typename T>
    class counting_allocator {
    public:
        using value_type = T;
        using pointer = T*;
        using const_pointer = const T*;
        using reference = T&;
        using const_reference = const T&;
        using size_type = size_t;
        using difference_type = ptrdiff_t;

        template <typename U>
        struct rebind {
            using other = counting_allocator<U>;
        };

        counting_allocator() noexcept = default;
        ~counting_allocator() = default;
        counting_allocator(const counting_allocator&) noexcept = default;
        counting_allocator& operator=(const counting_allocator&) noexcept = default;

        template <typename U>
        counting_allocator(const counting_allocator<U>&) noexcept {}

        NEFORCE_NODISCARD pointer allocate(const size_type count) {
            counting_state().allocations += count;
            return static_cast<pointer>(::operator new(count * sizeof(T)));
        }

        void deallocate(pointer ptr, const size_type count) noexcept {
            counting_state().deallocations += count;
            ::operator delete(ptr);
        }
    };

    template <typename T, typename U>
    NEFORCE_NODISCARD bool operator==(const counting_allocator<T>&, const counting_allocator<U>&) noexcept {
        return true;
    }

    template <typename T, typename U>
    NEFORCE_NODISCARD bool operator!=(const counting_allocator<T>&, const counting_allocator<U>&) noexcept {
        return false;
    }

    template <typename Key, typename T>
    using counting_flat_map = flat_unordered_map<Key, T, hash<Key>, equal_to<Key>, counting_allocator<pair<Key, T>>>;
} // namespace


class FlatUnorderedMapTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(FlatUnorderedMapTest, DefaultConstructor) {
    flat_unordered_map<int, string> m;
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.size(), 0);
    EXPECT_EQ(m.capacity(), 0);
}

TEST_F(FlatUnorderedMapTest, ConstructorWithCapacity) {
    flat_unordered_map<int, string> m(50);
    EXPECT_GE(m.capacity(), 16);
}

TEST_F(FlatUnorderedMapTest, ConstructorWithCapacityAndHash) {
    hash<int> hf;
    flat_unordered_map<int, string> m(30, hf);
    EXPECT_GE(m.capacity(), 16);
}

TEST_F(FlatUnorderedMapTest, ConstructorWithCapacityHashAndEqual) {
    hash<int> hf;
    equal_to<int> eql;
    flat_unordered_map<int, string> m(20, hf, eql);
    EXPECT_GE(m.capacity(), 16);
}

TEST_F(FlatUnorderedMapTest, InitializerListConstructor) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m[1], "one");
    EXPECT_EQ(m[2], "two");
    EXPECT_EQ(m[3], "three");
}

TEST_F(FlatUnorderedMapTest, RangeConstructor) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {3, "three"}};
    flat_unordered_map<int, string> m(vec.begin(), vec.end());
    EXPECT_EQ(m.size(), 3);
}

TEST_F(FlatUnorderedMapTest, RangeConstructorWithCapacity) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}};
    flat_unordered_map<int, string> m(vec.begin(), vec.end(), 50);
    EXPECT_EQ(m.size(), 2);
}

TEST_F(FlatUnorderedMapTest, RangeConstructorWithCapacityAndHash) {
    vector<pair<int, string>> vec = {{1, "one"}};
    hash<int> hf;
    flat_unordered_map<int, string> m(vec.begin(), vec.end(), 30, hf);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(FlatUnorderedMapTest, CopyConstructor) {
    flat_unordered_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    flat_unordered_map<int, string> m2(m1);
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(FlatUnorderedMapTest, CopyAssignment) {
    flat_unordered_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    flat_unordered_map<int, string> m2;
    m2 = m1;
    EXPECT_EQ(m2.size(), 2);
}

TEST_F(FlatUnorderedMapTest, MoveConstructor) {
    flat_unordered_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    flat_unordered_map<int, string> m2(move(m1));
    EXPECT_EQ(m2.size(), 2);
}

TEST_F(FlatUnorderedMapTest, MoveAssignment) {
    flat_unordered_map<int, string> m1 = {{1, "one"}};
    flat_unordered_map<int, string> m2;
    m2 = move(m1);
    EXPECT_EQ(m2.size(), 1);
}

TEST_F(FlatUnorderedMapTest, BeginEnd) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    int count = 0;
    for (auto it = m.begin(); it != m.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(FlatUnorderedMapTest, ConstBeginEnd) {
    const flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    int count = 0;
    for (auto it = m.begin(); it != m.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(FlatUnorderedMapTest, CbeginCend) {
    flat_unordered_map<int, string> m = {{1, "one"}};
    int count = 0;
    for (auto it = m.cbegin(); it != m.cend(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 1);
}

TEST_F(FlatUnorderedMapTest, Size) {
    flat_unordered_map<int, string> m;
    EXPECT_EQ(m.size(), 0);
    m.insert({1, "one"});
    EXPECT_EQ(m.size(), 1);
}

TEST_F(FlatUnorderedMapTest, Empty) {
    flat_unordered_map<int, string> m;
    EXPECT_TRUE(m.empty());
    m.insert({1, "one"});
    EXPECT_FALSE(m.empty());
}

TEST_F(FlatUnorderedMapTest, InsertCopy) {
    flat_unordered_map<int, string> m;
    pair<int, string> val = {1, "one"};
    auto result = m.insert(val);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(result.first->first, 1);
}

TEST_F(FlatUnorderedMapTest, InsertMove) {
    flat_unordered_map<int, string> m;
    auto result = m.insert({1, "one"});
    EXPECT_TRUE(result.second);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(FlatUnorderedMapTest, InsertDuplicateKey) {
    flat_unordered_map<int, string> m = {{1, "one"}};
    auto result = m.insert({1, "again"});
    EXPECT_FALSE(result.second);
    EXPECT_EQ(m.size(), 1);
    EXPECT_EQ(m[1], "one");
}

TEST_F(FlatUnorderedMapTest, Emplace) {
    flat_unordered_map<int, string> m;
    auto result = m.emplace(1, "one");
    EXPECT_TRUE(result.second);
    EXPECT_EQ(result.first->first, 1);
    EXPECT_EQ(result.first->second, "one");
}

TEST_F(FlatUnorderedMapTest, EmplaceDuplicateKey) {
    flat_unordered_map<int, string> m = {{1, "one"}};
    auto result = m.emplace(1, "again");
    EXPECT_FALSE(result.second);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(FlatUnorderedMapTest, EraseByKey) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto erased = m.erase(1);
    EXPECT_EQ(erased, 1);
    EXPECT_EQ(m.size(), 1);
    EXPECT_EQ(m.find(1), m.end());
}

TEST_F(FlatUnorderedMapTest, EraseByIterator) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.find(1);
    auto next = m.erase(it);
    EXPECT_EQ(m.size(), 1);
    EXPECT_EQ(m.find(1), m.end());
}

TEST_F(FlatUnorderedMapTest, EraseRange) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = m.erase(m.begin(), m.end());
    EXPECT_EQ(m.size(), 0);
}

TEST_F(FlatUnorderedMapTest, Clear) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    m.clear();
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.size(), 0);
}

TEST_F(FlatUnorderedMapTest, Find) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.find(1);
    EXPECT_NE(it, m.end());
    EXPECT_EQ(it->second, "one");
    auto it2 = m.find(99);
    EXPECT_EQ(it2, m.end());
}

TEST_F(FlatUnorderedMapTest, ConstFind) {
    const flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.find(1);
    EXPECT_NE(it, m.end());
}

TEST_F(FlatUnorderedMapTest, Count) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(m.count(1), 1);
    EXPECT_EQ(m.count(99), 0);
}

TEST_F(FlatUnorderedMapTest, Contains) {
    flat_unordered_map<int, string> m = {{1, "one"}};
    EXPECT_TRUE(m.contains(1));
    EXPECT_FALSE(m.contains(99));
}

TEST_F(FlatUnorderedMapTest, EqualRange) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto range = m.equal_range(1);
    EXPECT_NE(range.first, m.end());
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        ++count;
    }
    EXPECT_EQ(count, 1);
}

TEST_F(FlatUnorderedMapTest, SubscriptOperator) {
    flat_unordered_map<int, string> m;
    m[1] = "one";
    EXPECT_EQ(m[1], "one");
    m[1] = "updated";
    EXPECT_EQ(m[1], "updated");
}

TEST_F(FlatUnorderedMapTest, SubscriptOperatorDefaultInsert) {
    flat_unordered_map<int, string> m;
    auto& val = m[42];
    EXPECT_EQ(val, "");
    EXPECT_EQ(m.size(), 1);
}

TEST_F(FlatUnorderedMapTest, At) {
    flat_unordered_map<int, string> m = {{1, "one"}};
    EXPECT_EQ(m.at(1), "one");
    m.at(1) = "updated";
    EXPECT_EQ(m.at(1), "updated");
}

TEST_F(FlatUnorderedMapTest, AtConst) {
    const flat_unordered_map<int, string> m = {{1, "one"}};
    EXPECT_EQ(m.at(1), "one");
}

TEST_F(FlatUnorderedMapTest, AtThrowsOnMissingKey) {
    flat_unordered_map<int, string> m;
    EXPECT_THROW(ignore = m.at(99), iterator_exception);
}

TEST_F(FlatUnorderedMapTest, AtConstThrowsOnMissingKey) {
    const flat_unordered_map<int, string> m;
    EXPECT_THROW(ignore = m.at(99), iterator_exception);
}

TEST_F(FlatUnorderedMapTest, Swap) {
    flat_unordered_map<int, string> m1 = {{1, "one"}};
    flat_unordered_map<int, string> m2 = {{2, "two"}, {3, "three"}};
    m1.swap(m2);
    EXPECT_EQ(m1.size(), 2);
    EXPECT_EQ(m2.size(), 1);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(FlatUnorderedMapTest, LoadFactor) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}};
    EXPECT_GE(m.max_load_factor(), 0.0F);
    EXPECT_GE(m.load_factor(), 0.0F);
}

TEST_F(FlatUnorderedMapTest, SetMaxLoadFactor) {
    flat_unordered_map<int, string> m;
    m.max_load_factor(0.5F);
    EXPECT_FLOAT_EQ(m.max_load_factor(), 0.5F);
}

TEST_F(FlatUnorderedMapTest, Reserve) {
    flat_unordered_map<int, string> m;
    m.reserve(100);
    EXPECT_GE(m.capacity(), 100);
}

TEST_F(FlatUnorderedMapTest, Rehash) {
    flat_unordered_map<int, string> m = {{1, "one"}};
    size_t old_cap = m.capacity();
    m.rehash(500);
    EXPECT_GE(m.capacity(), old_cap);
}

TEST_F(FlatUnorderedMapTest, LargeInsert) {
    flat_unordered_map<int, int> m;
    for (int i = 0; i < 1000; ++i) {
        m.insert({i, i * 10});
    }
    EXPECT_EQ(m.size(), 1000);
    EXPECT_EQ(m[500], 5000);
}

TEST_F(FlatUnorderedMapTest, InsertAfterErase) {
    flat_unordered_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    m.erase(1);
    m.erase(2);
    auto result = m.insert({4, "four"});
    EXPECT_TRUE(result.second);
    EXPECT_EQ(m.size(), 2);
}

TEST_F(FlatUnorderedMapTest, RangeBasedForLoop) {
    flat_unordered_map<int, int> m = {{1, 10}, {2, 20}, {3, 30}};
    int sum = 0;
    for (const auto& kv: m) {
        sum += kv.second;
    }
    EXPECT_EQ(sum, 60);
}

TEST_F(FlatUnorderedMapTest, StringKey) {
    flat_unordered_map<string, int> m;
    m.insert({"hello", 1});
    m.insert({"world", 2});
    EXPECT_EQ(m["hello"], 1);
    EXPECT_EQ(m["world"], 2);
}

TEST_F(FlatUnorderedMapTest, CopyAssignmentIntoPopulatedMapKeepsStorageBalanced) {
    counting_state().reset();
    {
        counting_flat_map<int, string> source;
        source[1] = "one";
        source[2] = "two";

        counting_flat_map<int, string> target;
        target[9] = "nine";
        const size_t live_before = counting_state().live();

        target = source;
        EXPECT_LE(counting_state().live(), live_before);
        EXPECT_EQ(target.size(), 2);
        EXPECT_EQ(target[1], "one");
        EXPECT_EQ(target[2], "two");
        EXPECT_EQ(target.count(9), 0);
    }
    EXPECT_EQ(counting_state().live(), 0);
}

TEST_F(FlatUnorderedMapTest, CopyAssignmentFromLargerMapKeepsStorageBalanced) {
    counting_state().reset();
    {
        counting_flat_map<int, string> source;
        for (int i = 0; i < 64; ++i) {
            source[i] = "value";
        }

        counting_flat_map<int, string> target;
        target[1000] = "zero";

        target = source;
        EXPECT_EQ(target.size(), 64);
        EXPECT_EQ(target[0], "value");
        EXPECT_EQ(target.count(1000), 0);
    }
    EXPECT_EQ(counting_state().live(), 0);
}

TEST_F(FlatUnorderedMapTest, CopyAssignmentIntoSpaciousMapKeepsLookupWorking) {
    counting_state().reset();
    {
        counting_flat_map<int, string> source;
        source[1] = "one";
        source[2] = "two";

        counting_flat_map<int, string> spacious(32);
        spacious[7] = "seven";
        const size_t live_before = counting_state().live();

        spacious = source;
        EXPECT_LE(counting_state().live(), live_before);
        EXPECT_EQ(spacious.size(), 2);
        EXPECT_EQ(spacious.count(1), 1);
        EXPECT_EQ(spacious.count(2), 1);
        EXPECT_EQ(spacious[1], "one");
        EXPECT_EQ(spacious[2], "two");
        EXPECT_EQ(spacious.count(7), 0);

        spacious[3] = "three";
        EXPECT_EQ(spacious[3], "three");
        EXPECT_EQ(spacious.size(), 3);
    }
    EXPECT_EQ(counting_state().live(), 0);
}

TEST_F(FlatUnorderedMapTest, CopyAndMoveKeepsStorageBalanced) {
    counting_state().reset();
    {
        counting_flat_map<int, string> source;
        source[1] = "one";
        source[2] = "two";

        counting_flat_map<int, string> copy(source);
        EXPECT_EQ(copy.size(), 2);
        EXPECT_EQ(copy[2], "two");

        counting_flat_map<int, string> assigned;
        assigned = source;
        EXPECT_EQ(assigned.size(), 2);

        counting_flat_map<int, string> moved;
        moved = static_cast<counting_flat_map<int, string>&&>(assigned);
        EXPECT_EQ(moved.size(), 2);
        EXPECT_EQ(moved[1], "one");
    }
    EXPECT_EQ(counting_state().live(), 0);
}

TEST_F(FlatUnorderedMapTest, StructuredKeysStayDistributed) {
    flat_unordered_map<int, int> map;
    constexpr int count = 2048;
    for (int i = 0; i < count; ++i) {
        map[i << 12] = i;
    }
    EXPECT_EQ(map.size(), static_cast<size_t>(count));
    size_t iterated = 0;
    for (const auto& kv: map) {
        EXPECT_EQ(kv.second, kv.first >> 12);
        ++iterated;
    }
    EXPECT_EQ(iterated, static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const auto it = map.find(i << 12);
        ASSERT_NE(it, map.end()) << "key " << (i << 12);
        EXPECT_EQ(it->second, i);
    }
    for (int i = 0; i < count; ++i) {
        EXPECT_TRUE(map.erase(i << 12));
    }
    EXPECT_TRUE(map.empty());
}

TEST_F(FlatUnorderedMapTest, RepeatedFillEraseCyclesKeepCapacityBounded) {
    flat_unordered_map<int, int> map(256);
    const size_t capacity = map.capacity();
    ASSERT_GT(capacity, 0u);

    for (int cycle = 0; cycle < 24; ++cycle) {
        for (int i = 0; i < 256; ++i) {
            map[i] = i;
        }
        EXPECT_EQ(map.size(), 256u);
        for (int i = 0; i < 256; ++i) {
            EXPECT_EQ(map.erase(i), 1u);
        }
        EXPECT_TRUE(map.empty());
    }

    EXPECT_EQ(map.capacity(), capacity);
    map[7] = 7;
    EXPECT_EQ(map.at(7), 7);
}

TEST_F(FlatUnorderedMapTest, TombstonePurgeKeepsLookupsCorrect) {
    flat_unordered_map<int, int> map;

    for (int round = 0; round < 12; ++round) {
        for (int i = 0; i < 400; ++i) {
            map[i] = i * 3;
        }
        for (int i = 0; i < 400; i += 2) {
            EXPECT_EQ(map.erase(i), 1u);
        }
        for (int i = 0; i < 400; ++i) {
            if (i % 2 == 0) {
                EXPECT_FALSE(map.contains(i));
            } else {
                ASSERT_TRUE(map.contains(i));
                EXPECT_EQ(map.at(i), i * 3);
            }
        }
        EXPECT_EQ(map.size(), 200u);
        for (int i = 0; i < 400; i += 2) {
            map[i] = round;
        }
        for (int i = 0; i < 400; ++i) {
            ASSERT_TRUE(map.contains(i));
        }
        map.clear();
    }
}

TEST_F(FlatUnorderedMapTest, IterationSurvivesErasingVisitedElements) {
    flat_unordered_map<int, int> map;
    for (int i = 0; i < 512; ++i) {
        map[i] = i;
    }

    size_t visited = 0;
    for (auto it = map.begin(); it != map.end();) {
        ++visited;
        it = map.erase(it);
    }
    EXPECT_EQ(visited, 512u);
    EXPECT_TRUE(map.empty());
    EXPECT_EQ(map.begin(), map.end());
}

TEST_F(FlatUnorderedMapTest, ErasingAheadDuringIterationNeverYieldsErasedElements) {
    flat_unordered_map<int, int> map;
    for (int i = 0; i < 256; ++i) {
        map[i] = i;
    }

    vector<bool> erased(256, false);
    for (auto it = map.begin(); it != map.end(); ++it) {
        EXPECT_FALSE(erased[static_cast<size_t>(it->first)]) << "yielded erased key " << it->first;
        const size_t ahead = static_cast<size_t>(it->first + 128) % 256u;
        if (!erased[ahead]) {
            erased[ahead] = true;
            EXPECT_EQ(map.erase(static_cast<int>(ahead)), 1u);
        }
    }

    for (size_t i = 0; i < erased.size(); ++i) {
        EXPECT_EQ(map.contains(static_cast<int>(i)), !erased[i]) << "key " << i;
    }
}

TEST_F(FlatUnorderedMapTest, GroupBoundarySlotsRemainReachable) {
    flat_unordered_map<int, int> map;
    for (int i = 0; i < 3000; ++i) {
        map[i * 7] = i;
    }
    EXPECT_EQ(map.size(), 3000u);

    size_t iterated = 0;
    for (auto it = map.begin(); it != map.end(); ++it) {
        EXPECT_EQ(it->second, it->first / 7);
        ++iterated;
    }
    EXPECT_EQ(iterated, 3000u);

    for (int i = 0; i < 3000; ++i) {
        ASSERT_TRUE(map.contains(i * 7)) << "key " << i * 7;
        EXPECT_EQ(map.at(i * 7), i);
    }
}
