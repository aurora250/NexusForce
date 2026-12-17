#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/serialize/binary_serializer.hpp>
#include <NeForce/core/serialize/serialize_exception.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <gtest/gtest.h>
#include <helper/serialize.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::serialize;

namespace {
    enum class binary_test_color : int {
        red = 1,
        green = 2,
        blue = 3
    };

    struct binary_primitive_holder {
        bool flag = false;
        char letter = 0;
        short small = 0;
        unsigned short unsigned_small = 0;
        int integer = 0;
        unsigned int unsigned_integer = 0;
        long native_long = 0;
        unsigned long unsigned_long = 0;
        long long wide_signed = 0;
        unsigned long long wide_unsigned = 0;
        int64_t fixed_wide = 0;
        float single = 0.0f;
        double real = 0.0;
        string text;
    };

    struct binary_enum_holder {
        binary_test_color color = binary_test_color::red;
    };

    struct binary_int_vector_holder {
        vector<int> values;
    };

    struct binary_double_vector_holder {
        vector<double> values;
    };

    struct binary_int64_vector_holder {
        vector<int64_t> values;
    };

    struct binary_string_vector_holder {
        vector<string> values;
    };

    struct binary_simple_vector_holder {
        vector<serialize_simple> values;
    };

    struct binary_custom_container {
        vector<int> data;
    };

    struct binary_custom_holder {
        binary_custom_container items;
    };

    struct binary_flags_holder {
        int visible = 0;
        int hidden = 0;
        int readonly = 0;
    };

    struct binary_int_holder {
        int value = 0;
    };

    struct binary_string_holder {
        string text;
    };

    struct binary_nested_holder {
        serialize_simple child;
    };

    struct binary_null_property_host {
        bool saw_empty = false;
        int base = 0;
    };

    struct binary_unsupported_payload {
        int secret = 0;
    };

    struct binary_unsupported_host {
        bool saw_empty = false;
        int base = 0;
    };

    struct binary_no_ctor {
        int value = 0;
    };

    struct binary_unknown_int_holder {
        int value = 0;
    };

    struct binary_unknown_string_holder {
        string text;
    };

    struct binary_unknown_nested_holder {
        serialize_simple child;
    };

    struct binary_unknown_vectors_holder {
        vector<int> values;
    };

    struct binary_unknown_simples_holder {
        vector<serialize_simple> items;
    };

    struct binary_unknown_strings_holder {
        vector<string> items;
    };

    template <typename T>
    void append_be(vector<byte_t>& out, const T value) {
        const T encoded = endian::host_to_be(value);
        const auto* ptr = reinterpret_cast<const byte_t*>(&encoded);
        out.insert(out.end(), ptr, ptr + sizeof(T));
    }

