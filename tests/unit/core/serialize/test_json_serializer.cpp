#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/serialize/json_serializer.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <gtest/gtest.h>
#include <helper/serialize.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::serialize;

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
