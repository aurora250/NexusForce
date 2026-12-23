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

TEST_F(HttpCookieTest, ParseAttributeEdgeCases) {
    auto c = http_cookie::parse("a=b; Domain=; Path=; Unknown=1; HttpOnly");
    EXPECT_EQ(c.name.cookie_name(), "a");
    EXPECT_EQ(c.value, "b");
    EXPECT_TRUE(c.domain.empty());
    EXPECT_TRUE(c.host_only);
    EXPECT_TRUE(c.path.empty());
    EXPECT_TRUE(c.http_only);
    EXPECT_FALSE(c.secure);
    EXPECT_EQ(c.same_site, "Strict");

    auto bad = http_cookie::parse("a=b; Max-Age=not-a-number");
    EXPECT_EQ(bad.max_age, seconds{-1});

    auto negative = http_cookie::parse("a=b; Max-Age=-5");
    EXPECT_EQ(negative.max_age, seconds{0});
    EXPECT_TRUE(negative.is_expired());
    EXPECT_FALSE(negative.is_valid());

    auto custom = http_cookie::parse("a=b; SameSite=None; Secure");
    EXPECT_EQ(custom.same_site, "None");
    EXPECT_TRUE(custom.secure);

    auto flag_only = http_cookie::parse("flag; Secure");
    EXPECT_TRUE(flag_only.secure);
    EXPECT_TRUE(flag_only.value.empty());
}

TEST_F(HttpCookieTest, ExpiresParsingAndExpirationPrecedence) {
    auto expired = http_cookie::parse("a=b; Expires=Wed, 21 Oct 2015 07:28:00 GMT");
    EXPECT_EQ(expired.max_age, seconds{-1});
    EXPECT_TRUE(expired.is_expired());
    EXPECT_FALSE(expired.is_valid());

    auto future = http_cookie::parse("a=b; Expires=Wed, 21 Oct 2099 07:28:00 GMT");
    EXPECT_FALSE(future.is_expired());
    EXPECT_TRUE(future.is_valid());

    auto invalid_expires = http_cookie::parse("a=b; Expires=not a date");
    EXPECT_FALSE(invalid_expires.is_expired());

    http_cookie max_age_wins;
    max_age_wins.name = http_cookie_name{"s"};
    max_age_wins.value = "v";
    max_age_wins.max_age = seconds{3600};
    max_age_wins.max_age_start = datetime::now();
    max_age_wins.expires = datetime::epoch();
    EXPECT_FALSE(max_age_wins.is_expired());
    EXPECT_TRUE(max_age_wins.is_valid());

    http_cookie elapsed;
    elapsed.name = http_cookie_name{"s"};
    elapsed.value = "v";
    elapsed.max_age = seconds{1};
    elapsed.max_age_start = datetime::now() - 10;
    EXPECT_TRUE(elapsed.is_expired());
    EXPECT_FALSE(elapsed.is_valid());

    http_cookie wildcard;
    wildcard.name = http_cookie_name{"s"};
    wildcard.value = "v";
    wildcard.max_age = seconds{3600};
    wildcard.max_age_start = datetime::now();
    EXPECT_FALSE(wildcard.is_expired());
}

TEST_F(HttpCookieTest, ToStringCoversAllAttributesAndEmptyName) {
    http_cookie c;
    c.name = http_cookie_name{"sid"};
    c.value = "v";
    c.domain = "example.com";
    c.path = "/app";
    c.max_age = seconds{120};
    c.max_age_start = datetime::now();
    c.expires = datetime::now() + 3600;
    c.secure = true;
    c.http_only = true;
    c.same_site = "Lax";
    const string text = c.to_string();
    EXPECT_TRUE(text.contains("sid=v"));
    EXPECT_TRUE(text.contains("; Domain=example.com"));
    EXPECT_TRUE(text.contains("; Path=/app"));
    EXPECT_TRUE(text.contains("; Max-Age=120"));
    EXPECT_TRUE(text.contains("; Expires="));
    EXPECT_TRUE(text.contains("; Secure"));
    EXPECT_TRUE(text.contains("; HttpOnly"));
    EXPECT_TRUE(text.contains("; SameSite=Lax"));

    http_cookie anonymous;
    anonymous.name = http_cookie_name{""};
    EXPECT_EQ(anonymous.to_string(), "");

    http_cookie nonpositive;
    nonpositive.name = http_cookie_name{"x"};
    nonpositive.value = "1";
    nonpositive.set_expires_from_now(seconds{0});
    EXPECT_EQ(nonpositive.max_age, seconds{0});
    EXPECT_TRUE(nonpositive.is_expired());
    EXPECT_FALSE(nonpositive.is_valid());
    nonpositive.set_expires_from_now(seconds{-5});
    EXPECT_TRUE(nonpositive.is_expired());

    http_cookie future;
    future.name = http_cookie_name{"y"};
    future.value = "2";
    future.set_expires_from_now(seconds{60});
    EXPECT_EQ(future.max_age, seconds{60});
    EXPECT_FALSE(future.is_expired());
    EXPECT_TRUE(future.is_valid());
    EXPECT_GT(future.expires, datetime::epoch());
}