    void append_bytes(vector<byte_t>& out, const string_view text) {
        out.insert(out.end(), reinterpret_cast<const byte_t*>(text.data()),
                   reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }

    void append_type_table(vector<byte_t>& out, const reflect::meta_type& meta) {
        const auto name = meta.name();
        append_be<uint16_t>(out, static_cast<uint16_t>(name.length()));
        append_bytes(out, name);
        append_be<uint64_t>(out, meta.type_id());
    }

    void append_object_header(vector<byte_t>& out, const reflect::meta_type& meta, const uint32_t prop_count) {
        append_be<uint32_t>(out, binary_serializer::MAGIC);
        append_be<uint16_t>(out, binary_serializer::VERSION);
        append_be<uint32_t>(out, 1);
        append_type_table(out, meta);
        append_be<uint32_t>(out, 1);
        append_be<uint64_t>(out, meta.type_id());
        append_be<uint32_t>(out, prop_count);
    }

    void append_prop_name(vector<byte_t>& out, const string_view name) {
        append_be<uint16_t>(out, static_cast<uint16_t>(name.length()));
        append_bytes(out, name);
    }

    void rename_first_property(vector<byte_t>& data, const reflect::meta_type& meta) {
        size_t offset = 4 + 2 + 4 + 2 + meta.name().length() + 8 + 4 + 8 + 4;
        ASSERT_LT(offset + 2, data.size());
        const uint16_t name_len = static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) | data[offset + 1]);
        offset += 2;
        ASSERT_LE(offset + name_len, data.size());
        for (size_t i = 0; i < name_len; ++i) {
            data[offset + i] = static_cast<byte_t>('x');
        }
    }

    reflect::meta_type& register_binary_primitive_holder() {
        return reflect::reflect<binary_primitive_holder>("BinaryPrimitiveHolder")
                .property("flag", &binary_primitive_holder::flag)
                .property("letter", &binary_primitive_holder::letter)
                .property("small", &binary_primitive_holder::small)
                .property("unsigned_small", &binary_primitive_holder::unsigned_small)
                .property("integer", &binary_primitive_holder::integer)
                .property("unsigned_integer", &binary_primitive_holder::unsigned_integer)
                .property("native_long", &binary_primitive_holder::native_long)
                .property("unsigned_long", &binary_primitive_holder::unsigned_long)
                .property("wide_signed", &binary_primitive_holder::wide_signed)
                .property("wide_unsigned", &binary_primitive_holder::wide_unsigned)
                .property("fixed_wide", &binary_primitive_holder::fixed_wide)
                .property("single", &binary_primitive_holder::single)
                .property("real", &binary_primitive_holder::real)
                .property("text", &binary_primitive_holder::text)
                .constructor()
                .meta();
    }

    reflect::meta_type& register_binary_vector_types() {
        reflect::reflect<vector<int>>("BinaryIntVector").as_sequential_container<int>().constructor();
        reflect::reflect<vector<double>>("BinaryDoubleVector").as_sequential_container<double>().constructor();
        reflect::reflect<vector<int64_t>>("BinaryInt64Vector").as_sequential_container<int64_t>().constructor();
        reflect::reflect<vector<string>>("BinaryStringVector").as_sequential_container<string>().constructor();
        reflect::reflect<vector<serialize_simple>>("BinarySimpleVector")
                .as_sequential_container<serialize_simple>()
                .constructor();
        return reflect::reflect<binary_int_vector_holder>("BinaryIntVectorHolder")
                .property("values", &binary_int_vector_holder::values)
                .constructor()
                .meta();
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

TEST_F(BinarySerializerTest, SerializeRejectsNullAndUnregisteredInputs) {
    EXPECT_TRUE(binary_serializer::serialize(reflect::meta_any{}).empty());
    EXPECT_THROW((void) binary_serializer::serialize(reflect::meta_any(binary_unsupported_payload{3})),
                 serialize_exception);
}

TEST_F(BinarySerializerTest, PrimitiveTypesRoundTripSupportedFields) {
    auto& meta = register_binary_primitive_holder();
    binary_primitive_holder holder;
    holder.flag = true;
    holder.letter = 'Q';
    holder.small = -7;
    holder.unsigned_small = 9;
    holder.integer = -1234;
    holder.unsigned_integer = 5678;
    holder.native_long = 4321;
    holder.unsigned_long = 8765;
    holder.wide_signed = -99;
    holder.wide_unsigned = 101;
    holder.fixed_wide = -123456789;
    holder.single = 1.25f;
    holder.real = -3.5;
    holder.text = string("a\0b", 3);
    const auto data = binary_serializer::serialize(reflect::meta_any(holder));
    ASSERT_GT(data.size(), 14u);
    const auto restored = binary_serializer::deserialize(data.data(), data.size());
    const auto* back = restored.cast<binary_primitive_holder>();
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->flag);
    EXPECT_EQ(back->letter, 'Q');
    EXPECT_EQ(back->small, -7);
    EXPECT_EQ(back->unsigned_small, 9);
    EXPECT_EQ(back->integer, -1234);
    EXPECT_EQ(back->unsigned_integer, 5678u);
    EXPECT_EQ(back->fixed_wide, -123456789);
    EXPECT_FLOAT_EQ(back->single, 1.25f);
    EXPECT_DOUBLE_EQ(back->real, -3.5);
    EXPECT_EQ(back->text, string("a\0b", 3));
    ASSERT_NE(meta.get_property("flag"), nullptr);
    EXPECT_EQ(meta.get_property("flag")->type_id(), reflect::type_id_for<bool>());
}

