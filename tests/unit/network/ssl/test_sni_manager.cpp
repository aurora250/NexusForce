#include <NeForce/network/ssl/sni_manager.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SniManagerTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SniManagerTest, NewManagerIsEmpty) {
    sni_manager sni;
    EXPECT_EQ(sni.host_count(), 0u);
    EXPECT_FALSE(sni.has_host("example.com"));
}

TEST_F(SniManagerTest, AddAndCheckHost) {
    sni_manager sni;
    sni.add_host("example.com", ssl_context{});
    EXPECT_EQ(sni.host_count(), 1u);
    EXPECT_TRUE(sni.has_host("example.com"));
}

TEST_F(SniManagerTest, RemoveHost) {
    sni_manager sni;
    sni.add_host("example.com", ssl_context{});
    sni.add_host("test.com", ssl_context{});
    EXPECT_EQ(sni.host_count(), 2u);
    sni.remove_host("example.com");
    EXPECT_EQ(sni.host_count(), 1u);
    EXPECT_FALSE(sni.has_host("example.com"));
    EXPECT_TRUE(sni.has_host("test.com"));
}

TEST_F(SniManagerTest, ExactHostnameMatch) {
    sni_manager sni;
    ssl_context ctx;
    sni.add_host("api.example.com", move(ctx));

    auto* selected = sni.select_ssl_ctx("api.example.com");
    EXPECT_NE(selected, nullptr);
}

TEST_F(SniManagerTest, NonMatchingHostnameReturnsDefault) {
    sni_manager sni;
    sni.add_host("example.com", ssl_context{});
    auto* selected = sni.select_ssl_ctx("unknown.com");
    EXPECT_EQ(selected, nullptr);
}

TEST_F(SniManagerTest, SelectContextReturnsMatchingPointer) {
    sni_manager sni;
    sni.add_host("api.example.com", ssl_context{});
    const ssl_context* selected = sni.select_context("API.example.com");
    EXPECT_NE(selected, nullptr);
}

TEST_F(SniManagerTest, WildcardMatchesSingleLabelOnly) {
    sni_manager sni;
    sni.add_host("*.example.com", ssl_context{});
    EXPECT_NE(sni.select_context("www.example.com"), nullptr);
    EXPECT_EQ(sni.select_context("a.b.example.com"), nullptr);
    EXPECT_EQ(sni.select_context("example.com"), nullptr);
}

TEST_F(SniManagerTest, CaseInsensitiveMatch) {
    sni_manager sni;
    sni.add_host("Example.COM", ssl_context{});
    EXPECT_TRUE(sni.has_host("example.com"));
}

TEST_F(SniManagerTest, DefaultContextFallsBackWhenNoExactOrWildcardMatch) {
    sni_manager sni;
    EXPECT_EQ(sni.select_context("example.com"), nullptr);
    ssl_context expected(ssl_method::tls_server);
    sni.set_default_context(move(expected));
    const ssl_context* selected = sni.select_context("unknown.example");
    ASSERT_NE(selected, nullptr);
    EXPECT_TRUE(selected->is_valid());
    const ssl_context* empty_name = sni.select_context("");
    ASSERT_NE(empty_name, nullptr);
    EXPECT_EQ(empty_name, selected);
    EXPECT_NE(sni.select_ssl_ctx("unknown.example"), nullptr);
    const optional<ssl_context> shared = sni.share_context("unknown.example");
    ASSERT_TRUE(shared.has_value());
    EXPECT_EQ(shared->native_handle(), selected->native_handle());
    const optional<ssl_context> fallback = sni.share_context("other.example");
    ASSERT_TRUE(fallback.has_value());
    EXPECT_EQ(fallback->native_handle(), selected->native_handle());
    sni_manager empty;
    EXPECT_FALSE(empty.share_context("other.example").has_value());
}

TEST_F(SniManagerTest, WildcardEdgeCasesAndShortPatterns) {
    sni_manager sni;
    sni.add_host("*.example.com", ssl_context{});
    sni.add_host("*invalid", ssl_context{});
    sni.add_host("*", ssl_context{});
    EXPECT_EQ(sni.select_context("example.com"), nullptr);
    EXPECT_EQ(sni.select_context(".example.com"), nullptr);
    EXPECT_EQ(sni.select_context("deep.sub.example.com"), nullptr);
    EXPECT_NE(sni.select_context("WWW.EXAMPLE.COM"), nullptr);
    EXPECT_EQ(sni.select_context("invalid"), nullptr);
    sni.remove_host("missing.example");
    EXPECT_EQ(sni.host_count(), 3u);
}

TEST_F(SniManagerTest, MinimumWildcardPatternLengthMatches) {
    sni_manager sni;
    sni.add_host("*.a", ssl_context{});
    EXPECT_NE(sni.select_context("x.a"), nullptr);
    EXPECT_EQ(sni.select_context(".a"), nullptr);
    EXPECT_EQ(sni.select_context("x.y.a"), nullptr);
}