TEST_F(HttpSessionTest, ToStringCloneSnapshotAndTiming) {
    http_session s;
    s.id = "abc";
    s.set("k", "v");
    const string before = s.to_string();
    EXPECT_TRUE(before.contains("Session ID: [abc]"));
    EXPECT_TRUE(before.contains("Data:"));
    EXPECT_TRUE(before.contains("  k = v"));
    EXPECT_TRUE(before.contains("Is New: false"));
    EXPECT_TRUE(before.contains("Valid: true"));

    s.max_age = seconds{120};
    s.last_access = datetime::now() - 5;
    const auto snapshot = s.data_snapshot();
    EXPECT_EQ(snapshot.size(), 1U);
    auto copy = s.clone();
    EXPECT_EQ(copy.session_id(), "abc");
    EXPECT_EQ(copy.get("k"), "v");
    EXPECT_EQ(copy.max_age, seconds{120});
    copy.set("k", "copy");
    EXPECT_EQ(s.get("k"), "v");
    EXPECT_EQ(copy.get("k"), "copy");
    copy.invalidate();
    EXPECT_FALSE(copy.is_valid());
    EXPECT_TRUE(s.is_valid());
    EXPECT_GE(s.age().count(), 0);
    EXPECT_GE(s.idle_time().count(), 5);

    s.invalidate();
    const string invalid_text = s.to_string();
    EXPECT_TRUE(invalid_text.contains("Valid: false"));
    EXPECT_FALSE(invalid_text.contains("  k = v"));
}

TEST_F(HttpSessionTest, ExpirationEdgeCasesAndStateSetters) {
    http_session s;
    s.id = "test";
    s.max_age = seconds{0};
    s.last_access = datetime::now() - 100;
    EXPECT_FALSE(s.expired());
    EXPECT_TRUE(s.is_valid());

    s.set_max_age(seconds{30});
    s.set_last_access(datetime::now() - 100);
    EXPECT_TRUE(s.expired(seconds{10}));
    EXPECT_TRUE(s.expired());
    s.set_last_access(datetime::now());
    EXPECT_FALSE(s.expired(seconds{10}));

    s.id.clear();
    EXPECT_FALSE(s.is_valid());
    s.id = "restored";
    s.is_new = true;
    EXPECT_TRUE(s.is_new_session());
    s.touch();
    EXPECT_FALSE(s.is_new_session());
    EXPECT_TRUE(s.is_valid());

    s.set("a", "1");
    s.set("b", "2");
    EXPECT_EQ(s.data_snapshot().size(), 2U);
    s.regenerate_id();
    EXPECT_NE(s.session_id(), "restored");
    EXPECT_EQ(s.get("a"), "1");
}

TEST_F(HttpSessionTest, SessionHandleSharedPtrAndLazyResolvers) {
    auto owned = make_shared<http_session>();
    owned->id = "shared";
    owned->is_new = false;
    http_session_handle handle;
    handle = owned;
    EXPECT_TRUE(handle.created());
    EXPECT_EQ(handle.materialized(), owned.get());
    EXPECT_EQ(handle.get(), owned.get());
    EXPECT_TRUE(handle != nullptr);
    EXPECT_EQ(handle->id, "shared");
    EXPECT_EQ((*handle).id, "shared");
    handle.reset();
    EXPECT_FALSE(handle);
    EXPECT_TRUE(handle == nullptr);
    EXPECT_FALSE(handle.created());

    auto fresh = make_shared<http_session>();
    fresh->id = "fresh";
    int shared_calls = 0;
    handle.set_shared_resolver([&] {
        ++shared_calls;
        return fresh;
    });
    EXPECT_EQ(handle.materialized(), nullptr);
    EXPECT_EQ(handle.get(), fresh.get());
    EXPECT_EQ(shared_calls, 1);
    EXPECT_TRUE(handle.created());
    EXPECT_EQ(handle.get(), fresh.get());
    EXPECT_EQ(shared_calls, 1);
    handle.reset();

    int resolver_calls = 0;
    handle.set_resolver([&] {
        ++resolver_calls;
        return fresh.get();
    });
    EXPECT_EQ(handle.get(), fresh.get());
    EXPECT_EQ(resolver_calls, 1);
    EXPECT_TRUE(handle.created());
    EXPECT_EQ(handle.get(), fresh.get());
    EXPECT_EQ(resolver_calls, 1);
    handle.reset();

    handle.set_shared_resolver([&] { return shared_ptr<http_session>(); });
    EXPECT_EQ(handle.get(), nullptr);
    EXPECT_FALSE(handle.created());

    http_session_handle null_handle;
    EXPECT_EQ(null_handle.get(), nullptr);
    EXPECT_FALSE(null_handle.created());
    EXPECT_EQ(null_handle.materialized(), nullptr);
}

