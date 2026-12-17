#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/serialize/json_serializer.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <gtest/gtest.h>
#include <helper/serialize.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::serialize;

namespace {
    enum class json_test_color : int {
        red = 10,
        green = 20,
        blue = 30
    };

    struct json_primitive_holder {
        bool flag = false;
        char letter = 0;
        int integer = 0;
        unsigned int unsigned_integer = 0;
        int64_t wide_integer = 0;
        float single = 0.0f;
        double real = 0.0;
        long double extended = 0.0L;
    };

    struct json_typed_holder {
        double real = 0.0;
        float single = 0.0f;
        bool flag = false;
        uint64_t unsigned_wide = 0;
        long long signed_wide = 0;
        int integer = 0;
        string text;
    };

    struct json_enum_holder {
        json_test_color color = json_test_color::red;
    };

    struct json_container_holder {
        vector<int> values;
        vector<string> names;
        vector<serialize_simple> items;
    };

    struct json_array_only_holder {
        vector<int> values;
        serialize_simple child;
        int id = 0;
    };

    struct json_no_ctor_object {
        int value = 0;
    };

    struct json_no_ctor_container {
        vector<int> data;

        vector<int>::const_iterator begin() const { return data.begin(); }
        vector<int>::const_iterator end() const { return data.end(); }
        size_t size() const { return data.size(); }
        void push_back(const int value) { data.push_back(value); }
    };

    struct json_skip_property_host {
        bool saw_empty = false;
    };

    struct json_unsupported_host {
        int base = 0;
    };

    struct json_unregistered_property_host {
        bool saw_empty = false;
    };

    struct json_unregistered_payload {
        int secret = 0;
    };

    json_document parse_json(const string_view text) { return json_parser(text).parse(); }

    reflect::meta_type& register_primitive_holder() {
        return reflect::reflect<json_primitive_holder>("JsonPrimitiveHolder")
                .property("flag", &json_primitive_holder::flag)
                .property("letter", &json_primitive_holder::letter)
                .property("integer", &json_primitive_holder::integer)
                .property("unsigned_integer", &json_primitive_holder::unsigned_integer)
                .property("wide_integer", &json_primitive_holder::wide_integer)
                .property("single", &json_primitive_holder::single)
                .property("real", &json_primitive_holder::real)
                .property("extended", &json_primitive_holder::extended)
                .constructor()
                .meta();
    }

    reflect::meta_type& register_typed_holder() {
        return reflect::reflect<json_typed_holder>("JsonTypedHolder")
                .property("real", &json_typed_holder::real)
                .property("single", &json_typed_holder::single)
                .property("flag", &json_typed_holder::flag)
                .property("unsigned_wide", &json_typed_holder::unsigned_wide)
                .property("signed_wide", &json_typed_holder::signed_wide)
                .property("integer", &json_typed_holder::integer)
                .property("text", &json_typed_holder::text)
                .constructor()
                .meta();
    }

    void register_container_types() {
        reflect::reflect<vector<int>>("JsonIntVector").as_sequential_container<int>().constructor();
        reflect::reflect<vector<double>>("JsonDoubleVector").as_sequential_container<double>().constructor();
        reflect::reflect<vector<float>>("JsonFloatVector").as_sequential_container<float>().constructor();
        reflect::reflect<vector<int64_t>>("JsonInt64Vector").as_sequential_container<int64_t>().constructor();
        reflect::reflect<vector<string>>("JsonStringVector").as_sequential_container<string>().constructor();
        reflect::reflect<vector<serialize_simple>>("JsonSimpleVector")
                .as_sequential_container<serialize_simple>()
                .constructor();
        reflect::reflect<json_container_holder>("JsonContainerHolder")
                .property("values", &json_container_holder::values)
                .property("names", &json_container_holder::names)
                .property("items", &json_container_holder::items)
                .constructor();
        reflect::reflect<json_array_only_holder>("JsonArrayOnlyHolder")
                .property("values", &json_array_only_holder::values)
                .property("child", &json_array_only_holder::child)
                .property("id", &json_array_only_holder::id)
                .constructor();
    }
} // namespace


class JsonSerializerTest : public ::testing::Test {
protected:
    void SetUp() override { ensure_serialize_registered(); }
};