TEST_F(BinarySerializerTest, EnumAndTransientReadonlyPropertiesAreHandled) {
    auto& color_meta = reflect::registry::instance().register_type<binary_test_color>("BinaryTestEnum");
    auto enum_info = make_unique<reflect::meta_enum>("BinaryTestEnum", reflect::type_id_for<int>());
    enum_info->add_entry("red", static_cast<int64_t>(binary_test_color::red));
    enum_info->add_entry("green", static_cast<int64_t>(binary_test_color::green));
    enum_info->add_entry("blue", static_cast<int64_t>(binary_test_color::blue));
    color_meta.enum_info(neforce::move(enum_info));
    reflect::reflect<binary_enum_holder>("BinaryEnumHolder")
            .property("color", &binary_enum_holder::color)
            .constructor();
    binary_enum_holder enum_holder;
    enum_holder.color = binary_test_color::green;
    const auto enum_data = binary_serializer::serialize(reflect::meta_any(enum_holder));
    EXPECT_GT(enum_data.size(), 14u);
    const auto enum_restored = binary_serializer::deserialize(enum_data.data(), enum_data.size());
    ASSERT_TRUE(enum_restored.has_value());
    const auto* enum_back = enum_restored.cast<binary_enum_holder>();
    ASSERT_NE(enum_back, nullptr);
    EXPECT_EQ(enum_back->color, binary_test_color::red);

    reflect::reflect<binary_flags_holder>("BinaryFlagsHolder")
            .property("visible", &binary_flags_holder::visible)
            .property("hidden", &binary_flags_holder::hidden, reflect::PROP_TRANSIENT)
            .readonly_property("readonly", &binary_flags_holder::readonly)
            .constructor();
    binary_flags_holder flags;
    flags.visible = 3;
    flags.hidden = 5;
    flags.readonly = 9;
    const auto default_data = binary_serializer::serialize(reflect::meta_any(flags));
    const auto default_restored = binary_serializer::deserialize(default_data.data(), default_data.size());
    const auto* default_back = default_restored.cast<binary_flags_holder>();
    ASSERT_NE(default_back, nullptr);
    EXPECT_EQ(default_back->visible, 3);
    EXPECT_EQ(default_back->hidden, 0);
    EXPECT_EQ(default_back->readonly, 0);
    serialize_context context;
    context.include_transient = true;
    const auto transient_data = binary_serializer::serialize(reflect::meta_any(flags), context);
    EXPECT_GT(transient_data.size(), default_data.size());
    const auto transient_restored = binary_serializer::deserialize(transient_data.data(), transient_data.size());
    const auto* transient_back = transient_restored.cast<binary_flags_holder>();
    ASSERT_NE(transient_back, nullptr);
    EXPECT_EQ(transient_back->visible, 3);
    EXPECT_EQ(transient_back->hidden, 5);
    EXPECT_EQ(transient_back->readonly, 0);
}

