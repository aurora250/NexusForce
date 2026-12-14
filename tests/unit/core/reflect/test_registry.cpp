#include <NeForce/core/reflect/registry.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

namespace {
    struct registration_probe {
        int value_;
    };
    struct unregistered_probe {};
} // namespace


TEST(CoreReflectRegistryTest, RepeatedRegistrationKeepsIdentityAndFirstName) {
    auto& types = registry::instance();
    auto& first = types.register_type<registration_probe>("CoreRegistryProbe");
    auto& second = types.register_type<registration_probe>("CoreRegistryProbeAlias");
    EXPECT_EQ(&first, &second);
    EXPECT_EQ(types.find("CoreRegistryProbe"), &first);
    EXPECT_EQ(types.find(type_id_for<registration_probe>()), &first);
    EXPECT_EQ(types.find("CoreRegistryProbeAlias"), nullptr);
    EXPECT_EQ(types.find(type_id_for<unregistered_probe>()), nullptr);
    EXPECT_EQ(first.size(), sizeof(registration_probe));
}