TEST_F(JsonSerializerTest, SerializeSimpleObject) {
    auto* meta = reflect::registry::instance().find("SerializeSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    void* raw = obj.raw();

    meta->get_property("id")->set(raw, reflect::meta_any(42));
    meta->get_property("name")->set(raw, reflect::meta_any(string("test")));
    meta->get_property("value")->set(raw, reflect::meta_any(3.14));

    auto json = json_serializer::serialize(obj);
    ASSERT_TRUE(json);
    EXPECT_TRUE(json->is_object());
}

TEST_F(JsonSerializerTest, SerializeToString) {
    auto* meta = reflect::registry::instance().find("SerializeSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    void* raw = obj.raw();
    meta->get_property("id")->set(raw, reflect::meta_any(1));
    meta->get_property("name")->set(raw, reflect::meta_any(string("hello")));

    auto str = json_serializer::to_string(obj);
    EXPECT_FALSE(str.empty());
}

TEST_F(JsonSerializerTest, SerializeEmptyObject) {
    reflect::meta_any empty;
    auto json = json_serializer::serialize(empty);
    EXPECT_TRUE(json->is_null());
}

TEST_F(JsonSerializerTest, SerializeTransientPropertySkip) {
    struct transient_probe {
        int visible_ = 1;
        int hidden_ = 2;
    };
    reflect::reflect<transient_probe>("JsonSerializeTransientProbe")
            .property("visible", &transient_probe::visible_)
            .property("hidden", &transient_probe::hidden_, reflect::PROP_TRANSIENT)
            .constructor();
    const reflect::meta_any object(transient_probe{});
    const auto without = json_serializer::serialize(object);
    ASSERT_TRUE(without->is_object());
    EXPECT_NE(without->as_object()->get_member("visible"), nullptr);
    EXPECT_EQ(without->as_object()->get_member("hidden"), nullptr);
    serialize_context context;
    context.include_transient = true;
    const auto with = json_serializer::serialize(object, context);
    ASSERT_TRUE(with->is_object());
    EXPECT_NE(with->as_object()->get_member("hidden"), nullptr);
}

TEST_F(JsonSerializerTest, DeserializeRoundTrip) {
    auto* meta = reflect::registry::instance().find("SerializeSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    void* raw = obj.raw();
    meta->get_property("id")->set(raw, reflect::meta_any(100));
    meta->get_property("name")->set(raw, reflect::meta_any(string("roundtrip")));

    auto json = json_serializer::serialize(obj);

    auto restored = json_serializer::deserialize(json.root(), *meta);
    EXPECT_TRUE(restored.has_value());

    void* restored_raw = restored.raw();
    auto* prop_id = meta->get_property("id");
    auto restored_id = prop_id->get(restored_raw);
    EXPECT_EQ(restored_id.get<int>(), 100);

    auto* prop_name = meta->get_property("name");
    auto restored_name = prop_name->get(restored_raw);
    EXPECT_EQ(restored_name.get<string>(), string("roundtrip"));
}

TEST_F(JsonSerializerTest, SerializePrimitiveTypesCoverEveryArithmeticBranch) {
    auto& meta = register_primitive_holder();
    json_primitive_holder holder;
    holder.flag = true;
    holder.letter = 'Z';
    holder.integer = -12;
    holder.unsigned_integer = 34;
    holder.wide_integer = -9000;
    holder.single = 1.5f;
    holder.real = -2.25;
    holder.extended = 3.5L;
    const auto doc = json_serializer::serialize(reflect::meta_any(holder));
    ASSERT_TRUE(doc->is_object());
    const auto object = doc->as_object();
    ASSERT_EQ(object.size(), 8u);
    ASSERT_NE(object.get_member("flag"), nullptr);
    EXPECT_TRUE(object.get_member("flag")->is_bool());
    EXPECT_TRUE(object.get_member("flag")->as_bool().get_value());
    ASSERT_NE(object.get_member("letter"), nullptr);
    EXPECT_TRUE(object.get_member("letter")->is_string());
    EXPECT_EQ(object.get_member("letter")->as_string().get_value(), string_view("Z"));
    ASSERT_NE(object.get_member("integer"), nullptr);
    EXPECT_TRUE(object.get_member("integer")->is_number());
    EXPECT_DOUBLE_EQ(object.get_member("integer")->as_number().get_value(), -12.0);
    ASSERT_NE(object.get_member("unsigned_integer"), nullptr);
    EXPECT_DOUBLE_EQ(object.get_member("unsigned_integer")->as_number().get_value(), 34.0);
    ASSERT_NE(object.get_member("wide_integer"), nullptr);
    EXPECT_DOUBLE_EQ(object.get_member("wide_integer")->as_number().get_value(), -9000.0);
    ASSERT_NE(object.get_member("single"), nullptr);
    EXPECT_DOUBLE_EQ(object.get_member("single")->as_number().get_value(), 1.5);
    ASSERT_NE(object.get_member("real"), nullptr);
    EXPECT_DOUBLE_EQ(object.get_member("real")->as_number().get_value(), -2.25);
    ASSERT_NE(object.get_member("extended"), nullptr);
    EXPECT_DOUBLE_EQ(object.get_member("extended")->as_number().get_value(), 3.5);
    EXPECT_NE(meta.get_property("flag"), nullptr);
}

TEST_F(JsonSerializerTest, SerializeAndDeserializeEnumByName) {
    auto& color_meta = reflect::registry::instance().register_type<json_test_color>("JsonTestEnum");
    auto enum_info = make_unique<reflect::meta_enum>("JsonTestEnum", reflect::type_id_for<int>());
    enum_info->add_entry("red", static_cast<int64_t>(json_test_color::red));
    enum_info->add_entry("green", static_cast<int64_t>(json_test_color::green));
    enum_info->add_entry("blue", static_cast<int64_t>(json_test_color::blue));
    color_meta.enum_info(neforce::move(enum_info));
    reflect::reflect<json_enum_holder>("JsonEnumHolder").property("color", &json_enum_holder::color).constructor();
    json_enum_holder holder;
    holder.color = json_test_color::blue;
    const auto doc = json_serializer::serialize(reflect::meta_any(holder));
    ASSERT_TRUE(doc->is_object());
    const auto* member = doc->as_object().get_member("color");
    ASSERT_NE(member, nullptr);
    ASSERT_TRUE(member->is_string());
    EXPECT_EQ(member->as_string().get_value(), string_view("blue"));
}

TEST_F(JsonSerializerTest, SerializeContainersRecursively) {
    register_container_types();
    json_container_holder holder;
    holder.values = {1, 2, 3};
    holder.names.push_back("alpha");
    holder.names.push_back("beta");
    serialize_simple first;
    first.id = 7;
    first.name = "first";
    first.value = 2.5;
    holder.items.push_back(first);
    const auto doc = json_serializer::serialize(reflect::meta_any(holder));
    ASSERT_TRUE(doc->is_object());
    const auto object = doc->as_object();
    const auto* values = object.get_member("values");
    ASSERT_NE(values, nullptr);
    ASSERT_TRUE(values->is_array());
    const auto values_array = values->as_array();
    ASSERT_EQ(values_array.size(), 3u);
    EXPECT_DOUBLE_EQ(values_array.get_element(0)->as_number().get_value(), 1.0);
    EXPECT_DOUBLE_EQ(values_array.get_element(2)->as_number().get_value(), 3.0);
    const auto* names = object.get_member("names");
    ASSERT_NE(names, nullptr);
    ASSERT_TRUE(names->is_array());
    EXPECT_EQ(names->as_array().get_element(0)->as_string().get_value(), string_view("alpha"));
    const auto* items = object.get_member("items");
    ASSERT_NE(items, nullptr);
    ASSERT_TRUE(items->is_array());
    const auto* item = items->as_array().get_element(0);
    ASSERT_NE(item, nullptr);
    ASSERT_TRUE(item->is_object());
    EXPECT_DOUBLE_EQ(item->as_object().get_member("id")->as_number().get_value(), 7.0);
    EXPECT_EQ(item->as_object().get_member("name")->as_string().get_value(), string_view("first"));

    const auto& meta = *reflect::registry::instance().find("JsonContainerHolder");
    const auto restored = json_serializer::deserialize(doc.root(), meta);
    const auto* back = restored.cast<json_container_holder>();
    ASSERT_NE(back, nullptr);
    ASSERT_EQ(back->values.size(), 3u);
    EXPECT_EQ(back->values[0], 1);
    EXPECT_EQ(back->values[2], 3);
    ASSERT_EQ(back->names.size(), 2u);
    EXPECT_EQ(back->names[1], "beta");
    ASSERT_EQ(back->items.size(), 1u);
    EXPECT_EQ(back->items[0].id, 7);
    EXPECT_EQ(back->items[0].name, "first");
}

TEST_F(JsonSerializerTest, SerializeSkipsNullPropertiesAndRejectsUnregisteredTypes) {
    auto& skip_meta = reflect::reflect<json_skip_property_host>("JsonSkipPropertyHost").constructor().meta();
    skip_meta.property(
            "nullable", reflect::type_id_for<int>(),
            [](const void*) -> reflect::meta_any { return reflect::meta_any{}; },
            [](void* obj, const reflect::meta_any& value) {
                static_cast<json_skip_property_host*>(obj)->saw_empty = !value.has_value();
            },
            reflect::PROP_NONE);
    const auto skipped = json_serializer::serialize(reflect::meta_any(json_skip_property_host{}));
    ASSERT_TRUE(skipped->is_object());
    EXPECT_EQ(skipped->as_object().size(), 0u);
    EXPECT_EQ(skipped->as_object().get_member("nullable"), nullptr);

    EXPECT_THROW((void) json_serializer::serialize(reflect::meta_any(json_unregistered_payload{5})),
                 serialize_exception);

    auto& unsupported_meta = reflect::reflect<json_unsupported_host>("JsonUnsupportedHost")
                                     .property("base", &json_unsupported_host::base)
                                     .constructor()
                                     .meta();
    unsupported_meta.property(
            "payload", reflect::type_id_for<json_unregistered_payload>(),
            [](const void*) -> reflect::meta_any { return reflect::meta_any(json_unregistered_payload{5}); },
            [](void*, const reflect::meta_any&) {}, reflect::PROP_NONE);
    EXPECT_THROW((void) json_serializer::serialize(reflect::meta_any(json_unsupported_host{})), serialize_exception);
}

TEST_F(JsonSerializerTest, DeserializeRejectsInvalidShapesAndParsesFromString) {
    auto* meta = reflect::registry::instance().find("SerializeSimple");
    ASSERT_NE(meta, nullptr);
    const json_document null_doc = parse_json("null"_sv);
    EXPECT_TRUE(null_doc.root().is_null());
    EXPECT_FALSE(json_serializer::deserialize(null_doc.root(), *meta).has_value());
    const json_document number_doc = parse_json("5"_sv);
    EXPECT_THROW((void) json_serializer::deserialize(number_doc.root(), *meta), deserialize_exception);
    const json_document array_doc = parse_json("[1]"_sv);
    EXPECT_THROW((void) json_serializer::deserialize(array_doc.root(), *meta), deserialize_exception);
    EXPECT_THROW((void) json_serializer::from_string("null", *meta), deserialize_exception);
    EXPECT_THROW((void) json_serializer::from_string("{", *meta), json_exception);
    const auto restored = json_serializer::from_string("{\"id\":7,\"name\":\"str\"}", *meta);
    const auto* simple = restored.cast<serialize_simple>();
    ASSERT_NE(simple, nullptr);
    EXPECT_EQ(simple->id, 7);
    EXPECT_EQ(simple->name, "str");

    reflect::reflect<json_no_ctor_container>("JsonNoCtorContainer").as_sequential_container<int>();
    const auto& container_meta = *reflect::registry::instance().find("JsonNoCtorContainer");
    const json_document container_doc = parse_json("[1,2]"_sv);
    EXPECT_THROW((void) json_serializer::deserialize(container_doc.root(), container_meta), deserialize_exception);

    reflect::reflect<json_no_ctor_object>("JsonNoCtorObject").property("value", &json_no_ctor_object::value);
    const auto& object_meta = *reflect::registry::instance().find("JsonNoCtorObject");
    const json_document object_doc = parse_json("{\"value\":1}"_sv);
    EXPECT_THROW((void) json_serializer::deserialize(object_doc.root(), object_meta), deserialize_exception);
}

TEST_F(JsonSerializerTest, DeserializeObjectHandlesEveryMemberKind) {
    auto& typed_meta = register_typed_holder();
    const json_document typed_doc = parse_json(
            "{\"real\":2.5,\"single\":1.5,\"flag\":true,\"unsigned_wide\":7,\"signed_wide\":8,\"integer\":42,"
            "\"text\":\"hello\"}"_sv);
    const auto typed_result = json_serializer::deserialize(typed_doc.root(), typed_meta);
    const auto* typed = typed_result.cast<json_typed_holder>();
    ASSERT_NE(typed, nullptr);
    EXPECT_DOUBLE_EQ(typed->real, 2.5);
    EXPECT_FLOAT_EQ(typed->single, 1.5f);
    EXPECT_TRUE(typed->flag);
    EXPECT_EQ(typed->integer, 42);
    EXPECT_EQ(typed->text, "hello");

    const json_document false_doc = parse_json("{\"flag\":0}"_sv);
    const auto false_result = json_serializer::deserialize(false_doc.root(), typed_meta);
    const auto* false_typed = false_result.cast<json_typed_holder>();
    ASSERT_NE(false_typed, nullptr);
    EXPECT_FALSE(false_typed->flag);

    auto* simple_meta = reflect::registry::instance().find("SerializeSimple");
    ASSERT_NE(simple_meta, nullptr);
    const json_document null_member_doc = parse_json("{\"id\":null,\"name\":null,\"value\":null}"_sv);
    const auto null_member_result = json_serializer::deserialize(null_member_doc.root(), *simple_meta);
    const auto* null_simple = null_member_result.cast<serialize_simple>();
    ASSERT_NE(null_simple, nullptr);
    EXPECT_EQ(null_simple->id, 0);
    EXPECT_TRUE(null_simple->name.empty());
    EXPECT_DOUBLE_EQ(null_simple->value, 0.0);

    const json_document unknown_doc = parse_json("{\"ghost\":123,\"id\":9,\"name\":\"ok\"}"_sv);
    const auto unknown_result = json_serializer::deserialize(unknown_doc.root(), *simple_meta);
    const auto* unknown_simple = unknown_result.cast<serialize_simple>();
    ASSERT_NE(unknown_simple, nullptr);
    EXPECT_EQ(unknown_simple->id, 9);
    EXPECT_EQ(unknown_simple->name, "ok");

    auto* nested_meta = reflect::registry::instance().find("SerializeNested");
    ASSERT_NE(nested_meta, nullptr);
    const json_document nested_doc = parse_json("{\"count\":5,\"child\":{\"id\":6,\"name\":\"kid\"}}"_sv);
    const auto nested_result = json_serializer::deserialize(nested_doc.root(), *nested_meta);
    const auto* nested = nested_result.cast<serialize_nested>();
    ASSERT_NE(nested, nullptr);
    EXPECT_EQ(nested->count, 5);
    EXPECT_EQ(nested->child.id, 6);
    EXPECT_EQ(nested->child.name, "kid");

    register_container_types();
    const auto& array_only_meta = *reflect::registry::instance().find("JsonArrayOnlyHolder");
    const json_document array_doc = parse_json("{\"values\":[1,2],\"child\":[],\"id\":[4]}"_sv);
    const auto array_result = json_serializer::deserialize(array_doc.root(), array_only_meta);
    const auto* array_holder = array_result.cast<json_array_only_holder>();
    ASSERT_NE(array_holder, nullptr);
    ASSERT_EQ(array_holder->values.size(), 2u);
    EXPECT_EQ(array_holder->values[1], 2);
    EXPECT_EQ(array_holder->child.id, 0);
    EXPECT_EQ(array_holder->id, 0);

    const auto& container_meta = *reflect::registry::instance().find("JsonContainerHolder");
    const json_document container_object_doc = parse_json("{\"values\":{},\"names\":[],\"items\":[]}"_sv);
    const auto container_object_result = json_serializer::deserialize(container_object_doc.root(), container_meta);
    const auto* container_object = container_object_result.cast<json_container_holder>();
    ASSERT_NE(container_object, nullptr);
    EXPECT_TRUE(container_object->values.empty());
    EXPECT_TRUE(container_object->names.empty());
    EXPECT_TRUE(container_object->items.empty());

    auto& unregistered_meta =
            reflect::reflect<json_unregistered_property_host>("JsonUnregisteredPropertyHost").constructor().meta();
    unregistered_meta.property(
            "payload", reflect::type_id_for<json_unregistered_payload>(),
            [](const void*) -> reflect::meta_any { return reflect::meta_any{}; },
            [](void* obj, const reflect::meta_any& value) {
                static_cast<json_unregistered_property_host*>(obj)->saw_empty = !value.has_value();
            },
            reflect::PROP_NONE);
    const json_document unregistered_doc = parse_json("{\"payload\":{}}"_sv);
    const auto unregistered_result = json_serializer::deserialize(unregistered_doc.root(), unregistered_meta);
    const auto* unregistered_host = unregistered_result.cast<json_unregistered_property_host>();
    ASSERT_NE(unregistered_host, nullptr);
    EXPECT_TRUE(unregistered_host->saw_empty);
}

TEST_F(JsonSerializerTest, DeserializeContainersCoversElementKindsAndPrimitiveTargets) {
    register_container_types();
    auto& reg = reflect::registry::instance();
    auto* int_meta = reg.find(reflect::type_id_for<vector<int>>());
    ASSERT_NE(int_meta, nullptr);
    const json_document int_doc = parse_json("[1,null,true,\"s\",{},[],2]"_sv);
    const auto int_result = json_serializer::deserialize(int_doc.root(), *int_meta);
    const auto* ints = int_result.cast<vector<int>>();
    ASSERT_NE(ints, nullptr);
    ASSERT_EQ(ints->size(), 2u);
    EXPECT_EQ((*ints)[0], 1);
    EXPECT_EQ((*ints)[1], 2);

    auto* double_meta = reg.find(reflect::type_id_for<vector<double>>());
    ASSERT_NE(double_meta, nullptr);
    const json_document double_doc = parse_json("[1.5,2.5]"_sv);
    const auto double_result = json_serializer::deserialize(double_doc.root(), *double_meta);
    const auto* doubles = double_result.cast<vector<double>>();
    ASSERT_NE(doubles, nullptr);
    ASSERT_EQ(doubles->size(), 2u);
    EXPECT_DOUBLE_EQ((*doubles)[0], 1.5);
    EXPECT_DOUBLE_EQ((*doubles)[1], 2.5);

    auto* float_meta = reg.find(reflect::type_id_for<vector<float>>());
    ASSERT_NE(float_meta, nullptr);
    const json_document float_doc = parse_json("[0.5]"_sv);
    const auto float_result = json_serializer::deserialize(float_doc.root(), *float_meta);
    const auto* floats = float_result.cast<vector<float>>();
    ASSERT_NE(floats, nullptr);
    ASSERT_EQ(floats->size(), 1u);
    EXPECT_FLOAT_EQ((*floats)[0], 0.5f);

    auto* int64_meta = reg.find(reflect::type_id_for<vector<int64_t>>());
    ASSERT_NE(int64_meta, nullptr);
    const json_document int64_doc = parse_json("[7,-8]"_sv);
    const auto int64_result = json_serializer::deserialize(int64_doc.root(), *int64_meta);
    const auto* int64s = int64_result.cast<vector<int64_t>>();
    ASSERT_NE(int64s, nullptr);
    ASSERT_EQ(int64s->size(), 2u);
    EXPECT_EQ((*int64s)[0], 7);
    EXPECT_EQ((*int64s)[1], -8);

    auto* string_meta = reg.find(reflect::type_id_for<vector<string>>());
    ASSERT_NE(string_meta, nullptr);
    const json_document string_doc = parse_json("[\"a\",\"b\"]"_sv);
    const auto string_result = json_serializer::deserialize(string_doc.root(), *string_meta);
    const auto* strings = string_result.cast<vector<string>>();
    ASSERT_NE(strings, nullptr);
    ASSERT_EQ(strings->size(), 2u);
    EXPECT_EQ((*strings)[0], "a");
    EXPECT_EQ((*strings)[1], "b");

    auto* simple_vector_meta = reg.find(reflect::type_id_for<vector<serialize_simple>>());
    ASSERT_NE(simple_vector_meta, nullptr);
    const json_document simple_doc = parse_json("[{\"id\":3,\"name\":\"n\"},null,{},\"x\",5]"_sv);
    const auto simple_result = json_serializer::deserialize(simple_doc.root(), *simple_vector_meta);
    const auto* simples = simple_result.cast<vector<serialize_simple>>();
    ASSERT_NE(simples, nullptr);
    ASSERT_EQ(simples->size(), 2u);
    EXPECT_EQ((*simples)[0].id, 3);
    EXPECT_EQ((*simples)[0].name, "n");
    EXPECT_EQ((*simples)[1].id, 0);
    EXPECT_TRUE((*simples)[1].name.empty());
}
