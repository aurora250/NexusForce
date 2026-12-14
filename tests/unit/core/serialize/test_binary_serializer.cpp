#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/serialize/binary_serializer.hpp>
#include <NeForce/core/serialize/serialize_exception.hpp>
#include <gtest/gtest.h>
#include <helper/serialize.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::serialize;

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

TEST_F(BinarySerializerTest, RejectsNullAndShortHeaders) {
    EXPECT_THROW((void) binary_serializer::deserialize(nullptr, 0), deserialize_exception);
    const byte_t header[13]{};
    for (size_t size = 0; size <= sizeof(header); ++size) {
        SCOPED_TRACE(size);
        EXPECT_THROW((void) binary_serializer::deserialize(header, size), deserialize_exception);
    }
}

TEST_F(BinarySerializerTest, RoundTripPreservesNestedObjectAndExtremeValue) {
    serialize_nested source;
    source.count = -99;
    source.child.id = numeric_traits<int>::min();
    source.child.name = string("a\0b", 3);
    const auto data = binary_serializer::serialize(reflect::meta_any(source));
    const auto restored = binary_serializer::deserialize(data.data(), data.size());
    const auto* nested = restored.cast<serialize_nested>();
    ASSERT_NE(nested, nullptr);
    EXPECT_EQ(nested->count, -99);
    EXPECT_EQ(nested->child.id, numeric_traits<int>::min());
    EXPECT_EQ(nested->child.name, source.child.name);
    EXPECT_EQ(nested->child.name.size(), 3u);
}