TEST_F(BinarySerializerTest, ContainersRoundTripEveryElementKind) {
    register_binary_vector_types();
    auto& reg = reflect::registry::instance();

    reflect::reflect<binary_double_vector_holder>("BinaryDoubleVectorHolder")
            .property("values", &binary_double_vector_holder::values)
            .constructor();
    reflect::reflect<binary_int64_vector_holder>("BinaryInt64VectorHolder")
            .property("values", &binary_int64_vector_holder::values)
            .constructor();
    reflect::reflect<binary_string_vector_holder>("BinaryStringVectorHolder")
            .property("values", &binary_string_vector_holder::values)
            .constructor();
    reflect::reflect<binary_simple_vector_holder>("BinarySimpleVectorHolder")
            .property("values", &binary_simple_vector_holder::values)
            .constructor();
    ASSERT_NE(reg.find("BinaryDoubleVector"), nullptr);

    binary_int_vector_holder int_holder;
    int_holder.values = {1, 2, 3};
    const auto int_data = binary_serializer::serialize(reflect::meta_any(int_holder));
    const auto int_restored = binary_serializer::deserialize(int_data.data(), int_data.size());
    const auto* int_back = int_restored.cast<binary_int_vector_holder>();
    ASSERT_NE(int_back, nullptr);
    ASSERT_EQ(int_back->values.size(), 3u);
    EXPECT_EQ(int_back->values[1], 2);

    binary_double_vector_holder double_holder;
    double_holder.values = {1.5, 2.5};
    const auto double_data = binary_serializer::serialize(reflect::meta_any(double_holder));
    const auto double_restored = binary_serializer::deserialize(double_data.data(), double_data.size());
    const auto* double_back = double_restored.cast<binary_double_vector_holder>();
    ASSERT_NE(double_back, nullptr);
    ASSERT_EQ(double_back->values.size(), 2u);
    EXPECT_DOUBLE_EQ(double_back->values[0], 1.5);
    EXPECT_DOUBLE_EQ(double_back->values[1], 2.5);

    binary_int64_vector_holder int64_holder;
    int64_holder.values = {7, -8};
    const auto int64_data = binary_serializer::serialize(reflect::meta_any(int64_holder));
    const auto int64_restored = binary_serializer::deserialize(int64_data.data(), int64_data.size());
    const auto* int64_back = int64_restored.cast<binary_int64_vector_holder>();
    ASSERT_NE(int64_back, nullptr);
    ASSERT_EQ(int64_back->values.size(), 2u);
    EXPECT_EQ(int64_back->values[0], 7);
    EXPECT_EQ(int64_back->values[1], -8);

    binary_string_vector_holder string_holder;
    string_holder.values.push_back("alpha");
    string_holder.values.push_back(string("b\0c", 3));
    const auto string_data = binary_serializer::serialize(reflect::meta_any(string_holder));
    const auto string_restored = binary_serializer::deserialize(string_data.data(), string_data.size());
    const auto* string_back = string_restored.cast<binary_string_vector_holder>();
    ASSERT_NE(string_back, nullptr);
    ASSERT_EQ(string_back->values.size(), 2u);
    EXPECT_EQ(string_back->values[0], "alpha");
    EXPECT_EQ(string_back->values[1], string("b\0c", 3));

    binary_simple_vector_holder simple_holder;
    serialize_simple element;
    element.id = 11;
    element.name = "elem";
    element.value = 4.5;
    simple_holder.values.push_back(element);
    const auto simple_data = binary_serializer::serialize(reflect::meta_any(simple_holder));
    const auto simple_restored = binary_serializer::deserialize(simple_data.data(), simple_data.size());
    const auto* simple_back = simple_restored.cast<binary_simple_vector_holder>();
    ASSERT_NE(simple_back, nullptr);
    ASSERT_EQ(simple_back->values.size(), 1u);
    EXPECT_EQ(simple_back->values[0].id, 11);
    EXPECT_EQ(simple_back->values[0].name, "elem");
    EXPECT_DOUBLE_EQ(simple_back->values[0].value, 4.5);
}

TEST_F(BinarySerializerTest, ContainersWithNullElementTagAreDeserialized) {
    auto& container_meta = reflect::reflect<binary_custom_container>("BinaryCustomContainer").constructor().meta();
    container_meta.element_type_id(reflect::type_id_for<int>());
    container_meta.container(reflect::container_kind::sequential);
    container_meta.container_size(
            [](const void* ptr) -> size_t { return static_cast<const binary_custom_container*>(ptr)->data.size(); });
    container_meta.container_get([](const void* ptr, const size_t index) -> reflect::meta_any {
        const auto& values = static_cast<const binary_custom_container*>(ptr)->data;
        if (index == 0 || index - 1 >= values.size()) {
            return reflect::meta_any{};
        }
        return reflect::meta_any(values[index - 1]);
    });
    container_meta.container_insert([](void* ptr, const reflect::meta_any& value) {
        const auto* element = value.cast<int>();
        if (element != nullptr) {
            static_cast<binary_custom_container*>(ptr)->data.push_back(*element);
        }
    });
    reflect::reflect<binary_custom_holder>("BinaryCustomHolder")
            .property("items", &binary_custom_holder::items)
            .constructor();
    binary_custom_holder holder;
    holder.items.data = {5, 6};
    const auto data = binary_serializer::serialize(reflect::meta_any(holder));
    const auto restored = binary_serializer::deserialize(data.data(), data.size());
    const auto* back = restored.cast<binary_custom_holder>();
    ASSERT_NE(back, nullptr);
    ASSERT_EQ(back->items.data.size(), 1u);
    EXPECT_EQ(back->items.data[0], 5);
}

