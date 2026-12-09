#include <NeForce/network/http/http_server.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

class HttpCookieTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpCookieTest, ParseSimpleCookie) {
    auto c = http_cookie::parse("sessionId=abc123");
    EXPECT_EQ(c.name.cookie_name(), "sessionId");
    EXPECT_EQ(c.value, "abc123");
    EXPECT_EQ(c.path, "/");
    EXPECT_FALSE(c.secure);
    EXPECT_FALSE(c.http_only);
}

TEST_F(HttpCookieTest, ParseCookieWithAttributes) {
    auto c = http_cookie::parse("token=xyz789; Path=/api; HttpOnly; Secure; Max-Age=3600; SameSite=Lax");
    EXPECT_EQ(c.name.cookie_name(), "token");
    EXPECT_EQ(c.value, "xyz789");
    EXPECT_EQ(c.path, "/api");
    EXPECT_TRUE(c.http_only);
    EXPECT_TRUE(c.secure);
    EXPECT_EQ(c.max_age, seconds{3600});
    EXPECT_EQ(c.same_site, "Lax");
}

TEST_F(HttpCookieTest, ParseCookieWithDomain) {
    auto c = http_cookie::parse("id=1; Domain=example.com; Path=/app");
    EXPECT_EQ(c.name.cookie_name(), "id");
    EXPECT_EQ(c.domain, "example.com");
    EXPECT_EQ(c.path, "/app");
}

TEST_F(HttpCookieTest, ParseEmptyHeaderReturnsDefaultCookie) {
    auto c = http_cookie::parse("");
    EXPECT_EQ(c.name.cookie_name(), "UNKNOWN");
    EXPECT_TRUE(c.is_valid());
}

TEST_F(HttpCookieTest, ParseWithDefaults) {
    auto c = http_cookie::parse("x=1", "default.com", "/default");
    EXPECT_EQ(c.domain, "default.com");
    EXPECT_EQ(c.path, "/default");
}

TEST_F(HttpCookieTest, ToStringGeneratesSetCookieFormat) {
    http_cookie c;
    c.name = http_cookie_name{"session"};
    c.value = "abc";
    c.path = "/";
    c.http_only = true;
    c.secure = true;
    c.max_age = seconds{3600};

    auto result = c.to_string();
    EXPECT_TRUE(result.contains("session=abc"));
    EXPECT_TRUE(result.contains("Path=/"));
    EXPECT_TRUE(result.contains("HttpOnly"));
    EXPECT_TRUE(result.contains("Secure"));
    EXPECT_TRUE(result.contains("Max-Age=3600"));
}

TEST_F(HttpCookieTest, IsValidRejectsEmptyName) {
    http_cookie c;
    c.name = http_cookie_name{""};
    EXPECT_FALSE(c.is_valid());
}

TEST_F(HttpCookieTest, IsValidRejectsMaxAgeZero) {
    http_cookie c;
    c.name = http_cookie_name{"test"};
    c.value = "1";
    c.max_age = seconds{0};
    EXPECT_FALSE(c.is_valid());
}

TEST_F(HttpCookieTest, IsExpiredReturnsTrueForMaxAgeZero) {
    http_cookie c;
    c.name = http_cookie_name{"test"};
    c.value = "1";
    c.max_age = seconds{0};
    EXPECT_TRUE(c.is_expired());
}

TEST_F(HttpCookieTest, IsExpiredReturnsFalseForSessionCookie) {
    http_cookie c;
    c.name = http_cookie_name{"test"};
    c.value = "1";
    c.max_age = seconds{-1};
    EXPECT_FALSE(c.is_expired());
}

TEST_F(HttpCookieTest, SetExpiresFromNowSetsFutureExpires) {
    http_cookie c;
    c.name = http_cookie_name{"test"};
    c.set_expires_from_now(seconds{3600});
    EXPECT_GT(c.expires, datetime::now());
    EXPECT_TRUE(c.is_valid());
}

class HttpSessionTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpSessionTest, SessionHandleResolvesOnlyWhenDereferenced) {
    http_session session;
    session.id = "lazy";
    int resolutions = 0;

    http_session_handle handle;
    handle.set_resolver([&] {
        ++resolutions;
        return &session;
    });

    EXPECT_EQ(resolutions, 0);
    EXPECT_TRUE(handle == nullptr);
    EXPECT_FALSE(handle != nullptr);
    EXPECT_EQ(resolutions, 0);
    EXPECT_EQ(handle.materialized(), nullptr);

    EXPECT_EQ(handle.get(), &session);
    EXPECT_EQ(resolutions, 1);
    EXPECT_EQ(handle.get(), &session);
    EXPECT_EQ(resolutions, 1);

    handle.reset();
    EXPECT_EQ(handle.materialized(), nullptr);
    EXPECT_TRUE(handle == nullptr);
}

TEST_F(HttpSessionTest, SessionHandlePointerAssignmentDoesNotResolve) {
    http_session session;
    int resolutions = 0;

    http_session_handle handle;
    handle.set_resolver([&] {
        ++resolutions;
        return &session;
    });

    http_session* assigned = &session;
    handle = assigned;
    EXPECT_EQ(handle.materialized(), &session);
    EXPECT_EQ(resolutions, 0);
}

TEST_F(HttpSessionTest, NewSessionIsValid) {
    http_session s;
    s.id = "test-session-id";
    EXPECT_TRUE(s.is_valid());
    EXPECT_TRUE(s.is_new);
}

TEST_F(HttpSessionTest, InvalidatedSessionIsNotValid) {
    http_session s;
    s.id = "test-session-id";
    s.invalidate();
    EXPECT_FALSE(s.is_valid());
}

TEST_F(HttpSessionTest, SessionWithoutIdIsNotValid) {
    http_session s;
    EXPECT_FALSE(s.is_valid());
}

TEST_F(HttpSessionTest, SetAndGetData) {
    http_session s;
    s.id = "test";
    s.set("key1", "value1");
    EXPECT_EQ(s.get("key1"), "value1");
    EXPECT_TRUE(s.contains("key1"));
}

TEST_F(HttpSessionTest, OperatorBracketAccessesData) {
    http_session s;
    s.id = "test";
    s["user"] = "john";
    EXPECT_EQ(s["user"], "john");
}

TEST_F(HttpSessionTest, RemoveData) {
    http_session s;
    s.id = "test";
    s.set("key1", "value1");
    EXPECT_TRUE(s.remove("key1"));
    EXPECT_FALSE(s.contains("key1"));
    EXPECT_FALSE(s.remove("nonexistent"));
}

TEST_F(HttpSessionTest, ClearRemovesAllData) {
    http_session s;
    s.id = "test";
    s.set("a", "1");
    s.set("b", "2");
    s.clear();
    EXPECT_FALSE(s.contains("a"));
    EXPECT_FALSE(s.contains("b"));
}

TEST_F(HttpSessionTest, TouchUpdatesLastAccess) {
    http_session s;
    s.id = "test";
    auto before = s.last_access;
    this_thread::sleep_for(seconds{1});
    s.touch();
    auto after = s.last_access;
    EXPECT_GT(after, before);
    EXPECT_FALSE(s.is_new);
}

TEST_F(HttpSessionTest, ExpiredReturnsTrueWhenIdleTooLong) {
    http_session s;
    s.id = "test";
    s.max_age = seconds{1};
    s.last_access = datetime::now() - 10;
    EXPECT_TRUE(s.expired());
}

TEST_F(HttpSessionTest, ExpiredReturnsFalseForActiveSession) {
    http_session s;
    s.id = "test";
    s.max_age = seconds{3600};
    EXPECT_FALSE(s.expired());
}

