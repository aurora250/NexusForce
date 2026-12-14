#include <NeForce/core/reflect/reflect_macros.hpp>
#include <NeForce/core/typeinfo/type_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    NEFORCE_REFLECT_OBJ(annotated_probe)
    struct annotated_probe {
        NEFORCE_REFLECT_PROP(int, value_)
        int value_ = 17;
        NEFORCE_REFLECT_FUNC(int, get)
        int get() const noexcept { return value_; }
    };
} // namespace


TEST(CoreReflectMacrosTest, AnnotationsPreserveOrdinaryClassSemantics) {
    static_assert(is_aggregate<annotated_probe>::value);
    annotated_probe item{};
    EXPECT_EQ(item.get(), 17);
    item.value_ = -1;
    EXPECT_EQ(item.get(), -1);
}