TEST_F(HttpSessionTest, GetReturnsStableCopyUnderMutation) {
    http_session session;
    session.id = "copy";
    session.set("key", "original");
    const string copy = session.get("key");
    session.set("key", "changed");
    EXPECT_EQ(copy, "original");
    session.clear();
    EXPECT_EQ(copy, "original");
    EXPECT_TRUE(session.get("key").empty());
}

TEST_F(HttpSessionTest, SlotProxyAssignsAndCopiesWithoutInternalReference) {
    http_session session;
    session.id = "slot";
    session["user"] = "john";
    EXPECT_EQ(session["user"], "john");
    const string value = session["user"];
    session["user"] = string("jane");
    EXPECT_EQ(value, "john");
    EXPECT_EQ(session.get("user"), "jane");
    EXPECT_TRUE(session["user"] != "john");
    session.clear();
    EXPECT_EQ(value, "john");
}

TEST_F(HttpSessionTest, GenerateIdIs128BitHexAndUnique) {
    const string first = http_session::generate_id();
    const string second = http_session::generate_id();
    EXPECT_EQ(first.size(), 32u);
    for (const char c: first) {
        EXPECT_TRUE((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
    EXPECT_NE(first, second);
}

TEST_F(HttpCookieTest, SameSiteNoneAndCookiePrefixesEnforceSecurityAttributes) {
    http_cookie cookie;
    cookie.name = http_cookie_name{"sid"};
    cookie.value = "v";
    cookie.same_site = "None";
    cookie.secure = false;
    const string none_serialized = cookie.to_string();
    EXPECT_TRUE(none_serialized.contains("SameSite=None"));
    EXPECT_TRUE(none_serialized.contains("; Secure"));

    http_cookie lax_none;
    lax_none.name = http_cookie_name{"sid"};
    lax_none.value = "v";
    lax_none.same_site = "none";
    EXPECT_TRUE(lax_none.to_string().contains("; Secure"));

    http_cookie host_without_secure;
    host_without_secure.name = http_cookie_name{"__Host-id"};
    host_without_secure.value = "v";
    host_without_secure.path = "/";
    EXPECT_TRUE(host_without_secure.to_string().empty());

    http_cookie host_bad_path;
    host_bad_path.name = http_cookie_name{"__Host-id"};
    host_bad_path.value = "v";
    host_bad_path.secure = true;
    host_bad_path.path = "/sub";
    EXPECT_TRUE(host_bad_path.to_string().empty());

    http_cookie host_with_domain;
    host_with_domain.name = http_cookie_name{"__Host-id"};
    host_with_domain.value = "v";
    host_with_domain.secure = true;
    host_with_domain.path = "/";
    host_with_domain.domain = "example.com";
    EXPECT_TRUE(host_with_domain.to_string().empty());

    http_cookie valid_host;
    valid_host.name = http_cookie_name{"__Host-id"};
    valid_host.value = "v";
    valid_host.secure = true;
    valid_host.path = "/";
    const string host_serialized = valid_host.to_string();
    EXPECT_TRUE(host_serialized.starts_with("__Host-id=v;"));
    EXPECT_TRUE(host_serialized.contains("; Secure"));
    EXPECT_TRUE(host_serialized.contains("; Path=/"));

    http_cookie secure_prefix_insecure;
    secure_prefix_insecure.name = http_cookie_name{"__Secure-id"};
    secure_prefix_insecure.value = "v";
    EXPECT_TRUE(secure_prefix_insecure.to_string().empty());
    secure_prefix_insecure.secure = true;
    EXPECT_TRUE(secure_prefix_insecure.to_string().contains("; Secure"));
}

TEST_F(HttpSessionTest, AbsoluteMaxLifetimeExpiresEvenWhenRecentlyTouched) {
    http_session session;
    session.max_age = seconds{3600};
    session.max_lifetime = seconds{10};
    session.create_time = datetime::now() - 20;
    session.last_access = datetime::now();
    EXPECT_TRUE(session.expired());
    EXPECT_TRUE(session.expired(seconds{3600}));
    session.touch();
    EXPECT_TRUE(session.expired(seconds{3600}));
    const http_session copy = session.clone();
    EXPECT_EQ(copy.max_lifetime, seconds{10});
    session.max_lifetime = seconds{0};
    EXPECT_FALSE(session.expired(seconds{3600}));
}
