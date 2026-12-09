#include <NeForce/network/http/session_store.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

class MemorySessionStoreTest : public ::testing::Test {
protected:
    memory_session_store store;

    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(MemorySessionStoreTest, SaveAndLoad) {
    http_session s;
    s.id = "session-001";
    s.set("key", "value");
    store.save(s);

    auto loaded = store.load("session-001");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded.value().id, "session-001");
    EXPECT_EQ(loaded.value().get("key"), "value");
}

TEST_F(MemorySessionStoreTest, LoadNonexistentReturnsNone) {
    auto loaded = store.load("nonexistent");
    EXPECT_FALSE(loaded.has_value());
}

TEST_F(MemorySessionStoreTest, ExistsReturnsCorrectly) {
    EXPECT_FALSE(store.exists("test"));
    http_session s;
    s.id = "test";
    store.save(s);
    EXPECT_TRUE(store.exists("test"));
}

TEST_F(MemorySessionStoreTest, RemoveDeletesSession) {
    http_session s;
    s.id = "to-remove";
    store.save(s);
    EXPECT_TRUE(store.exists("to-remove"));
    store.remove("to-remove");
    EXPECT_FALSE(store.exists("to-remove"));
}

TEST_F(MemorySessionStoreTest, CountReflectsStoreSize) {
    EXPECT_EQ(store.count(), 0u);
    http_session s1;
    s1.id = "a";
    store.save(s1);
    EXPECT_EQ(store.count(), 1u);
    http_session s2;
    s2.id = "b";
    store.save(s2);
    EXPECT_EQ(store.count(), 2u);
    store.remove("a");
    EXPECT_EQ(store.count(), 1u);
}

TEST_F(MemorySessionStoreTest, CleanupRemovesExpiredSessions) {
    http_session s1;
    s1.id = "active";
    s1.max_age = seconds{3600};
    store.save(s1);

    http_session s2;
    s2.id = "expired";
    s2.max_age = seconds{1};
    s2.last_access = datetime::now() - 10;
    store.save(s2);

    EXPECT_EQ(store.count(), 2u);
    store.cleanup();
    EXPECT_EQ(store.count(), 1u);
    EXPECT_TRUE(store.exists("active"));
    EXPECT_FALSE(store.exists("expired"));
}

TEST_F(MemorySessionStoreTest, OverwriteSessionOnSave) {
    http_session s;
    s.id = "overwrite";
    s.set("v", "1");
    store.save(s);

    s.set("v", "2");
    store.save(s);

    auto loaded = store.load("overwrite");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded.value().get("v"), "2");
}