TEST_F(BinarySerializerTest, NullAndUnsupportedPropertiesUseZeroTag) {
    auto& null_meta = reflect::reflect<binary_null_property_host>("BinaryNullPropertyHost").constructor().meta();
    null_meta.property(
            "nullable", reflect::type_id_for<int>(),
            [](const void*) -> reflect::meta_any { return reflect::meta_any{}; },
            [](void* obj, const reflect::meta_any& value) {
                static_cast<binary_null_property_host*>(obj)->saw_empty = !value.has_value();
            },
            reflect::PROP_NONE);
    const auto null_data = binary_serializer::serialize(reflect::meta_any(binary_null_property_host{}));
    EXPECT_GT(null_data.size(), 14u);
    const auto null_restored = binary_serializer::deserialize(null_data.data(), null_data.size());
    const auto* null_back = null_restored.cast<binary_null_property_host>();
    ASSERT_NE(null_back, nullptr);
    EXPECT_TRUE(null_back->saw_empty);

    auto& unsupported_meta = reflect::reflect<binary_unsupported_host>("BinaryUnsupportedHost").constructor().meta();
    unsupported_meta.property(
            "payload", reflect::type_id_for<binary_unsupported_payload>(),
            [](const void*) -> reflect::meta_any { return reflect::meta_any(binary_unsupported_payload{5}); },
            [](void* obj, const reflect::meta_any& value) {
                static_cast<binary_unsupported_host*>(obj)->saw_empty = !value.has_value();
            },
            reflect::PROP_NONE);
    const auto unsupported_data = binary_serializer::serialize(reflect::meta_any(binary_unsupported_host{}));
    const auto unsupported_restored = binary_serializer::deserialize(unsupported_data.data(), unsupported_data.size());
    const auto* unsupported_back = unsupported_restored.cast<binary_unsupported_host>();
    ASSERT_NE(unsupported_back, nullptr);
    EXPECT_TRUE(unsupported_back->saw_empty);
}

TEST_F(BinarySerializerTest, RejectsMalformedHeaderAndMissingConstructors) {
    {
        vector<byte_t> data;
        append_be<uint32_t>(data, 0x12345678u);
        append_be<uint16_t>(data, binary_serializer::VERSION);
        append_be<uint32_t>(data, 0);
        append_be<uint32_t>(data, 0);
        ASSERT_EQ(data.size(), 14u);
        EXPECT_THROW((void) binary_serializer::deserialize(data.data(), data.size()), deserialize_exception);
    }
    {
        vector<byte_t> data;
        append_be<uint32_t>(data, binary_serializer::MAGIC);
        append_be<uint16_t>(data, binary_serializer::VERSION);
        append_be<uint32_t>(data, 0);
        append_be<uint32_t>(data, 1);
        append_be<uint64_t>(data, 0xDEADBEEFULL);
        append_be<uint32_t>(data, 0);
        EXPECT_THROW((void) binary_serializer::deserialize(data.data(), data.size()), deserialize_exception);
    }
    {
        reflect::reflect<binary_no_ctor>("BinaryNoCtor").property("value", &binary_no_ctor::value);
        vector<byte_t> data;
        append_be<uint32_t>(data, binary_serializer::MAGIC);
        append_be<uint16_t>(data, binary_serializer::VERSION);
        append_be<uint32_t>(data, 0);
        append_be<uint32_t>(data, 1);
        append_be<uint64_t>(data, reflect::type_id_for<binary_no_ctor>());
        append_be<uint32_t>(data, 0);
        EXPECT_THROW((void) binary_serializer::deserialize(data.data(), data.size()), deserialize_exception);
    }
    {
        vector<byte_t> data;
        append_be<uint32_t>(data, binary_serializer::MAGIC);
        append_be<uint16_t>(data, binary_serializer::VERSION);
        append_be<uint32_t>(data, 0);
        append_be<uint32_t>(data, 0);
        ASSERT_EQ(data.size(), 14u);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        EXPECT_FALSE(restored.has_value());
    }
}

