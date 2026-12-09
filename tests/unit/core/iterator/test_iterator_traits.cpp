#include <NeForce/core/iterator/iterator_traits.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename T>
    struct counting_iterator {
        using iterator_category = bidirectional_iterator_tag;
        using value_type = T;
        using difference_type = ptrdiff_t;
        using pointer = T*;
        using reference = T&;

        T* ptr = nullptr;

        reference operator*() const { return *ptr; }
        pointer operator->() const { return ptr; }
        counting_iterator& operator++() {
            ++ptr;
            return *this;
        }
        counting_iterator operator++(int) {
            counting_iterator tmp = *this;
            ++ptr;
            return tmp;
        }
        counting_iterator& operator--() {
            --ptr;
            return *this;
        }
        counting_iterator operator--(int) {
            counting_iterator tmp = *this;
            --ptr;
            return tmp;
        }
        counting_iterator& operator+=(difference_type n) {
            ptr += n;
            return *this;
        }
        counting_iterator operator+(difference_type n) const { return counting_iterator{ptr + n}; }
        counting_iterator operator-(difference_type n) const { return counting_iterator{ptr - n}; }
        difference_type operator-(const counting_iterator& other) const { return ptr - other.ptr; }
        reference operator[](difference_type n) const { return ptr[n]; }
        bool operator==(const counting_iterator& other) const { return ptr == other.ptr; }
        bool operator!=(const counting_iterator& other) const { return ptr != other.ptr; }
        bool operator<(const counting_iterator& other) const { return ptr < other.ptr; }
    };

    template <typename Pair>
    struct pair_iterator {
        using iterator_category = forward_iterator_tag;
        using value_type = Pair;
        using difference_type = ptrdiff_t;
        using pointer = Pair*;
        using reference = Pair&;

        Pair* ptr = nullptr;
    };
} // namespace


TEST(IteratorTraitsTest, RawPointerCategory) {
    static_assert(is_same_v<iter_category_t<int*>, contiguous_iterator_tag>, "raw pointers are contiguous");
    static_assert(is_base_of_v<random_access_iterator_tag, iter_category_t<int*>>, "contiguous implies random access");
}

TEST(IteratorTraitsTest, RawPointerValueTypeStripsConst) {
    static_assert(is_same_v<iter_value_t<int*>, int>, "non-const pointer value type");
    static_assert(is_same_v<iter_value_t<const int*>, int>, "const is removed from value_type");
    static_assert(is_same_v<iter_value_t<volatile int*>, int>, "cv is removed from value_type");
}

TEST(IteratorTraitsTest, RawPointerReferenceKeepsConst) {
    static_assert(is_same_v<iter_reference_t<int*>, int&>, "non-const reference");
    static_assert(is_same_v<iter_reference_t<const int*>, const int&>, "const reference");
    static_assert(is_same_v<iter_pointer_t<const int*>, const int*>, "pointer keeps const");
}

TEST(IteratorTraitsTest, RawPointerDifferenceType) {
    static_assert(is_same_v<iter_difference_t<int*>, ptrdiff_t>, "pointer difference type");
    static_assert(is_same_v<iter_difference_t<double*>, ptrdiff_t>, "difference type is element independent");
}

TEST(IteratorTraitsTest, CustomIteratorNestedTypesAreExtracted) {
    using traits = iterator_traits<counting_iterator<int>>;
    static_assert(is_same_v<traits::iterator_category, bidirectional_iterator_tag>, "category");
    static_assert(is_same_v<traits::value_type, int>, "value type");
    static_assert(is_same_v<traits::difference_type, ptrdiff_t>, "difference type");
    static_assert(is_same_v<traits::pointer, int*>, "pointer type");
    static_assert(is_same_v<traits::reference, int&>, "reference type");
}

TEST(IteratorTraitsTest, CustomIteratorAliases) {
    static_assert(is_same_v<iter_category_t<counting_iterator<double>>, bidirectional_iterator_tag>, "category alias");
    static_assert(is_same_v<iter_value_t<counting_iterator<double>>, double>, "value alias");
    static_assert(is_same_v<iter_reference_t<counting_iterator<double>>, double&>, "reference alias");
    static_assert(is_same_v<iter_pointer_t<counting_iterator<double>>, double*>, "pointer alias");
    static_assert(is_same_v<iter_difference_t<counting_iterator<double>>, ptrdiff_t>, "difference alias");
}

TEST(IteratorTraitsTest, ConstIteratorTraitsOfContainer) {
    using iterator = vector<int>::iterator;
    using const_iterator = vector<int>::const_iterator;

    static_assert(is_same_v<iter_value_t<iterator>, int>, "mutable value type");
    static_assert(is_same_v<iter_value_t<const_iterator>, int>, "const value type");
    static_assert(is_same_v<iter_reference_t<const_iterator>, const int&>, "const reference");
    static_assert(is_same_v<iter_pointer_t<const_iterator>, const int*>, "const pointer");
}

