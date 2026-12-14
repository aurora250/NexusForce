#include <NeForce/core/serialize/serialize_exception.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SerializeExceptionTest, CloneAndRethrowKeepFailedPropertyPath) {
    const deserialize_exception original("bad type", "root.children[0]");
    unique_ptr<exception> copy(original.clone());
    ASSERT_TRUE(copy);
    EXPECT_STREQ(copy->type(), "deserialize_exception");
    try {
        copy->rethrow();
        FAIL() << "rethrow returned";
    } catch (const deserialize_exception& caught) {
        EXPECT_EQ(caught.property_path, "root.children[0]");
    }
}
