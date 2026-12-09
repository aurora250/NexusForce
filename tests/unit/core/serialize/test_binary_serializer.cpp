#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/serialize/binary_serializer.hpp>
#include <NeForce/core/serialize/serialize_exception.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::serialize;

struct SerializeSimple {
    int id = 0;
    string name;
    double value = 0.0;
};

struct SerializeNested {
    int count = 0;
    SerializeSimple child;
};

namespace {
    once_flag g_serialize_init;

    void ensure_serialize_registered() {
        call_once(g_serialize_init, [] {
            reflect::reflect<SerializeSimple>("SerializeSimple")
                    .property("id", &SerializeSimple::id)
                    .property("name", &SerializeSimple::name)
                    .property("value", &SerializeSimple::value, reflect::PROP_OPTIONAL)
                    .constructor()
                    .enable_clone();

            reflect::reflect<SerializeNested>("SerializeNested")
                    .property("count", &SerializeNested::count)
                    .property("child", &SerializeNested::child)
                    .constructor()
                    .enable_clone();

            NEFORCE_REFLECT_RESOLVE_BASES();
        });
    }
} // namespace


class BinarySerializerTest : public ::testing::Test {
protected:
    void SetUp() override { ensure_serialize_registered(); }
};

TEST_F(BinarySerializerTest, SerializeProducesData) {
    auto* meta = reflect::registry::instance().find("SerializeSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    void* raw = obj.raw();
    meta->get_property("id")->set(raw, reflect::meta_any(42));

    auto data = binary_serializer::serialize(obj);
    EXPECT_GT(data.size(), 10u);

    const auto magic = *reinterpret_cast<const uint32_t*>(data.data());
    EXPECT_EQ(endian::be_to_host(magic), binary_serializer::MAGIC);
}

TEST_F(BinarySerializerTest, DeserializeRoundTrip) {
    auto* meta = reflect::registry::instance().find("SerializeSimple");
    ASSERT_NE(meta, nullptr);

    auto obj = meta->create();
    void* raw = obj.raw();
    meta->get_property("id")->set(raw, reflect::meta_any(99));

    auto data = binary_serializer::serialize(obj);

    auto restored = binary_serializer::deserialize(data.data(), data.size());
    EXPECT_TRUE(restored.has_value());

    void* restored_raw = restored.raw();
    auto* prop = meta->get_property("id");
    auto restored_id = prop->get(restored_raw);
    EXPECT_EQ(restored_id.get<int>(), 99);
}

TEST_F(BinarySerializerTest, DeserializeInvalidData) {
    const byte_t empty[4] = {0, 0, 0, 0};
    EXPECT_THROW(binary_serializer::deserialize(empty, 4), deserialize_exception);
}

TEST_F(BinarySerializerTest, SerializeDefaultContext) {
    serialize_context ctx;
    EXPECT_FALSE(ctx.include_transient);
    EXPECT_EQ(ctx.version, 0u);
}