TEST_F(BinarySerializerTest, TruncatedPayloadsStopSafely) {
    auto& int_holder_meta = reflect::reflect<binary_int_holder>("BinaryIntHolder")
                                    .property("value", &binary_int_holder::value)
                                    .constructor()
                                    .meta();
    auto& string_holder_meta = reflect::reflect<binary_string_holder>("BinaryStringHolder")
                                       .property("text", &binary_string_holder::text)
                                       .constructor()
                                       .meta();
    auto& nested_holder_meta = reflect::reflect<binary_nested_holder>("BinaryNestedHolder")
                                       .property("child", &binary_nested_holder::child)
                                       .constructor()
                                       .meta();
    auto& vector_holder_meta = register_binary_vector_types();
    (void) vector_holder_meta;

    {
        vector<byte_t> data;
        append_object_header(data, int_holder_meta, 1);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_int_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->value, 0);
    }
    {
        vector<byte_t> data;
        append_object_header(data, int_holder_meta, 1);
        append_be<uint16_t>(data, 10);
        append_bytes(data, "abc");
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_int_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->value, 0);
    }
    {
        vector<byte_t> data;
        append_object_header(data, int_holder_meta, 1);
        append_prop_name(data, "value");
        data.push_back(1);
        data.push_back(0);
        data.push_back(0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_int_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->value, 0);
    }
    {
        vector<byte_t> data;
        append_object_header(data, nested_holder_meta, 1);
        append_prop_name(data, "child");
        data.push_back(2);
        data.push_back(0);
        data.push_back(0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_nested_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->child.id, 0);
    }
    {
        vector<byte_t> data;
        append_object_header(data, nested_holder_meta, 1);
        append_prop_name(data, "child");
        data.push_back(2);
        append_be<uint32_t>(data, 100);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_nested_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->child.id, 0);
    }
    {
        vector<byte_t> data;
        append_object_header(data, nested_holder_meta, 1);
        append_prop_name(data, "child");
        data.push_back(2);
        append_be<uint32_t>(data, 14);
        append_be<uint32_t>(data, binary_serializer::MAGIC);
        append_be<uint16_t>(data, binary_serializer::VERSION);
        append_be<uint32_t>(data, 0);
        append_be<uint32_t>(data, 0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_nested_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->child.id, 0);
    }
    {
        const auto& holder_meta = *reflect::registry::instance().find("BinaryIntVectorHolder");
        vector<byte_t> data;
        append_object_header(data, holder_meta, 1);
        append_prop_name(data, "values");
        data.push_back(3);
        data.push_back(0);
        data.push_back(0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_int_vector_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->values.empty());
    }
    {
        const auto& holder_meta = *reflect::registry::instance().find("BinaryIntVectorHolder");
        vector<byte_t> data;
        append_object_header(data, holder_meta, 1);
        append_prop_name(data, "values");
        data.push_back(3);
        append_be<uint32_t>(data, 1);
        data.push_back(1);
        data.push_back(0);
        data.push_back(0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_int_vector_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->values.empty());
    }
    {
        const auto& holder_meta = *reflect::registry::instance().find("BinaryIntVectorHolder");
        vector<byte_t> data;
        append_object_header(data, holder_meta, 1);
        append_prop_name(data, "values");
        data.push_back(3);
        append_be<uint32_t>(data, 1);
        data.push_back(2);
        data.push_back(0);
        data.push_back(0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_int_vector_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->values.empty());
    }
    {
        const auto& holder_meta = *reflect::registry::instance().find("BinaryIntVectorHolder");
        vector<byte_t> data;
        append_object_header(data, holder_meta, 1);
        append_prop_name(data, "values");
        data.push_back(3);
        append_be<uint32_t>(data, 1);
        data.push_back(2);
        append_be<uint32_t>(data, 100);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_int_vector_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->values.empty());
    }
    {
        reflect::reflect<binary_string_vector_holder>("BinaryStringVectorHolder")
                .property("values", &binary_string_vector_holder::values)
                .constructor();
        const auto& holder_meta = *reflect::registry::instance().find("BinaryStringVectorHolder");
        vector<byte_t> data;
        append_object_header(data, holder_meta, 1);
        append_prop_name(data, "values");
        data.push_back(3);
        append_be<uint32_t>(data, 1);
        data.push_back(4);
        data.push_back(0);
        data.push_back(0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_string_vector_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->values.empty());
    }
    {
        const auto& holder_meta = *reflect::registry::instance().find("BinaryStringVectorHolder");
        vector<byte_t> data;
        append_object_header(data, holder_meta, 1);
        append_prop_name(data, "values");
        data.push_back(3);
        append_be<uint32_t>(data, 1);
        data.push_back(4);
        append_be<uint32_t>(data, 100);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_string_vector_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->values.empty());
    }
    {
        vector<byte_t> data;
        append_object_header(data, string_holder_meta, 1);
        append_prop_name(data, "text");
        data.push_back(4);
        data.push_back(0);
        data.push_back(0);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_string_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->text.empty());
    }
    {
        vector<byte_t> data;
        append_object_header(data, string_holder_meta, 1);
        append_prop_name(data, "text");
        data.push_back(4);
        append_be<uint32_t>(data, 100);
        const auto restored = binary_serializer::deserialize(data.data(), data.size());
        const auto* back = restored.cast<binary_string_holder>();
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->text.empty());
    }
}