TEST_F(HttpSessionTest, CustomMaxInactiveOverridesDefault) {
    http_session s;
    s.id = "test";
    s.max_age = seconds{3600};
    s.last_access = datetime::now() - 5;
    EXPECT_TRUE(s.expired(seconds{1}));
}

TEST_F(HttpSessionTest, ConcurrentTouchDataAndExpiryChecks) {
    http_session session;
    session.id = "concurrent";
    session.max_age = seconds{3600};

    constexpr uint32_t rounds{500};

    vector<thread> workers;
    workers.emplace_back([&] {
        for (uint32_t i = 0; i < rounds; ++i) {
            session.touch();
        }
    });
    workers.emplace_back([&] {
        for (uint32_t i = 0; i < rounds; ++i) {
            session.set("key", "value");
            ignore = session.get("key");
        }
    });
    workers.emplace_back([&] {
        for (uint32_t i = 0; i < rounds; ++i) {
            ignore = session.is_valid();
            ignore = session.expired();
            ignore = session.idle_time();
            ignore = session.session_id();
        }
    });

    for (auto& worker: workers) {
        worker.join();
    }

    EXPECT_TRUE(session.is_valid());
    EXPECT_FALSE(session.is_new_session());
    EXPECT_EQ(session.get("key"), "value");
}

TEST_F(HttpSessionTest, SessionEvictionByOldest) {
    http_server::session_manager mgr;
    mgr.set_max_sessions(2);

    auto* s1 = mgr.get_session("", true);
    ASSERT_NE(s1, nullptr);
    s1->set_max_age(seconds{86400});
    string id1 = s1->session_id();

    auto* s2 = mgr.get_session("", true);
    ASSERT_NE(s2, nullptr);
    s2->set_max_age(seconds{86400});
    string id2 = s2->session_id();

    ASSERT_NE(id1, id2);
    ASSERT_EQ(mgr.session_count(), 2u);

    s1->set_last_access(datetime::now() - 10000);

    auto* s3 = mgr.get_session("", true);
    ASSERT_NE(s3, nullptr);
    s3->set_max_age(seconds{86400});

    bool s1_exists = mgr.session_exists(id1);
    bool s2_exists = mgr.session_exists(id2);
    EXPECT_EQ(mgr.session_count(), 2u);
    EXPECT_FALSE(s1_exists);
    EXPECT_TRUE(s2_exists);
    EXPECT_TRUE(mgr.session_exists(s3->session_id()));
}

class SessionRegenerateTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SessionRegenerateTest, RegenerateIdChangesId) {
    http_session s;
    s.id = "original-id";
    s.set("data", "preserved");
    auto old_id = s.id;

    s.regenerate_id();
    EXPECT_NE(s.id, old_id);
    EXPECT_FALSE(s.id.empty());
}

TEST_F(SessionRegenerateTest, RegenerateIdPreservesData) {
    http_session s;
    s.id = "original-id";
    s.set("key1", "value1");
    s.set("key2", "value2");

    s.regenerate_id();
    EXPECT_EQ(s.get("key1"), "value1");
    EXPECT_EQ(s.get("key2"), "value2");
    EXPECT_TRUE(s.is_new);
}

TEST_F(SessionRegenerateTest, RegeneratedIdIsRandom) {
    http_session s1;
    http_session s2;
    s1.regenerate_id();
    s2.regenerate_id();
    EXPECT_NE(s1.id, s2.id);
}

TEST_F(SessionRegenerateTest, RegeneratedIdHasEntropy) {
    http_session s;
    s.regenerate_id();
    EXPECT_GE(s.id.size(), 32u);
    bool has_variation = false;
    for (size_t i = 1; i < s.id.size(); ++i) {
        if (s.id[i] != s.id[0]) {
            has_variation = true;
            break;
        }
    }
    EXPECT_TRUE(has_variation);
}

TEST_F(SessionRegenerateTest, TouchOnRegenerate) {
    http_session s;
    auto before = s.last_access;
    s.regenerate_id();
    EXPECT_GE(s.last_access, before);
}
