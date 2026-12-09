#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/reflect/reflect.hpp>
#include <gtest/gtest.h>
#include "nexusrsvp_test_data/test_classes.hpp"
using namespace neforce;
using namespace neforce::reflect;

struct TestSimple {
    int id = 0;
    string name;
    double value = 0.0;
};

struct TestBase {
    int base_field = 42;
};

struct TestDerived : TestBase {
    int extra = 0;
};

enum class TestColor {
    Red,
    Green,
    Blue
};

namespace {
    once_flag g_reflect_init;

    void ensure_reflect_registered() {
        call_once(g_reflect_init, [] {
            reflect::reflect<TestSimple>("TestSimple")
                    .property("id", &TestSimple::id)
                    .property("name", &TestSimple::name)
                    .property("value", &TestSimple::value)
                    .constructor()
                    .enable_clone();

            reflect::reflect<TestBase>("TestBase").property("base_field", &TestBase::base_field).constructor();

            reflect::reflect<TestDerived>("TestDerived")
                    .base("TestBase")
                    .property("extra", &TestDerived::extra)
                    .constructor();

            auto& meta = reflect::registry::instance().register_type<TestColor>("TestColor");
            auto enum_info = make_unique<reflect::meta_enum>("TestColor", type_id_for<int>());
            enum_info->add_entry("Red", static_cast<int64_t>(TestColor::Red));
            enum_info->add_entry("Green", static_cast<int64_t>(TestColor::Green));
            enum_info->add_entry("Blue", static_cast<int64_t>(TestColor::Blue));
            meta.enum_info(move(enum_info));

            NEFORCE_REFLECT_RESOLVE_BASES();
        });
    }
} // namespace


class ReflectRegistryTest : public ::testing::Test {
protected:
    void SetUp() override { ensure_reflect_registered(); }
};

TEST_F(ReflectRegistryTest, RegisterType) {
    auto* meta = reflect::registry::instance().find("TestSimple");
    ASSERT_NE(meta, nullptr);
    EXPECT_EQ(meta->name(), string_view("TestSimple"));
    EXPECT_GT(meta->size(), 0u);
}

TEST_F(ReflectRegistryTest, TypeProperties) {
    auto* meta = reflect::registry::instance().find("TestSimple");
    ASSERT_NE(meta, nullptr);

    auto* prop_id = meta->get_property("id");
    ASSERT_NE(prop_id, nullptr);
    EXPECT_EQ(prop_id->name(), string_view("id"));

    auto* prop_name = meta->get_property("name");
    ASSERT_NE(prop_name, nullptr);
    EXPECT_EQ(prop_name->name(), string_view("name"));

    auto* prop_value = meta->get_property("value");
    ASSERT_NE(prop_value, nullptr);
}

