#include <NeForce/core/typeinfo/concepts.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/iterator/ranges/iota_view.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

namespace {
    struct base {};
    struct public_derived : base {};
    class private_derived : base {};

    struct move_only {
        move_only() = default;
        move_only(move_only&&) = default;
        move_only& operator=(move_only&&) = default;
    };

    struct explicit_value {
        explicit explicit_value(int) {}
    };
} // namespace


TEST(TypeConceptsTest, ChecksPublicInheritanceAndAssignmentCategory) {
    static_assert(derived_from<public_derived, base>);
    static_assert(!derived_from<private_derived, base>);
    static_assert(!derived_from<base, public_derived>);
    static_assert(constructible_from<explicit_value, int>);
    static_assert(!convertible_to<int, explicit_value>);
    static_assert(assignable_from<int&, int>);
    static_assert(!assignable_from<int, int>);
    static_assert(!assignable_from<const int&, int>);
}

TEST(TypeConceptsTest, SeparatesMovableCopyableAndRegularTypes) {
    static_assert(default_initializable<move_only>);
    static_assert(movable<move_only>);
    static_assert(!copyable<move_only>);
    static_assert(!regular<move_only>);
    static_assert(regular<int>);
    static_assert(!regular<const int>);
}

TEST(TypeConceptsTest, ChecksIteratorCapabilitiesAndSentinelSizes) {
    static_assert(contiguous_iterator<int*>);
    static_assert(random_access_iterator<vector<int>::iterator>);
    static_assert(bidirectional_iterator<list<int>::iterator>);
    static_assert(!random_access_iterator<list<int>::iterator>);
    static_assert(sized_sentinel_for<int*, int*>);
    using iota = ranges::iota_view<int>;
    static_assert(sentinel_for<iota::sentinel, iota::iterator>);
    static_assert(!sized_sentinel_for<iota::sentinel, iota::iterator>);
    static_assert(!input_iterator<int>);
}

#endif