TEST_F(BinarySerializerTest, UnknownPropertiesAreSkippedByTypeTag) {
    register_binary_vector_types();
    reflect::reflect<binary_unknown_int_holder>("BinaryUnknownIntHolder")
            .property("value", &binary_unknown_int_holder::value)
            .constructor();
    reflect::reflect<binary_unknown_string_holder>("BinaryUnknownStringHolder")
            .property("text", &binary_unknown_string_holder::text)
            .constructor();
    reflect::reflect<binary_unknown_nested_holder>("BinaryUnknownNestedHolder")
            .property("child", &binary_unknown_nested_holder::child)
            .constructor();
    reflect::reflect<binary_unknown_vectors_holder>("BinaryUnknownVectorsHolder")
            .property("values", &binary_unknown_vectors_holder::values)
            .constructor();
    reflect::reflect<binary_unknown_simples_holder>("BinaryUnknownSimplesHolder")
            .property("items", &binary_unknown_simples_holder::items)
            .constructor();
    reflect::reflect<binary_unknown_strings_holder>("BinaryUnknownStringsHolder")
            .property("items", &binary_unknown_strings_holder::items)
            .constructor();
    auto& reg = reflect::registry::instance();

    binary_unknown_int_holder int_holder;
    int_holder.value = 7;
    auto int_data = binary_serializer::serialize(reflect::meta_any(int_holder));
    rename_first_property(int_data, *reg.find("BinaryUnknownIntHolder"));
    const auto int_restored = binary_serializer::deserialize(int_data.data(), int_data.size());
    const auto* int_back = int_restored.cast<binary_unknown_int_holder>();
    ASSERT_NE(int_back, nullptr);
    EXPECT_EQ(int_back->value, 0);

    binary_unknown_string_holder string_holder;
    string_holder.text = "abc";
    auto string_data = binary_serializer::serialize(reflect::meta_any(string_holder));
    rename_first_property(string_data, *reg.find("BinaryUnknownStringHolder"));
    const auto string_restored = binary_serializer::deserialize(string_data.data(), string_data.size());
    const auto* string_back = string_restored.cast<binary_unknown_string_holder>();
    ASSERT_NE(string_back, nullptr);
    EXPECT_TRUE(string_back->text.empty());

    binary_unknown_nested_holder nested_holder;
    nested_holder.child.id = 5;
    auto nested_data = binary_serializer::serialize(reflect::meta_any(nested_holder));
    rename_first_property(nested_data, *reg.find("BinaryUnknownNestedHolder"));
    const auto nested_restored = binary_serializer::deserialize(nested_data.data(), nested_data.size());
    const auto* nested_back = nested_restored.cast<binary_unknown_nested_holder>();
    ASSERT_NE(nested_back, nullptr);
    EXPECT_EQ(nested_back->child.id, 0);

    binary_unknown_vectors_holder vectors_holder;
    vectors_holder.values = {1, 2};
    auto vectors_data = binary_serializer::serialize(reflect::meta_any(vectors_holder));
    rename_first_property(vectors_data, *reg.find("BinaryUnknownVectorsHolder"));
    const auto vectors_restored = binary_serializer::deserialize(vectors_data.data(), vectors_data.size());
    const auto* vectors_back = vectors_restored.cast<binary_unknown_vectors_holder>();
    ASSERT_NE(vectors_back, nullptr);
    EXPECT_TRUE(vectors_back->values.empty());

    binary_unknown_simples_holder simples_holder;
    serialize_simple element;
    element.id = 4;
    simples_holder.items.push_back(element);
    auto simples_data = binary_serializer::serialize(reflect::meta_any(simples_holder));
    rename_first_property(simples_data, *reg.find("BinaryUnknownSimplesHolder"));
    const auto simples_restored = binary_serializer::deserialize(simples_data.data(), simples_data.size());
    const auto* simples_back = simples_restored.cast<binary_unknown_simples_holder>();
    ASSERT_NE(simples_back, nullptr);
    EXPECT_TRUE(simples_back->items.empty());

    binary_unknown_strings_holder strings_holder;
    strings_holder.items.push_back("s");
    auto strings_data = binary_serializer::serialize(reflect::meta_any(strings_holder));
    rename_first_property(strings_data, *reg.find("BinaryUnknownStringsHolder"));
    const auto strings_restored = binary_serializer::deserialize(strings_data.data(), strings_data.size());
    const auto* strings_back = strings_restored.cast<binary_unknown_strings_holder>();
    ASSERT_NE(strings_back, nullptr);
    EXPECT_TRUE(strings_back->items.empty());
}