TEST(IteratorTraitsTest, TraitsAreUsableAtRuntime) {
    int samples[3] = {10, 20, 30};
    counting_iterator<int> it{&samples[0]};
    EXPECT_EQ(*it, 10);
    ++it;
    EXPECT_EQ(*it, 20);
    --it;
    EXPECT_EQ(it[2], 30);
    EXPECT_EQ((it + 3) - it, 3);
}

#ifdef NEFORCE_STANDARD_20
TEST(IteratorTraitsTest, MapKeyAndValueExtraction) {
    using iterator = pair_iterator<pair<const int, double>>;
    static_assert(is_same_v<iter_map_key_t<iterator>, int>, "const is stripped from the key");
    static_assert(is_same_v<iter_map_value_t<iterator>, double>, "value type is extracted verbatim");
}

TEST(IteratorTraitsTest, MapKeyExtractionOnMutablePair) {
    using iterator = pair_iterator<pair<int, string>>;
    static_assert(is_same_v<iter_map_key_t<iterator>, int>, "mutable key stays mutable");
    static_assert(is_same_v<iter_map_value_t<iterator>, string>, "string value type");
}
#endif


TEST(PointerTraitsTest, RawPointerMembers) {
    static_assert(is_same_v<pointer_traits<int*>::pointer, int*>, "pointer type");
    static_assert(is_same_v<pointer_traits<int*>::element_type, int>, "element type");
    static_assert(is_same_v<pointer_traits<int*>::difference_type, ptrdiff_t>, "difference type");
    static_assert(is_same_v<pointer_traits<int*>::reference, int&>, "reference type");
}

TEST(PointerTraitsTest, RawPointerToVoidUsesCharReference) {
    static_assert(is_same_v<pointer_traits<void*>::element_type, void>, "void element type");
    static_assert(is_same_v<pointer_traits<void*>::reference, char&>, "void reference degrades to char&");
}

TEST(PointerTraitsTest, RawPointerRebind) {
    static_assert(is_same_v<pointer_traits<int*>::rebind<double>, double*>, "rebind to double");
    static_assert(is_same_v<pointer_traits<char*>::rebind<int>, int*>, "rebind to int");
}

TEST(PointerTraitsTest, PointerRebindAlias) {
    static_assert(is_same_v<pointer_rebind<int*, double>, double*>, "alias exposes the same rebind");
    static_assert(is_same_v<pointer_rebind<const char*, long>, long*>, "alias works for const pointers");
}

TEST(PointerTraitsTest, RawPointerToAddressAndPointerTo) {
    int value = 7;
    int* ptr = &value;

    EXPECT_EQ(pointer_traits<int*>::to_address(ptr), &value);
    EXPECT_EQ(*pointer_traits<int*>::pointer_to(value), 7);
    EXPECT_EQ(pointer_traits<int*>::pointer_to(value), &value);
}

TEST(PointerTraitsTest, SmartPointerElementType) {
    static_assert(is_same_v<pointer_traits<unique_ptr<int>>::element_type, int>, "unique_ptr element type");
    static_assert(is_same_v<pointer_traits<shared_ptr<string>>::element_type, string>, "shared_ptr element type");
    static_assert(is_same_v<pointer_traits<shared_ptr<const int>>::element_type, const int>, "const is preserved");
}

TEST(PointerTraitsTest, SmartPointerToAddress) {
    auto owned = make_unique<int>(99);
    EXPECT_EQ(to_address(owned), owned.get());
    EXPECT_EQ(*to_address(owned), 99);

    auto shared = make_shared<int>(5);
    EXPECT_EQ(to_address(shared), shared.get());
    EXPECT_EQ(*to_address(shared), 5);
}

TEST(PointerTraitsTest, ToAddressOnRawPointer) {
    int value = 3;
    int* ptr = &value;
    EXPECT_EQ(to_address(ptr), &value);
    EXPECT_EQ(to_address(&value), &value);
}

TEST(PointerTraitsTest, PtrConstCastOnRawPointer) {
    int value = 11;
    const int* const_ptr = &value;
    int* mutable_ptr = ptr_const_cast(const_ptr);

    EXPECT_EQ(mutable_ptr, &value);
    *mutable_ptr = 12;
    EXPECT_EQ(value, 12);
}

TEST(PointerTraitsTest, PtrConstCastOnVolatilePointer) {
    int value = 1;
    const volatile int* cv_ptr = &value;
    volatile int* mutable_ptr = ptr_const_cast(cv_ptr);

    EXPECT_EQ(mutable_ptr, &value);
    EXPECT_EQ(*mutable_ptr, 1);
}
