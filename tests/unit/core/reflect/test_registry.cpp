#include <NeForce/core/functional/signals.hpp>
#include <NeForce/core/reflect/reflect.hpp>
#include <NeForce/core/reflect/registry.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

namespace {
    struct registration_probe {
        int value_;
    };
    struct unregistered_probe {};
    struct registry_signal_sender {
        neforce::signal<int> changed;
    };

    struct registry_function_receiver {
        int last = 0;
        void receive(const int value) { last = value; }
    };

    struct registry_missing_parent {};
    struct registry_base_parent {};
    struct registry_valid_child {};
    struct registry_missing_child {};
    struct registry_null_parent_child {};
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

TEST(CoreReflectRegistryTest, MissingNamesAndIdsReturnNull) {
    auto& types = registry::instance();
    EXPECT_EQ(types.find("CoreRegistryNoSuchType"), nullptr);
    EXPECT_EQ(types.find_unlocked("CoreRegistryNoSuchType"), nullptr);
    EXPECT_EQ(types.find(type_id_for<unregistered_probe>()), nullptr);
}

TEST(CoreReflectRegistryTest, DynamicConnectValidatesEveryArgument) {
    auto& reg = registry::instance();
    auto& sender_meta =
            reflect::reflect<registry_signal_sender>("CoreRegistrySignalSender").signal("changed").constructor().meta();
    auto& receiver_meta = reflect::reflect<registry_function_receiver>("CoreRegistryFunctionReceiver")
                                  .function("receive", &registry_function_receiver::receive)
                                  .constructor()
                                  .meta();
    EXPECT_EQ(sender_meta.get_function("missing"), nullptr);
    EXPECT_EQ(reg.find("CoreRegistrySignalSender"), &sender_meta);
    EXPECT_EQ(reg.find("CoreRegistryFunctionReceiver"), &receiver_meta);

    registry_signal_sender sender;
    registry_function_receiver receiver;
    EXPECT_FALSE(registry::dynamic_connect(&sender, "CoreRegistryAbsentSender", "changed", 0, &receiver,
                                           "CoreRegistryFunctionReceiver", "receive"));
    EXPECT_FALSE(registry::dynamic_connect(&sender, "CoreRegistrySignalSender", "changed", 0, &receiver,
                                           "CoreRegistryAbsentReceiver", "receive"));
    EXPECT_FALSE(registry::dynamic_connect(&sender, "CoreRegistrySignalSender", "changed", 0, &receiver,
                                           "CoreRegistryFunctionReceiver", "missing"));
    EXPECT_FALSE(registry::dynamic_connect(nullptr, "CoreRegistrySignalSender", "changed", 0, &receiver,
                                           "CoreRegistryFunctionReceiver", "receive"));
    EXPECT_TRUE(registry::dynamic_connect(&sender, "CoreRegistrySignalSender", "changed", 0, &receiver,
                                          "CoreRegistryFunctionReceiver", "receive"));
    sender.changed.emit(42);
    EXPECT_EQ(receiver.last, 42);
}

TEST(CoreReflectRegistryTest, ConnectSignalToSlotRejectsNullArguments) {
    registry_signal_sender sender;
    registry_function_receiver receiver;
    reflect::reflect<registry_signal_sender>("CoreRegistrySignalSender").signal("changed");
    auto& receiver_meta = reflect::reflect<registry_function_receiver>("CoreRegistryFunctionReceiver")
                                  .function("receive", &registry_function_receiver::receive)
                                  .meta();
    const auto* slot = receiver_meta.get_function("receive");
    ASSERT_NE(slot, nullptr);
    signal_base* base = &sender.changed;
    EXPECT_FALSE(registry::connect_signal_to_slot(nullptr, slot, &receiver));
    EXPECT_FALSE(registry::connect_signal_to_slot(base, nullptr, &receiver));
    EXPECT_FALSE(registry::connect_signal_to_slot(base, slot, nullptr));
    EXPECT_TRUE(registry::connect_signal_to_slot(base, slot, &receiver));
    sender.changed.emit(13);
    EXPECT_EQ(receiver.last, 13);
}

TEST(CoreReflectRegistryTest, ResolveBasesHandlesFoundMissingAndNullRegistry) {
    auto& reg = registry::instance();
    reflect::reflect<registry_base_parent>("CoreRegistryBaseParent").constructor();
    auto& valid = reflect::reflect<registry_valid_child>("CoreRegistryValidChild")
                          .base("CoreRegistryBaseParent")
                          .constructor()
                          .meta();
    auto& missing = reflect::reflect<registry_missing_child>("CoreRegistryMissingChild")
                            .base("CoreRegistryUnknownParent")
                            .constructor()
                            .meta();
    auto& null_child = reflect::reflect<registry_null_parent_child>("CoreRegistryNullParentChild")
                               .base("CoreRegistryBaseParent")
                               .constructor()
                               .meta();
    EXPECT_TRUE(valid.has_pending_bases());
    EXPECT_TRUE(missing.has_pending_bases());
    EXPECT_TRUE(null_child.has_pending_bases());

    valid.resolve_bases(&reg);
    EXPECT_FALSE(valid.has_pending_bases());
    ASSERT_EQ(valid.base_types().size(), 1u);
    EXPECT_EQ(valid.base_types()[0], reg.find("CoreRegistryBaseParent"));

    missing.resolve_bases(&reg);
    EXPECT_FALSE(missing.has_pending_bases());
    EXPECT_TRUE(missing.base_types().empty());

    reflect::reflect<registry_missing_parent>("CoreRegistryMissingParent").base("CoreRegistryBaseParent").constructor();
    auto& pending_again = reflect::reflect<registry_null_parent_child>("CoreRegistryNullParentChild")
                                  .base("CoreRegistryBaseParent")
                                  .meta();
    pending_again.resolve_bases(nullptr);
    EXPECT_FALSE(pending_again.has_pending_bases());
}
