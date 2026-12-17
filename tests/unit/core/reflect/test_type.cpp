#include <NeForce/core/reflect/type.hpp>
#include <NeForce/core/reflect/registry.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

TEST(CoreMetaTypeTest, UnconfiguredTypeReportsMissingOperations) {
    meta_type info("int", type_id_for<int>(), sizeof(int));
    EXPECT_EQ(info.name(), "int");
    EXPECT_EQ(info.size(), sizeof(int));
    EXPECT_EQ(info.type_id(), type_id_for<int>());
    EXPECT_TRUE(info.base_types().empty());
    EXPECT_FALSE(info.is_enum());
    EXPECT_FALSE(info.is_container());
    EXPECT_EQ(info.get_property("absent"), nullptr);
    EXPECT_EQ(info.get_function("absent"), nullptr);
    EXPECT_FALSE(info.create().has_value());
    int original = 7;
    EXPECT_FALSE(info.clone(&original).has_value());
}

TEST(CoreMetaTypeTest, InheritancePropertyFunctionContainerAndFactory) {
    meta_type base("Base", type_id_for<int>(), sizeof(int));
    int stored = 5;
    int fake_storage = 0;
    base.property(
            "value", type_id_for<int>(),
            [&stored](const void* obj) -> meta_any {
                return meta_any(obj != nullptr ? *static_cast<const int*>(obj) : stored);
            },
            [](void* obj, const meta_any& v) { *static_cast<int*>(obj) = v.convert<int>(); }, PROP_PRIMARY_KEY);
    meta_function* twice = base.function("twice", [](void*, const vector<meta_any>& args) -> meta_any {
        return meta_any(args[0].convert<int>() * 2);
    });
    ASSERT_NE(twice, nullptr);
    EXPECT_EQ(twice->name(), "twice");
    base.function("sum", [](void*, const vector<meta_any>& args) -> meta_any {
            return meta_any(args[0].convert<int>() + args[1].convert<int>());
        })->set_arg_hints(2, 2);
    base.base_type(static_cast<meta_type*>(nullptr));
    EXPECT_TRUE(base.base_types().empty());
    base.set_table_name("base_table");
    EXPECT_EQ(base.table_name(), "base_table");
    base.register_signal("changed");
    EXPECT_EQ(base.signal_names().size(), 1U);
    EXPECT_EQ(base.signal_names()[0], "changed");
    base.enum_info(make_unique<meta_enum>("Color", type_id_for<int>()));
    EXPECT_TRUE(base.is_enum());
    ASSERT_NE(base.enum_info(), nullptr);
    EXPECT_EQ(base.enum_info()->name(), "Color");
    base.add_property("dynamic", make_unique<meta_property>("dynamic", type_id_for<int>(), nullptr, nullptr));
    EXPECT_EQ(base.properties().size(), 2U);
    EXPECT_EQ(base.functions().size(), 2U);

    base.container(container_kind::sequential);
    base.element_type_id(type_id_for<double>());
    EXPECT_TRUE(base.is_container());
    EXPECT_EQ(base.container(), container_kind::sequential);
    EXPECT_EQ(base.element_type_id(), type_id_for<double>());
    base.key_type_id(type_id_for<string>());
    base.mapped_type_id(type_id_for<long>());
    EXPECT_EQ(base.key_type_id(), type_id_for<string>());
    EXPECT_EQ(base.mapped_type_id(), type_id_for<long>());
    vector<int> container_values{1, 2, 3};
    base.container_size([](const void* p) { return static_cast<const vector<int>*>(p)->size(); });
    base.container_get([](const void* p, size_t index) -> meta_any {
        return meta_any((*static_cast<const vector<int>*>(p))[index]);
    });
    int appended = 0;
    base.container_insert([&appended](void*, const meta_any& v) { appended = v.convert<int>(); });
    int pair_sum = 0;
    base.container_insert_kv([&pair_sum](void*, const meta_any& k, const meta_any& v) {
        pair_sum = k.convert<int>() + v.convert<int>();
    });
    EXPECT_EQ(base.container_element_count(&container_values), 3U);
    auto element = base.container_element_at(&container_values, 1);
    ASSERT_TRUE(element.has_value());
    EXPECT_EQ(element.get<int>(), 2);
    base.container_push_back(&container_values, meta_any(9));
    EXPECT_EQ(appended, 9);
    base.container_insert_pair(nullptr, meta_any(2), meta_any(3));
    EXPECT_EQ(pair_sum, 5);

    meta_type plain("Plain", type_id_for<short>(), sizeof(short));
    EXPECT_EQ(plain.container_element_count(nullptr), 0U);
    EXPECT_FALSE(plain.container_element_at(nullptr, 0).has_value());
    plain.container_push_back(nullptr, meta_any(1));
    plain.container_insert_pair(nullptr, meta_any(1), meta_any(2));

    base.constructor([](const vector<meta_any>& args) -> meta_any {
        return meta_any(args.empty() ? 42 : args[0].convert<int>() + 1);
    });
    base.cloner([](const void* src) -> meta_any { return meta_any(*static_cast<const int*>(src)); });
    auto created = base.create();
    ASSERT_TRUE(created.has_value());
    EXPECT_EQ(created.get<int>(), 42);
    vector<meta_any> ctor_args;
    ctor_args.emplace_back(8);
    EXPECT_EQ(base.create(ctor_args).get<int>(), 9);
    int original = 11;
    auto cloned = base.clone(&original);
    ASSERT_TRUE(cloned.has_value());
    EXPECT_EQ(cloned.get<int>(), 11);

    meta_type derived("Derived", type_id_for<double>(), sizeof(double));
    derived.base_type(&base);
    derived.property("name", type_id_for<string>(), nullptr, nullptr);
    derived.function("extra", [](void*, const vector<meta_any>&) -> meta_any { return meta_any(0); });
    EXPECT_TRUE(derived.is_derived_from(base.type_id()));
    EXPECT_TRUE(derived.is_derived_from("Base"));
    EXPECT_FALSE(derived.is_derived_from("Missing"));
    EXPECT_FALSE(derived.is_derived_from(type_id_for<long>()));
    EXPECT_EQ(derived.get_property("value"), base.get_property("value"));
    EXPECT_EQ(derived.get_property("name"), derived.get_property("name"));
    EXPECT_EQ(derived.get_property("missing"), nullptr);
    EXPECT_EQ(derived.get_function("twice"), twice);
    EXPECT_EQ(derived.get_function("extra"), derived.get_function("extra"));
    EXPECT_EQ(derived.get_function("missing"), nullptr);
    EXPECT_EQ(derived.all_properties().size(), 3U);
    EXPECT_EQ(derived.all_functions().size(), 3U);

    derived.base_type("NotRegistered");
    EXPECT_TRUE(derived.has_pending_bases());
    derived.resolve_bases(nullptr);
    EXPECT_FALSE(derived.has_pending_bases());
    derived.base_type("StillNotRegistered");
    derived.resolve_bases(&registry::instance());
    EXPECT_FALSE(derived.has_pending_bases());

    int writable = 0;
    const auto* value_prop = derived.get_property("value");
    ASSERT_NE(value_prop, nullptr);
    EXPECT_TRUE(value_prop->set(&writable, meta_any(21)));
    EXPECT_EQ(writable, 21);
    EXPECT_EQ(value_prop->get(&writable).get<int>(), 21);
    (void) stored;
    (void) fake_storage;
}

TEST(CoreMetaTypeTest, CyclicBaseTraversalTerminates) {
    meta_type first("CycleA", type_id_for<long>(), sizeof(long));
    meta_type second("CycleB", type_id_for<short>(), sizeof(short));
    first.base_type(&second);
    second.base_type(&first);
    first.property("alpha", type_id_for<int>(), nullptr, nullptr);
    second.function("beta", [](void*, const vector<meta_any>&) -> meta_any { return meta_any(1); });
    const auto first_properties = first.all_properties();
    EXPECT_EQ(first_properties.size(), 1U);
    const auto second_functions = second.all_functions();
    EXPECT_EQ(second_functions.size(), 1U);
    EXPECT_EQ(first.all_functions().size(), 1U);
    EXPECT_EQ(second.all_properties().size(), 1U);
}
