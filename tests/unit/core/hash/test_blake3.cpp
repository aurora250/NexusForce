#include <NeForce/core/hash/blake3.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector blake3_pattern(const size_t length) {
        byte_vector data;
        data.reserve(length);
        for (size_t i = 0; i < length; ++i) {
            data.push_back(static_cast<byte_t>(i % 251));
        }
        return data;
    }
} // namespace


TEST(BLAKE3Test, KnownVectors) {
    EXPECT_EQ(BLAKE3::hash_hex(const_byte_view{}), "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262");
    const byte_t abc[] = {'a', 'b', 'c'};
    EXPECT_EQ(BLAKE3::hash_hex(const_byte_view{abc, 3}),
              "6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85");
    const string_view fox{"The quick brown fox jumps over the lazy dog"};
    EXPECT_EQ(blake3(fox), "2f1514181aadccd913abd94cfa592701a5686ab23f8df1dff1b74710febc6d4a");
}

TEST(BLAKE3Test, ChunkBoundaries) {
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(1).view()),
              "2d3adedff11b61f14c886e35afa036736dcd87a74d27b5c1510225d0f592e213");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(63).view()),
              "e9bc37a594daad83be9470df7f7b3798297c3d834ce80ba85d6e207627b7db7b");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(64).view()),
              "4eed7141ea4a5cd4b788606bd23f46e212af9cacebacdc7d1f4c6dc7f2511b98");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(65).view()),
              "de1e5fa0be70df6d2be8fffd0e99ceaa8eb6e8c93a63f2d8d1c30ecb6b263dee");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(1023).view()),
              "10108970eeda3eb932baac1428c7a2163b0e924c9a9e25b35bba72b28f70bd11");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(1024).view()),
              "42214739f095a406f3fc83deb889744ac00df831c10daa55189b5d121c855af7");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(1025).view()),
              "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444");
}

TEST(BLAKE3Test, TreeMerging) {
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(2048).view()),
              "e776b6028c7cd22a4d0ba182a8bf62205d2ef576467e838ed6f2529b85fba24a");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(2049).view()),
              "5f4d72f40d7a5f82b15ca2b2e44b1de3c2ef86c426c95c1af0b6879522563030");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(3072).view()),
              "b98cb0ff3623be03326b373de6b9095218513e64f1ee2edd2525c7ad1e5cffd2");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(4096).view()),
              "015094013f57a5277b59d8475c0501042c0b642e531b0a1c8f58d2163229e969");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(8192).view()),
              "aae792484c8efe4f19e2ca7d371d8c467ffb10748d8a5a1ae579948f718a2a63");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(16384).view()),
              "f875d6646de28985646f34ee13be9a576fd515f76b5b0a26bb324735041ddde4");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(31744).view()),
              "62b6960e1a44bcc1eb1a611a8d6235b6b4b78f32e7abc4fb4c6cdcce94895c47");
}

TEST(BLAKE3Test, Avx2PartialChunkBoundaries) {
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(8193).view()),
              "bab6c09cb8ce8cf459261398d2e7aef35700bf488116ceb94a36d0f5f1b7bc3b");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(9216).view()),
              "e5ef79624045ef3e98fd23342e61d7eb965997b32928f9de591cd0d465a223fb");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(10241).view()),
              "1699265a918273dfcf0cb6fc0105a41c31bac3f019cd1e307714b015de25b769");
    EXPECT_EQ(BLAKE3::hash_hex(blake3_pattern(16385).view()),
              "1dabe216be2578830263b049de1639f39f05a4da616b9b78c7a5e4e41662fd1f");
}

TEST(BLAKE3Test, Xof) {
    const byte_t abc[] = {'a', 'b', 'c'};
    const const_byte_view view{abc, 3};
    EXPECT_EQ(BLAKE3::hash_xof(view, 131), [&] {
        const string hex = "6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85"
                           "1fb250ae7393f5d02813b65d521a0d492d9ba09cf7ce7f4cffd900f23374bf0b"
                           "c08a1fb0b38ed276181ccbd9f7b7edbddf9f86404ad7929605f6ffa3fb1ac879"
                           "83105f013384f2f11d38879c985d47003804b905f0c38975e28d36804bb60d8c"
                           "303653";
        byte_vector expected;
        for (size_t i = 0; i + 1 < hex.size(); i += 2) {
            expected.push_back(static_cast<byte_t>(hexadecimal::xdigit_value(hex[i]) << 4 |
                                                   hexadecimal::xdigit_value(hex[i + 1])));
        }
        return expected;
    }());
    EXPECT_EQ(BLAKE3::hash_xof(view, 32), BLAKE3::hash(view));
    EXPECT_TRUE(BLAKE3::hash_xof(view, 0).empty());
}

TEST(BLAKE3Test, KeyedHash) {
    byte_vector key;
    for (size_t i = 0; i < 32; ++i) {
        key.push_back(static_cast<byte_t>(i));
    }
    const byte_t abc[] = {'a', 'b', 'c'};
    EXPECT_EQ(BLAKE3::keyed_hash(key.view(), const_byte_view{abc, 3}), [&] {
        const string hex = "6da54495d8152f2bcba87bd7282df70901cdb66b4448ed5f4c7bd2852b8b5532";
        byte_vector expected;
        for (size_t i = 0; i + 1 < hex.size(); i += 2) {
            expected.push_back(static_cast<byte_t>(hexadecimal::xdigit_value(hex[i]) << 4 |
                                                   hexadecimal::xdigit_value(hex[i + 1])));
        }
        return expected;
    }());
    EXPECT_THROW(BLAKE3::keyed_hash(const_byte_view{abc, 3}, const_byte_view{abc, 3}), value_exception);
}

TEST(BLAKE3Test, DeriveKey) {
    const string_view context{"NexusForce BLAKE3 test"};
    const string_view material{"material-1234567890"};
    EXPECT_EQ(BLAKE3::derive_key(const_byte_view{reinterpret_cast<const byte_t*>(context.data()), context.size()},
                                 const_byte_view{reinterpret_cast<const byte_t*>(material.data()), material.size()},
                                 64),
              [&] {
                  const string hex = "874a03ee0399af148ee9f497de21b99912bc18be62f4af09cab84201a2771d54"
                                     "a5ae3421bf608b93bf249e192d9fda5b6e559a01be054e26702a0607d18df987";
                  byte_vector expected;
                  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
                      expected.push_back(static_cast<byte_t>(hexadecimal::xdigit_value(hex[i]) << 4 |
                                                             hexadecimal::xdigit_value(hex[i + 1])));
                  }
                  return expected;
              }());
}

TEST(BLAKE3Test, Convenience) {
    const byte_t data[] = {0x00, 0x11, 0x22};
    const const_byte_view view{data, 3};
    const byte_vector bytes{data, 3};
    EXPECT_EQ(blake3(view), BLAKE3::hash(view));
    EXPECT_EQ(blake3(bytes), BLAKE3::hash(view));
    EXPECT_EQ(blake3(string_view{"abc"}), BLAKE3::hash_hex(const_byte_view{reinterpret_cast<const byte_t*>("abc"), 3}));
}