TEST_F(ReflectRegistryTest, TypeCreate) {
    auto* meta = reflect::registry::instance().find("TestSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    EXPECT_TRUE(obj.has_value());
    EXPECT_EQ(obj.type_id(), meta->type_id());
}

TEST_F(ReflectRegistryTest, PropertyGetSet) {
    auto* meta = reflect::registry::instance().find("TestSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    auto* raw = obj.raw();
    ASSERT_NE(raw, nullptr);

    auto* prop_id = meta->get_property("id");
    ASSERT_NE(prop_id, nullptr);

    prop_id->set(raw, meta_any(123));
    auto val = prop_id->get(raw);
    EXPECT_TRUE(val.has_value());
    EXPECT_EQ(val.get<int>(), 123);
}

TEST_F(ReflectRegistryTest, InheritanceCheck) {
    auto* derived = reflect::registry::instance().find("TestDerived");
    ASSERT_NE(derived, nullptr);
    EXPECT_TRUE(derived->is_derived_from("TestBase"));
}

TEST_F(ReflectRegistryTest, AllPropertiesIncludesInherited) {
    auto* derived = reflect::registry::instance().find("TestDerived");
    ASSERT_NE(derived, nullptr);

    auto props = derived->all_properties();
    EXPECT_GE(props.size(), 2u);
}

TEST_F(ReflectRegistryTest, CloneSupport) {
    auto* meta = reflect::registry::instance().find("TestSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    void* raw = obj.raw();
    auto* prop_id = meta->get_property("id");
    prop_id->set(raw, meta_any(42));

    auto cloned = meta->clone(raw);
    EXPECT_TRUE(cloned.has_value());
    EXPECT_EQ(cloned.type_id(), meta->type_id());

    auto* cloned_raw = cloned.raw();
    auto* cloned_prop = meta->get_property("id");
    auto cloned_val = cloned_prop->get(cloned_raw);
    EXPECT_EQ(cloned_val.get<int>(), 42);
}

TEST_F(ReflectRegistryTest, EnumValueLookup) {
    auto* color_meta = reflect::registry::instance().find("TestColor");
    ASSERT_NE(color_meta, nullptr);

    auto* enum_info = color_meta->enum_info();
    ASSERT_NE(enum_info, nullptr);

    int64_t red_val = 0;
    EXPECT_TRUE(enum_info->value_of("Red", red_val));

    auto red_name = enum_info->name_of(red_val);
    EXPECT_EQ(red_name, string_view("Red"));
}

TEST_F(ReflectRegistryTest, EnumEntriesCount) {
    auto* color_meta = reflect::registry::instance().find("TestColor");
    ASSERT_NE(color_meta, nullptr);

    auto* enum_info = color_meta->enum_info();
    ASSERT_NE(enum_info, nullptr);

    EXPECT_EQ(enum_info->entries().size(), 3u);
}

TEST_F(ReflectRegistryTest, TransientCheck) {
    auto* meta = reflect::registry::instance().find("TestSimple");
    ASSERT_NE(meta, nullptr);

    auto* prop = meta->get_property("id");
    ASSERT_NE(prop, nullptr);
    EXPECT_FALSE(prop->is_transient());
    EXPECT_FALSE(prop->is_required());
    EXPECT_FALSE(prop->is_readonly());
}

TEST(NexusRsvpIntegration, SimpleClassRegistered) {
    auto* meta = registry::instance().find("NexusRsvpTestSimple");
    ASSERT_NE(meta, nullptr);
    EXPECT_EQ(meta->name(), string_view("NexusRsvpTestSimple"));
    EXPECT_GT(meta->size(), 0u);
}

TEST(NexusRsvpIntegration, SimpleClassPropertiesExist) {
    auto* meta = registry::instance().find("NexusRsvpTestSimple");
    ASSERT_NE(meta, nullptr);

    auto* prop_id = meta->get_property("id");
    ASSERT_NE(prop_id, nullptr);
    EXPECT_EQ(prop_id->name(), string_view("id"));

    auto* prop_name = meta->get_property("name");
    ASSERT_NE(prop_name, nullptr);
    EXPECT_EQ(prop_name->name(), string_view("name"));

    auto* prop_value = meta->get_property("value");
    ASSERT_NE(prop_value, nullptr);
    EXPECT_EQ(prop_value->name(), string_view("value"));
}

TEST(NexusRsvpIntegration, SimpleClassCreateAndGetSet) {
    auto* meta = registry::instance().find("NexusRsvpTestSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    ASSERT_TRUE(obj.has_value());

    void* raw = obj.raw();
    ASSERT_NE(raw, nullptr);

    auto* prop_id = meta->get_property("id");
    prop_id->set(raw, meta_any(42));
    auto val = prop_id->get(raw);
    EXPECT_EQ(val.get<int>(), 42);
}

TEST(NexusRsvpIntegration, SimpleClassPropertyAttrs) {
    auto* meta = registry::instance().find("NexusRsvpTestSimple");
    ASSERT_NE(meta, nullptr);

    auto* prop_value = meta->get_property("value");
    ASSERT_NE(prop_value, nullptr);
    EXPECT_TRUE(prop_value->is_optional());
}

TEST(NexusRsvpIntegration, BaseClassRegistered) {
    auto* meta = registry::instance().find("NexusRsvpTestBase");
    ASSERT_NE(meta, nullptr);

    auto* prop = meta->get_property("base_field");
    ASSERT_NE(prop, nullptr);
}

TEST(NexusRsvpIntegration, DerivedClassRegistered) {
    auto* derived = registry::instance().find("NexusRsvpTestDerived");
    ASSERT_NE(derived, nullptr);
    EXPECT_TRUE(derived->is_derived_from("NexusRsvpTestBase"));
}

TEST(NexusRsvpIntegration, DerivedClassHasAllProperties) {
    auto* derived = registry::instance().find("NexusRsvpTestDerived");
    ASSERT_NE(derived, nullptr);

    auto props = derived->all_properties();
    EXPECT_GE(props.size(), 2u);

    auto* extra = derived->get_property("extra");
    ASSERT_NE(extra, nullptr);
    EXPECT_EQ(extra->name(), string_view("extra"));
}

TEST(NexusRsvpIntegration, ClassWithFuncRegistered) {
    auto* meta = registry::instance().find("NexusRsvpTestWithFunc");
    ASSERT_NE(meta, nullptr);

    auto* prop_count = meta->get_property("count");
    ASSERT_NE(prop_count, nullptr);

    auto* func_reset = meta->get_function("reset");
    EXPECT_NE(func_reset, nullptr);

    auto* func_compute = meta->get_function("compute");
    EXPECT_NE(func_compute, nullptr);
}

TEST(NexusRsvpIntegration, EnumRegistered) {
    auto* meta = registry::instance().find("NexusRsvpTestColor");
    ASSERT_NE(meta, nullptr);
    EXPECT_TRUE(meta->is_enum());
    EXPECT_NE(meta->enum_info(), nullptr);
}

TEST(NexusRsvpIntegration, EnumValueLookup) {
    auto* meta = registry::instance().find("NexusRsvpTestColor");
    ASSERT_NE(meta, nullptr);
    auto* ei = meta->enum_info();
    ASSERT_NE(ei, nullptr);

    EXPECT_EQ(ei->entries().size(), 3u);

    int64_t val = 0;
    EXPECT_TRUE(ei->value_of("Red", val));
    EXPECT_EQ(val, static_cast<int64_t>(NexusRsvpTestColor::Red));

    EXPECT_EQ(ei->name_of(static_cast<int64_t>(NexusRsvpTestColor::Green)), string_view("Green"));
}

TEST(NexusRsvpIntegration, SignalNameRegistered) {
    auto* meta = registry::instance().find("NexusRsvpTestWithSignal");
    ASSERT_NE(meta, nullptr);

    const auto& sigs = meta->signal_names();
    bool found = false;
    for (const auto& s: sigs) {
        if (s == "onChanged") {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
}

TEST(NexusRsvpIntegration, SignalBaseTypeErasure) {
    NexusRsvpTestWithSignal obj;
    signal_base* base = &obj.onChanged;
    ASSERT_NE(base, nullptr);
    EXPECT_FALSE(base->is_blocked());
    EXPECT_EQ(base->slot_count(), 0u);

    base->block();
    EXPECT_TRUE(base->is_blocked());
    base->unblock();
    EXPECT_FALSE(base->is_blocked());
}

TEST(NexusRsvpIntegration, FunctionInvoke) {
    auto* meta = registry::instance().find("NexusRsvpTestWithFunc");
    ASSERT_NE(meta, nullptr);

    NexusRsvpTestWithFunc obj;
    obj.count = 10;

    auto* func_reset = meta->get_function("reset");
    ASSERT_NE(func_reset, nullptr);
    func_reset->invoke(&obj);
    EXPECT_EQ(obj.count, 0);

    auto* func_compute = meta->get_function("compute");
    ASSERT_NE(func_compute, nullptr);
    vector<meta_any> args;
    args.emplace_back(3);
    args.emplace_back(4);
    auto result = func_compute->invoke(&obj, args);
    EXPECT_EQ(result.get<int>(), 7);
}

TEST(NexusRsvpIntegration, ClassWithAttrsRegistered) {
    auto* meta = registry::instance().find("NexusRsvpTestWithAttrs");
    ASSERT_NE(meta, nullptr);

    auto* prop_req = meta->get_property("required_id");
    ASSERT_NE(prop_req, nullptr);
    EXPECT_TRUE(prop_req->is_required());

    auto* prop_trans = meta->get_property("transient_val");
    ASSERT_NE(prop_trans, nullptr);
    EXPECT_TRUE(prop_trans->is_transient());
}

TEST(NexusRsvpIntegration, DynamicConnectSignalToSlot) {
    NexusRsvpTestWithSignal sender;
    NexusRsvpTestWithFunc receiver;
    receiver.count = 100;

    auto* sender_meta = registry::instance().find("NexusRsvpTestWithSignal");
    if (!sender_meta) {
        FAIL() << "NexusRsvpTestWithSignal not registered";
        return;
    }

    auto* receiver_meta = registry::instance().find("NexusRsvpTestWithFunc");
    if (!receiver_meta) {
        FAIL() << "NexusRsvpTestWithFunc not registered";
        return;
    }

    auto* slot = receiver_meta->get_function("setCount");
    if (!slot) {
        FAIL() << "setCount function not found";
        return;
    }

    signal_base* psig = &sender.onChanged;
    bool ok = registry::connect_signal_to_slot(psig, slot, &receiver);
    EXPECT_TRUE(ok);

    sender.onChanged.emit(42);
    EXPECT_EQ(receiver.count, 42);
}

TEST(NexusRsvpIntegration, DynamicProperty) {
    auto* meta = registry::instance().find("NexusRsvpTestSimple");
    ASSERT_NE(meta, nullptr);

    meta_property::getter get = [](const void*) -> meta_any { return meta_any(99); };
    meta_property::setter set = [](void*, const meta_any&) {};
    auto dyn_prop = make_unique<meta_property>("dynamic_val", type_id_for<int>(), move(get), move(set), PROP_NONE);
    meta->add_property("dynamic_val", move(dyn_prop));

    auto* prop = meta->get_property("dynamic_val");
    ASSERT_NE(prop, nullptr);
    EXPECT_EQ(prop->name(), string_view("dynamic_val"));

    NexusRsvpTestSimple obj;
    EXPECT_EQ(prop->get(&obj).get<int>(), 99);
}
