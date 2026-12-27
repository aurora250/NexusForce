#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/session_store.hpp>
#include <NeForce/network/http/session_store_redis.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    class scripted_transport final : public redis_transport {
    public:
        explicit scripted_transport(redis_endpoint endpoint) :
        endpoint_(move(endpoint)) {}

        NEFORCE_NODISCARD const redis_endpoint& endpoint() const noexcept override { return endpoint_; }
        bool connect(string& error) override {
            if (connect_failures_remaining > 0) {
                --connect_failures_remaining;
                error = "simulated connect failure";
                return false;
            }
            connected_ = true;
            return true;
        }
        void disconnect() noexcept override { connected_ = false; }
        NEFORCE_NODISCARD bool connected() const noexcept override { return connected_; }
        redis_reply execute(const vector<string>& args) override {
            commands.push_back(args);
            if (failures_remaining > 0) {
                --failures_remaining;
                return redis_reply::make_transport_failure("simulated failure");
            }
            return handler ? handler(args) : redis_reply{};
        }

        function<redis_reply(const vector<string>&)> handler;
        vector<vector<string>> commands;
        int failures_remaining = 0;
        int connect_failures_remaining = 0;

    private:
        redis_endpoint endpoint_;
        bool connected_ = false;
    };

    struct fake_registry {
        flat_unordered_map<string, shared_ptr<scripted_transport>> nodes;

        shared_ptr<scripted_transport> get(const redis_endpoint& endpoint) {
            const string key = endpoint.host + ":" + to_string(endpoint.port.value());
            auto it = nodes.find(key);
            if (it == nodes.end()) {
                auto transport = make_shared<scripted_transport>(endpoint);
                nodes[key] = transport;
                return transport;
            }
            return it->second;
        }
    };

    redis_transport_factory make_factory(const shared_ptr<fake_registry>& registry) {
        return [registry](const redis_endpoint& endpoint) -> shared_ptr<redis_transport> {
            return registry->get(endpoint);
        };
    }

    redis_endpoint endpoint(const string& host, const ports port) { return redis_endpoint(host, port); }

    string serialized_session(const string& id, const bool expired = false) {
        http_session session;
        session.id = id;
        session.set("name", "alice");
        session.max_age = expired ? seconds{1} : seconds{3600};
        session.last_access = expired ? datetime::now() - 10 : datetime::now();
        session.create_time = datetime::now() - 20;
        return redis_session_store::serialize_session(session);
    }

    struct session_event_log {
        mutable mutex mutex_;
        vector<session_event> events;

        void push(const session_event& event) {
            lock<mutex> lk(mutex_);
            events.push_back(event);
        }

        NEFORCE_NODISCARD size_t size() const {
            lock<mutex> lk(mutex_);
            return events.size();
        }

        vector<session_event> snapshot() const {
            lock<mutex> lk(mutex_);
            return events;
        }

        void clear() {
            lock<mutex> lk(mutex_);
            events.clear();
        }
    };

    session_event_handler recording_handler(session_event_log& log) {
        return [&log](const session_event& event) { log.push(event); };
    }

    string serialized_invalidated_session(const string& id) {
        http_session session;
        session.id = id;
        session.set("name", "alice");
        session.max_age = seconds{3600};
        session.invalidated = true;
        return redis_session_store::serialize_session(session);
    }

    struct redis_memory_backend {
        flat_unordered_map<string, string> values;
        vector<string> deleted;

        redis_reply handle(const vector<string>& args) {
            if (args.empty()) {
                return {};
            }
            if (args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            if (args[0] == "SETEX" && args.size() >= 4) {
                values[args[1]] = args[3];
                return redis_reply::make_status("OK");
            }
            if (args[0] == "GET" && args.size() >= 2) {
                const auto it = values.find(args[1]);
                return it == values.end() ? redis_reply{} : redis_reply::make_string(it->second);
            }
            if (args[0] == "DEL" && args.size() >= 2) {
                const bool erased = values.erase(args[1]) > 0;
                deleted.push_back(args[1]);
                return redis_reply::make_integer(erased ? 1 : 0);
            }
            if (args[0] == "EXPIRE") {
                return redis_reply::make_integer(1);
            }
            if (args[0] == "EXISTS" && args.size() >= 2) {
                return redis_reply::make_integer(values.find(args[1]) == values.end() ? 0 : 1);
            }
            return redis_reply::make_status("OK");
        }
    };

    class unreachable_transport final : public redis_transport {
    public:
        explicit unreachable_transport(redis_endpoint target) :
        endpoint_(move(target)) {}

        NEFORCE_NODISCARD const redis_endpoint& endpoint() const noexcept override { return endpoint_; }
        bool connect(string& error) override {
            ++connect_attempts;
            error = "connection refused";
            return false;
        }
        void disconnect() noexcept override { ++disconnect_calls; }
        NEFORCE_NODISCARD bool connected() const noexcept override { return false; }
        redis_reply execute(const vector<string>&) override {
            ++execute_calls;
            return redis_reply::make_status("OK");
        }

        int connect_attempts = 0;
        int disconnect_calls = 0;
        int execute_calls = 0;

    private:
        redis_endpoint endpoint_;
    };
} // namespace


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

TEST(RedisClusterSlotTest, MatchesCrc16AndHashTag) {
    EXPECT_EQ(redis_cluster_slot("123456789"), 12739u);
    EXPECT_EQ(redis_cluster_slot("{user1000}.following"), redis_cluster_slot("{user1000}.followers"));
    EXPECT_NE(redis_cluster_slot("a"), redis_cluster_slot("b"));
    EXPECT_LE(redis_cluster_slot("any-key"), 16383u);
}

TEST(RedisRedirectTest, ParsesMovedAndAsk) {
    const auto moved = redis_parse_redirect("MOVED 3999 127.0.0.1:6381");
    ASSERT_TRUE(moved.has_value());
    EXPECT_FALSE(moved->ask);
    EXPECT_EQ(moved->slot, 3999u);
    EXPECT_EQ(moved->endpoint.host, "127.0.0.1");
    EXPECT_EQ(moved->endpoint.port, 6381u);

    const auto ask = redis_parse_redirect("ASK 12 redis.example.com:7000");
    ASSERT_TRUE(ask.has_value());
    EXPECT_TRUE(ask->ask);
    EXPECT_EQ(ask->slot, 12u);
    EXPECT_EQ(ask->endpoint.host, "redis.example.com");
    EXPECT_EQ(ask->endpoint.port, 7000u);

    EXPECT_FALSE(redis_parse_redirect("ERR unknown command").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 99999 host:1").has_value());
}

TEST(RedisSessionSerializationTest, RoundTripsArbitraryCharacters) {
    http_session session;
    session.id = "id-1";
    session.max_age = seconds{1234};
    session.invalidated = false;
    session.is_new = true;
    session.create_time = datetime::now() - 20;
    session.last_access = datetime::now() - 5;
    const string binary("a\0b\nc&d|e\"f", 11);
    session.data["binary"] = binary;
    session.data["unicode"] = "\xE4\xB8\xAD\xE6\x96\x87";
    session.data["empty"] = "";

    const string payload = redis_session_store::serialize_session(session);
    const auto restored = redis_session_store::deserialize_session("id-1", payload.view());
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->id, "id-1");
    EXPECT_EQ(restored->max_age.count(), 1234);
    EXPECT_EQ(restored->get("binary"), binary.view());
    EXPECT_EQ(restored->get("unicode"), "\xE4\xB8\xAD\xE6\x96\x87");
    EXPECT_TRUE(restored->get("empty").empty());
    EXPECT_TRUE(restored->is_new);

    EXPECT_FALSE(redis_session_store::deserialize_session("id-1", "not-a-payload").has_value());
}

TEST(RedisSessionStoreTest, FollowsMovedAndCachesSlot) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    const redis_endpoint target = endpoint("127.0.0.1", ports{7001});
    const uint16_t slot = redis_cluster_slot("session:moved");

    auto seed_transport = registry->get(seed);
    seed_transport->handler = [slot](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        return redis_reply::make_error("MOVED " + to_string(slot) + " 127.0.0.1:7001");
    };
    auto target_transport = registry->get(target);
    target_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "GET") {
            return redis_reply::make_string(serialized_session("moved"));
        }
        return redis_reply::make_status("OK");
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    const auto session = store.load("moved");
    ASSERT_TRUE(session.has_value());
    EXPECT_EQ(session->get("name"), "alice");

    const size_t seed_commands = seed_transport->commands.size();
    const auto again = store.load("moved");
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(seed_transport->commands.size(), seed_commands);
}

TEST(RedisSessionStoreTest, SendsAskingBeforeAskRetry) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    const redis_endpoint target = endpoint("127.0.0.1", ports{7001});
    const uint16_t slot = redis_cluster_slot("session:ask");

    auto seed_transport = registry->get(seed);
    seed_transport->handler = [slot](const vector<string>&) -> redis_reply {
        return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7001");
    };
    auto target_transport = registry->get(target);
    target_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() == 1 && args[0] == "ASKING") {
            return redis_reply::make_status("OK");
        }
        return redis_reply::make_string(serialized_session("ask"));
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    const auto session = store.load("ask");
    ASSERT_TRUE(session.has_value());
    ASSERT_GE(target_transport->commands.size(), 2u);
    EXPECT_EQ(target_transport->commands[0][0], "ASKING");
    EXPECT_EQ(target_transport->commands[1][0], "GET");
}

TEST(RedisSessionStoreTest, SentinelResolvesAndReconnectsMaster) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint sentinel = endpoint("127.0.0.1", ports{26379});
    const redis_endpoint master = endpoint("127.0.0.1", ports{7002});
    auto sentinel_transport = registry->get(sentinel);
    sentinel_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "SENTINEL") {
            return redis_reply::make_array({redis_reply::make_string("127.0.0.1"), redis_reply::make_string("7002")});
        }
        return redis_reply::make_error("ERR unsupported");
    };
    auto master_transport = registry->get(master);
    master_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "GET") {
            return redis_reply::make_string(serialized_session("sentinel"));
        }
        return redis_reply::make_status("OK");
    };

    redis_session_options options;
    options.mode = redis_topology_mode::sentinel;
    options.sentinel_master = "mymaster";
    redis_session_store store({sentinel}, options, make_factory(registry));

    ASSERT_TRUE(store.load("sentinel").has_value());
    master_transport->failures_remaining = 1;
    ASSERT_TRUE(store.load("sentinel").has_value());
    EXPECT_GE(sentinel_transport->commands.size(), 2u);
}

TEST(RedisSessionStoreTest, CountAndCleanupUseScan) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    vector<string> deleted;
    string scanned_match;
    transport->handler = [&deleted, &scanned_match](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (!args.empty() && args[0] == "SCAN") {
            for (size_t i = 0; i + 1 < args.size(); ++i) {
                if (args[i] == "MATCH") {
                    scanned_match = args[i + 1];
                }
            }
            return redis_reply::make_array({redis_reply::make_string("0"),
                                            redis_reply::make_array({redis_reply::make_string("session:active"),
                                                                     redis_reply::make_string("session:expired")})});
        }
        if (args.size() >= 2 && args[0] == "GET") {
            if (args[1] == "session:active") {
                return redis_reply::make_string(serialized_session("active"));
            }
            if (args[1] == "session:expired") {
                return redis_reply::make_string(serialized_session("expired", true));
            }
            return {};
        }
        if (args.size() >= 2 && args[0] == "DEL") {
            deleted.push_back(args[1]);
            return redis_reply::make_integer(1);
        }
        return redis_reply::make_status("OK");
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    EXPECT_EQ(store.count(), 2u);
    EXPECT_EQ(scanned_match, "session:*");
    store.cleanup();
    ASSERT_EQ(deleted.size(), 1u);
    EXPECT_EQ(deleted[0], "session:expired");
}

#ifdef NEFORCE_SUPPORT_HIREDIS
TEST(RedisSessionStoreTest, LegacyConnectionConstructorDegradesGracefully) {
    redis_connect connection;
    redis_session_store store(connection);
    EXPECT_THROW(store.load("missing"), session_store_exception);
    EXPECT_FALSE(store.exists("missing"));
    EXPECT_EQ(store.count(), 0u);
    store.remove("missing");
}
#endif

TEST(SessionEventTest, MemoryStoreEmitsLifecycleEvents) {
    memory_session_store store;
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    http_session session;
    session.id = "event-1";
    session.set("k", "v");
    store.save(session);
    store.save(session);
    const auto loaded = store.load("event-1");
    ASSERT_TRUE(loaded.has_value());
    store.remove("event-1");

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 4u);
    EXPECT_EQ(events[0].type, session_event_type::created);
    EXPECT_EQ(events[1].type, session_event_type::saved);
    EXPECT_EQ(events[2].type, session_event_type::loaded);
    EXPECT_EQ(events[3].type, session_event_type::removed);
    for (const auto& event: events) {
        EXPECT_EQ(event.session_id, "event-1");
        EXPECT_TRUE(event.timestamp.is_valid());
    }
}

TEST(SessionEventTest, MemoryStoreEmitsExpiredOnCleanup) {
    memory_session_store store;
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    http_session expired;
    expired.id = "expired";
    expired.max_age = seconds{1};
    expired.last_access = datetime::now() - 10;
    store.save(expired);

    http_session active;
    active.id = "active";
    active.max_age = seconds{3600};
    store.save(active);

    log.clear();
    store.cleanup();

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].type, session_event_type::expired);
    EXPECT_EQ(events[0].session_id, "expired");
    EXPECT_EQ(events[0].reason, "expired");
    EXPECT_TRUE(store.exists("active"));
    EXPECT_FALSE(store.exists("expired"));
}

TEST(SessionEventTest, MemoryStoreEmitsInvalidatedOnCleanup) {
    memory_session_store store;
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    http_session invalidated;
    invalidated.id = "invalidated";
    invalidated.invalidated = true;
    store.save(invalidated);

    log.clear();
    store.cleanup();

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].type, session_event_type::invalidated);
    EXPECT_EQ(events[0].session_id, "invalidated");
    EXPECT_EQ(events[0].reason, "invalidated");
}

TEST(SessionEventTest, ThrowingHandlerDoesNotBreakStore) {
    memory_session_store store;
    store.set_event_handler([](const session_event&) { throw value_exception("handler failure"); });

    http_session session;
    session.id = "throwing";
    session.set("k", "1");
    EXPECT_NO_THROW(store.save(session));
    EXPECT_TRUE(store.exists("throwing"));
    EXPECT_NO_THROW(static_cast<void>(store.load("throwing")));
    EXPECT_NO_THROW(store.cleanup());
    EXPECT_NO_THROW(store.remove("throwing"));
    EXPECT_FALSE(store.exists("throwing"));

    store.set_event_handler([](const session_event&) { throw 7; });
    http_session other;
    other.id = "throwing-int";
    EXPECT_NO_THROW(store.save(other));
    EXPECT_TRUE(store.exists("throwing-int"));

    session_event_log log;
    store.set_event_handler(recording_handler(log));
    EXPECT_NO_THROW(store.load("throwing-int"));
    EXPECT_EQ(log.size(), 1u);
}

TEST(SessionEventTest, StoreWorksWithoutHandler) {
    memory_session_store store;
    EXPECT_FALSE(static_cast<bool>(store.event_handler()));

    http_session session;
    session.id = "no-handler";
    session.set("k", "v");
    store.save(session);
    EXPECT_TRUE(store.exists("no-handler"));
    store.cleanup();
    EXPECT_TRUE(store.load("no-handler").has_value());
    store.remove("no-handler");
    EXPECT_EQ(store.count(), 0u);
}

TEST(SessionEventTest, ManagerEmitsCreatedLoadedRemoved) {
    http_server::session_manager manager;
    manager.set_cleanup_interval(seconds{3600});
    session_event_log log;
    manager.set_event_handler(recording_handler(log));

    const auto created = manager.acquire_session("", true);
    ASSERT_TRUE(created != nullptr);
    const string id = created->session_id();
    ASSERT_FALSE(id.empty());

    const auto loaded = manager.acquire_session(id, true);
    ASSERT_TRUE(loaded != nullptr);
    EXPECT_EQ(loaded->session_id(), id);

    manager.remove_session(id);

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events[0].type, session_event_type::created);
    EXPECT_EQ(events[0].session_id, id);
    EXPECT_EQ(events[1].type, session_event_type::loaded);
    EXPECT_EQ(events[1].session_id, id);
    EXPECT_EQ(events[2].type, session_event_type::removed);
    EXPECT_EQ(events[2].session_id, id);
    for (const auto& event: events) {
        EXPECT_TRUE(event.timestamp.is_valid());
    }
}

TEST(SessionEventTest, ManagerEmitsExpiredAndInvalidatedOnCleanup) {
    http_server::session_manager manager;
    manager.set_cleanup_interval(seconds{3600});
    this_thread::sleep_for_ms(50);
    session_event_log log;
    manager.set_event_handler(recording_handler(log));

    const auto expired = manager.acquire_session("", true);
    ASSERT_TRUE(expired != nullptr);
    expired->max_age = seconds{1};
    expired->last_access = datetime::now() - 10;

    const auto invalidated = manager.acquire_session("", true);
    ASSERT_TRUE(invalidated != nullptr);
    invalidated->invalidated = true;

    const string expired_id = expired->session_id();
    const string invalidated_id = invalidated->session_id();
    manager.cleanup_expired_sessions_now();

    auto cleaned = [&log, &expired_id, &invalidated_id]() {
        bool expired_seen = false;
        bool invalidated_seen = false;
        for (const auto& event: log.snapshot()) {
            expired_seen = expired_seen || (event.type == session_event_type::expired &&
                                            event.session_id == expired_id && event.reason == "expired");
            invalidated_seen =
                    invalidated_seen || (event.type == session_event_type::invalidated &&
                                         event.session_id == invalidated_id && event.reason == "invalidated");
        }
        return expired_seen && invalidated_seen;
    };
    for (int attempt = 0; attempt < 1000 && !cleaned(); ++attempt) {
        this_thread::sleep_for_ms(1);
    }

    const auto events = log.snapshot();
    size_t expired_count = 0;
    size_t invalidated_count = 0;
    for (const auto& event: events) {
        if (event.type == session_event_type::expired) {
            ++expired_count;
            EXPECT_EQ(event.session_id, expired_id);
            EXPECT_EQ(event.reason, "expired");
        } else if (event.type == session_event_type::invalidated) {
            ++invalidated_count;
            EXPECT_EQ(event.session_id, invalidated_id);
            EXPECT_EQ(event.reason, "invalidated");
        }
    }
    EXPECT_EQ(expired_count, 1u);
    EXPECT_EQ(invalidated_count, 1u);
    EXPECT_EQ(manager.session_count(), 0u);
}

TEST(SessionEventTest, ManagerHandlerExceptionDoesNotBreakOperations) {
    http_server::session_manager manager;
    manager.set_cleanup_interval(seconds{3600});
    manager.set_event_handler([](const session_event&) { throw value_exception("manager handler failure"); });

    const auto created = manager.acquire_session("", true);
    ASSERT_TRUE(created != nullptr);
    const string id = created->session_id();
    EXPECT_NO_THROW(static_cast<void>(manager.acquire_session(id, true)));
    EXPECT_NO_THROW(manager.remove_session(id));
    EXPECT_NO_THROW(manager.cleanup_expired_sessions_now());
    EXPECT_EQ(manager.session_count(), 0u);
}

TEST(SessionEventTest, RedisStoreEmitsSaveLoadRemoveEvents) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    redis_memory_backend backend;
    transport->handler = [&backend](const vector<string>& args) -> redis_reply { return backend.handle(args); };

    redis_session_store store({seed}, {}, make_factory(registry));
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    http_session session;
    session.id = "redis-event";
    session.set("k", "v");
    session.max_age = seconds{60};
    store.save(session);
    const auto loaded = store.load("redis-event");
    ASSERT_TRUE(loaded.has_value());
    store.remove("redis-event");

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events[0].type, session_event_type::saved);
    EXPECT_EQ(events[0].session_id, "redis-event");
    EXPECT_EQ(events[1].type, session_event_type::loaded);
    EXPECT_EQ(events[1].session_id, "redis-event");
    EXPECT_EQ(events[2].type, session_event_type::removed);
    EXPECT_EQ(events[2].session_id, "redis-event");
}

TEST(SessionEventTest, RedisStoreEmitsExpiredAndInvalidatedOnCleanup) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    vector<string> deleted;
    transport->handler = [&deleted](const vector<string>& args) -> redis_reply {
        if (args.empty()) {
            return {};
        }
        if (args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (args[0] == "SCAN") {
            return redis_reply::make_array(
                    {redis_reply::make_string("0"),
                     redis_reply::make_array({redis_reply::make_string("session:expired-key"),
                                              redis_reply::make_string("session:invalid-key")})});
        }
        if (args[0] == "GET" && args.size() >= 2) {
            if (args[1] == "session:expired-key") {
                return redis_reply::make_string(serialized_session("expired-key", true));
            }
            if (args[1] == "session:invalid-key") {
                return redis_reply::make_string(serialized_invalidated_session("invalid-key"));
            }
            return {};
        }
        if (args[0] == "DEL" && args.size() >= 2) {
            deleted.push_back(args[1]);
            return redis_reply::make_integer(1);
        }
        return redis_reply::make_status("OK");
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    session_event_log log;
    store.set_event_handler(recording_handler(log));
    store.cleanup();

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 2u);
    size_t expired_count = 0;
    size_t invalidated_count = 0;
    for (const auto& event: events) {
        if (event.type == session_event_type::expired) {
            ++expired_count;
            EXPECT_EQ(event.session_id, "expired-key");
            EXPECT_EQ(event.reason, "expired");
        } else if (event.type == session_event_type::invalidated) {
            ++invalidated_count;
            EXPECT_EQ(event.session_id, "invalid-key");
            EXPECT_EQ(event.reason, "invalidated");
        }
    }
    EXPECT_EQ(expired_count, 1u);
    EXPECT_EQ(invalidated_count, 1u);
    EXPECT_EQ(deleted.size(), 2u);
}

TEST(SessionEventTest, RedisStoreEmitsExpiredOnLoad) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.empty()) {
            return {};
        }
        if (args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (args[0] == "GET") {
            return redis_reply::make_string(serialized_session("stale", true));
        }
        if (args[0] == "DEL") {
            return redis_reply::make_integer(1);
        }
        return redis_reply::make_status("OK");
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    session_event_log log;
    store.set_event_handler(recording_handler(log));
    EXPECT_FALSE(store.load("stale").has_value());

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].type, session_event_type::expired);
    EXPECT_EQ(events[0].session_id, "stale");
    EXPECT_EQ(events[0].reason, "expired");
}

TEST(SessionEventTest, RedisStoreHandlerExceptionDoesNotBreakOperations) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    redis_memory_backend backend;
    transport->handler = [&backend](const vector<string>& args) -> redis_reply { return backend.handle(args); };

    redis_session_store store({seed}, {}, make_factory(registry));
    store.set_event_handler([](const session_event&) { throw value_exception("redis handler failure"); });

    http_session session;
    session.id = "redis-throwing";
    session.set("k", "v");
    EXPECT_NO_THROW(store.save(session));
    EXPECT_NO_THROW(store.remove("redis-throwing"));
}

TEST(SessionEventTest, HttpServerForwardsHandlerToPluggableStore) {
    reactor ctx;
    http_server server(ports{0}, ctx);

    server.set_session_event_handler([](const session_event&) {});

    auto store = make_unique<memory_session_store>();
    auto* store_ptr = store.get();
    server.set_session_store(move(store));
    EXPECT_TRUE(static_cast<bool>(store_ptr->event_handler()));

    auto late_store = make_unique<memory_session_store>();
    auto* late_ptr = late_store.get();
    http_server other(ports{0}, ctx);
    other.set_session_event_handler([](const session_event&) {});
    other.set_session_store(move(late_store));
    EXPECT_TRUE(static_cast<bool>(late_ptr->event_handler()));
}

TEST(RedisReplyExtra, FactoriesAccessorsAndEndpointDefaults) {
    redis_endpoint default_endpoint;
    EXPECT_TRUE(default_endpoint.host.empty());
    EXPECT_EQ(default_endpoint.port, uint16_t{6379});
    EXPECT_TRUE(default_endpoint.password.empty());

    redis_endpoint configured("redis.example.com", ports{7000}, "secret");
    EXPECT_EQ(configured.host, "redis.example.com");
    EXPECT_EQ(configured.port, uint16_t{7000});
    EXPECT_EQ(configured.password, "secret");

    const auto status = redis_reply::make_status("OK");
    EXPECT_EQ(status.type, redis_reply_type::status);
    EXPECT_EQ(status.text, "OK");
    EXPECT_FALSE(status.is_error());
    EXPECT_FALSE(status.is_transport_failure());

    const auto error = redis_reply::make_error("ERR nope");
    EXPECT_EQ(error.type, redis_reply_type::error);
    EXPECT_TRUE(error.is_error());

    const auto failure = redis_reply::make_transport_failure("down");
    EXPECT_EQ(failure.type, redis_reply_type::transport_error);
    EXPECT_TRUE(failure.is_transport_failure());

    const auto integer = redis_reply::make_integer(-9);
    EXPECT_EQ(integer.type, redis_reply_type::integer_value);
    EXPECT_EQ(integer.number, -9);

    const auto text = redis_reply::make_string("value");
    EXPECT_EQ(text.type, redis_reply_type::string_value);
    EXPECT_EQ(text.text, "value");

    const auto array = redis_reply::make_array({redis_reply::make_integer(1), redis_reply::make_string("two")});
    EXPECT_EQ(array.type, redis_reply_type::array);
    EXPECT_EQ(array.element_count(), 2u);
    EXPECT_EQ(array.element(0).number, 1);
    EXPECT_EQ(array.element(1).text, "two");
    EXPECT_EQ(array.element(2).type, redis_reply_type::nil);
    EXPECT_EQ(array.element(99).type, redis_reply_type::nil);
    redis_reply empty_reply;
    EXPECT_EQ(empty_reply.element_count(), 0u);
    EXPECT_EQ(empty_reply.element(0).type, redis_reply_type::nil);
}

TEST(RedisClusterSlotExtra, HashTagBoundaries) {
    EXPECT_EQ(redis_cluster_slot("foo{bar}baz"), redis_cluster_slot("bar"));
    EXPECT_EQ(redis_cluster_slot("a{b}c{d}"), redis_cluster_slot("b"));
    EXPECT_EQ(redis_cluster_slot("{first}{second}"), redis_cluster_slot("first"));
    EXPECT_EQ(redis_cluster_slot("{unclosed"), redis_cluster_slot("{unclosed"));
    EXPECT_EQ(redis_cluster_slot("{}"), redis_cluster_slot("{}"));
    EXPECT_EQ(redis_cluster_slot("plain"), redis_cluster_slot("plain"));
    EXPECT_NE(redis_cluster_slot("prefix{tag1}"), redis_cluster_slot("prefix{tag2}"));
    EXPECT_LE(redis_cluster_slot("{abc}"), 16383u);
}

TEST(RedisRedirectExtra, ParsesEdgeCasesAndEndpointForms) {
    EXPECT_FALSE(redis_parse_redirect("").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 1").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED abc host:6379").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 16384 host:6379").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 123456 host:6379").has_value());
    EXPECT_FALSE(redis_parse_redirect("ASK -1 host:6379").has_value());
    EXPECT_FALSE(redis_parse_redirect("ERR 10 host:6379").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 host:0").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 host:65536").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 host:123456").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 host:abc").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 host:").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 :6379").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 [::1]").has_value());
    EXPECT_FALSE(redis_parse_redirect("MOVED 10 host:6379 extra").has_value());

    const auto default_port = redis_parse_redirect("  MOVED 0 127.0.0.1  ");
    ASSERT_TRUE(default_port.has_value());
    EXPECT_EQ(default_port->slot, 0u);
    EXPECT_EQ(default_port->endpoint.host, "127.0.0.1");
    EXPECT_EQ(default_port->endpoint.port, uint16_t{6379});

    const auto ipv6 = redis_parse_redirect("ASK 16383 [::1]:6380");
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_TRUE(ipv6->ask);
    EXPECT_EQ(ipv6->slot, 16383u);
    EXPECT_EQ(ipv6->endpoint.host, "::1");
    EXPECT_EQ(ipv6->endpoint.port, uint16_t{6380});
}

TEST(RedisSessionSerializationExtra, RejectsTruncatedAndCorruptPayloads) {
    http_session session;
    session.id = "id-c";
    session.max_age = seconds{120};
    session.create_time = datetime::now() - 10;
    session.last_access = datetime::now();
    session.set("k", "value");
    const string payload = redis_session_store::serialize_session(session);
    ASSERT_GT(payload.size(), 8u);

    EXPECT_FALSE(redis_session_store::deserialize_session("id-c", "").has_value());
    for (size_t cut = 0; cut < payload.size(); ++cut) {
        EXPECT_FALSE(redis_session_store::deserialize_session("id-c", payload.view(0, cut)).has_value()) << cut;
    }

    string bad_magic = payload;
    bad_magic[0] = 'X';
    EXPECT_FALSE(redis_session_store::deserialize_session("id-c", bad_magic.view()).has_value());

    string bad_time = payload;
    bad_time[8] = '!';
    EXPECT_FALSE(redis_session_store::deserialize_session("id-c", bad_time.view()).has_value());
}

TEST(RedisSessionSerializationExtra, PreservesInvalidatedAndNewFlags) {
    http_session session;
    session.id = "flags";
    session.invalidated = true;
    session.is_new = false;
    session.max_age = seconds{0};
    session.create_time = datetime::now() - 30;
    session.last_access = datetime::now() - 5;
    const string payload = redis_session_store::serialize_session(session);
    const auto restored = redis_session_store::deserialize_session("flags-id", payload.view());
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->id, "flags-id");
    EXPECT_TRUE(restored->invalidated);
    EXPECT_FALSE(restored->is_new);
    EXPECT_EQ(restored->max_age.count(), 0);
    EXPECT_TRUE(restored->data_snapshot().empty());
}

TEST(RedisSessionStoreExtra, EmptySeedsAndNullFactoryDegrade) {
    {
        redis_session_store store(vector<redis_endpoint>{});
        session_event_log log;
        store.set_event_handler(recording_handler(log));
        http_session session;
        session.id = "empty";
        session.set("k", "v");
        EXPECT_THROW(store.save(session), session_store_exception);
        EXPECT_THROW(store.load("empty"), session_store_exception);
        store.remove("empty");
        EXPECT_FALSE(store.exists("empty"));
        EXPECT_EQ(store.count(), 0u);
        store.cleanup();
        ASSERT_EQ(log.size(), 1u);
        EXPECT_EQ(log.snapshot()[0].type, session_event_type::save_failed);
    }
    {
        redis_session_store store({endpoint("127.0.0.1", ports{7000})}, {},
                                  [](const redis_endpoint&) -> shared_ptr<redis_transport> { return {}; });
        session_event_log log;
        store.set_event_handler(recording_handler(log));
        http_session session;
        session.id = "null-factory";
        session.set("k", "v");
        EXPECT_THROW(store.save(session), session_store_exception);
        EXPECT_THROW(store.load("null-factory"), session_store_exception);
        store.remove("null-factory");
        EXPECT_FALSE(store.exists("null-factory"));
        EXPECT_EQ(store.count(), 0u);
        store.cleanup();
        ASSERT_EQ(log.size(), 1u);
        EXPECT_EQ(log.snapshot()[0].type, session_event_type::save_failed);
    }
}

TEST(RedisSessionStoreExtra, ConnectFailureSkipsExecuteAndEvents) {
    auto transport = make_shared<unreachable_transport>(endpoint("127.0.0.1", ports{7000}));
    redis_session_store store({endpoint("127.0.0.1", ports{7000})}, {},
                              [transport](const redis_endpoint&) -> shared_ptr<redis_transport> { return transport; });
    session_event_log log;
    store.set_event_handler(recording_handler(log));
    http_session session;
    session.id = "down";
    session.set("k", "v");
    EXPECT_THROW(store.save(session), session_store_exception);
    EXPECT_THROW(store.load("down"), session_store_exception);
    store.remove("down");
    EXPECT_FALSE(store.exists("down"));
    EXPECT_EQ(store.count(), 0u);
    store.cleanup();
    EXPECT_GT(transport->connect_attempts, 0);
    EXPECT_EQ(transport->execute_calls, 0);
    ASSERT_EQ(log.size(), 1u);
    EXPECT_EQ(log.snapshot()[0].type, session_event_type::save_failed);
}

TEST(RedisSessionStoreExtra, ClusterRefreshRetriesTransportFailureAndFallbackSeed) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto seed_transport = registry->get(seed);
    seed_transport->failures_remaining = 1;
    seed_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (args.size() >= 2 && args[0] == "GET") {
            return redis_reply::make_string(serialized_session("retry"));
        }
        return redis_reply::make_status("OK");
    };
    redis_session_store store({seed}, {}, make_factory(registry));
    const auto loaded = store.load("retry");
    ASSERT_TRUE(loaded.has_value());
    size_t cluster_calls = 0;
    for (const auto& command: seed_transport->commands) {
        if (!command.empty() && command[0] == "CLUSTER") {
            ++cluster_calls;
        }
    }
    EXPECT_EQ(cluster_calls, 2u);
}

TEST(RedisSessionStoreExtra, ClusterErrorsRedirectLimitsAndMissingTargets) {
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        auto seed_transport = registry->get(seed);
        seed_transport->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            return redis_reply::make_error("ERR broken");
        };
        redis_session_store store({seed}, {}, make_factory(registry));
        EXPECT_THROW(store.load("broken"), session_store_exception);
        EXPECT_EQ(store.count(), 0u);
    }
    {
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        auto seed_transport = make_shared<scripted_transport>(seed);
        const uint16_t slot = redis_cluster_slot("session:missing-target");
        seed_transport->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            return redis_reply::make_error("MOVED " + to_string(slot) + " 127.0.0.1:7001");
        };
        int target_factory_calls = 0;
        redis_transport_factory factory = [seed, seed_transport, &target_factory_calls](
                                                  const redis_endpoint& target) -> shared_ptr<redis_transport> {
            if (target.host == seed.host && target.port == seed.port) {
                return seed_transport;
            }
            ++target_factory_calls;
            return {};
        };
        redis_session_store store({seed}, {}, move(factory));
        EXPECT_THROW(store.load("missing-target"), session_store_exception);
        EXPECT_GT(target_factory_calls, 0);
    }
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        const uint16_t slot = redis_cluster_slot("session:limit");
        auto seed_transport = registry->get(seed);
        seed_transport->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            return redis_reply::make_error("MOVED " + to_string(slot) + " 127.0.0.1:7001");
        };
        redis_session_options options;
        options.max_redirects = 0;
        redis_session_store store({seed}, options, make_factory(registry));
        EXPECT_THROW(store.load("limit"), session_store_exception);
    }
}

TEST(RedisSessionStoreExtra, AskChainsAndRetryOutcomes) {
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        const redis_endpoint middle = endpoint("127.0.0.1", ports{7001});
        const redis_endpoint final_node = endpoint("127.0.0.1", ports{7002});
        const uint16_t slot = redis_cluster_slot("session:ask-chain");
        registry->get(seed)->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7001");
        };
        auto middle_transport = registry->get(middle);
        middle_transport->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() == 1 && args[0] == "ASKING") {
                return redis_reply::make_status("OK");
            }
            return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7002");
        };
        auto final_transport = registry->get(final_node);
        final_transport->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() == 1 && args[0] == "ASKING") {
                return redis_reply::make_status("OK");
            }
            return redis_reply::make_string(serialized_session("ask-chain"));
        };
        redis_session_store store({seed}, {}, make_factory(registry));
        const auto loaded = store.load("ask-chain");
        ASSERT_TRUE(loaded.has_value());
        ASSERT_GE(final_transport->commands.size(), 2u);
        EXPECT_EQ(final_transport->commands[0][0], "ASKING");
        EXPECT_EQ(final_transport->commands[1][0], "GET");
    }
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        const redis_endpoint middle = endpoint("127.0.0.1", ports{7001});
        const redis_endpoint final_node = endpoint("127.0.0.1", ports{7002});
        const uint16_t slot = redis_cluster_slot("session:ask-moved");
        registry->get(seed)->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7001");
        };
        auto middle_transport = registry->get(middle);
        middle_transport->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() == 1 && args[0] == "ASKING") {
                return redis_reply::make_status("OK");
            }
            return redis_reply::make_error("MOVED " + to_string(slot) + " 127.0.0.1:7002");
        };
        auto final_transport = registry->get(final_node);
        final_transport->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "GET") {
                return redis_reply::make_string(serialized_session("ask-moved"));
            }
            return redis_reply::make_status("OK");
        };
        redis_session_store store({seed}, {}, make_factory(registry));
        ASSERT_TRUE(store.load("ask-moved").has_value());
        ASSERT_EQ(final_transport->commands.size(), 2u);
        EXPECT_EQ(final_transport->commands[0][0], "GET");
        EXPECT_EQ(final_transport->commands[1][0], "EXPIRE");
    }
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        const redis_endpoint middle = endpoint("127.0.0.1", ports{7001});
        const uint16_t slot = redis_cluster_slot("session:ask-fail");
        registry->get(seed)->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7001");
        };
        registry->get(middle)->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() == 1 && args[0] == "ASKING") {
                return redis_reply::make_status("OK");
            }
            return redis_reply::make_transport_failure("down");
        };
        redis_session_store store({seed}, {}, make_factory(registry));
        EXPECT_THROW(store.load("ask-fail"), session_store_exception);
    }
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        const redis_endpoint middle = endpoint("127.0.0.1", ports{7001});
        const uint16_t slot = redis_cluster_slot("session:ask-bad");
        registry->get(seed)->handler = [slot](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7001");
        };
        registry->get(middle)->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() == 1 && args[0] == "ASKING") {
                return redis_reply::make_status("OK");
            }
            return redis_reply::make_error("ERR not a redirect");
        };
        redis_session_store store({seed}, {}, make_factory(registry));
        EXPECT_THROW(store.load("ask-bad"), session_store_exception);
    }
}

TEST(RedisSessionStoreExtra, SentinelMalformedMasterRepliesAndFailoverErrors) {
    const vector<redis_reply> bad_replies = {
            redis_reply::make_error("ERR sentinel"),
            redis_reply::make_array({redis_reply::make_string("127.0.0.1")}),
            redis_reply::make_array({redis_reply::make_integer(1), redis_reply::make_integer(7002)}),
            redis_reply::make_array({redis_reply::make_string("127.0.0.1"), redis_reply::make_status("not-a-port")}),
            redis_reply::make_array({redis_reply::make_string("127.0.0.1"), redis_reply::make_string("badport")}),
    };
    for (const auto& reply: bad_replies) {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint sentinel = endpoint("127.0.0.1", ports{26379});
        auto sentinel_transport = registry->get(sentinel);
        sentinel_transport->handler = [reply](const vector<string>&) -> redis_reply { return reply; };
        redis_session_options options;
        options.mode = redis_topology_mode::sentinel;
        options.sentinel_master = "mymaster";
        options.max_redirects = 0;
        redis_session_store store({sentinel}, options, make_factory(registry));
        EXPECT_THROW(store.load("sentinel-bad"), session_store_exception);
        EXPECT_EQ(store.count(), 0u);
    }
    const char* failover_errors[] = {"READONLY You cannot write", "MASTERDOWN Link down", "LOADING Redis is loading"};
    for (const char* failover: failover_errors) {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint sentinel = endpoint("127.0.0.1", ports{26379});
        const redis_endpoint master = endpoint("127.0.0.1", ports{7002});
        auto sentinel_transport = registry->get(sentinel);
        sentinel_transport->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "SENTINEL") {
                return redis_reply::make_array(
                        {redis_reply::make_string("127.0.0.1"), redis_reply::make_string("7002")});
            }
            return redis_reply::make_status("OK");
        };
        auto master_transport = registry->get(master);
        master_transport->handler = [failover](const vector<string>&) -> redis_reply {
            return redis_reply::make_error(failover);
        };
        redis_session_options options;
        options.mode = redis_topology_mode::sentinel;
        options.sentinel_master = "mymaster";
        options.max_redirects = 1;
        redis_session_store store({sentinel}, options, make_factory(registry));
        EXPECT_THROW(store.load("failover"), session_store_exception);
        size_t sentinel_queries = 0;
        for (const auto& command: sentinel_transport->commands) {
            if (!command.empty() && command[0] == "SENTINEL") {
                ++sentinel_queries;
            }
        }
        EXPECT_EQ(sentinel_queries, 2u);
    }
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint sentinel = endpoint("127.0.0.1", ports{26379});
        const redis_endpoint master = endpoint("127.0.0.1", ports{7002});
        registry->get(sentinel)->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "SENTINEL") {
                return redis_reply::make_array(
                        {redis_reply::make_string("127.0.0.1"), redis_reply::make_integer(7002)});
            }
            return redis_reply::make_status("OK");
        };
        registry->get(master)->failures_remaining = 1;
        redis_session_options options;
        options.mode = redis_topology_mode::sentinel;
        options.sentinel_master = "mymaster";
        options.max_redirects = 0;
        redis_session_store store({sentinel}, options, make_factory(registry));
        EXPECT_THROW(store.load("transport-fail"), session_store_exception);
    }
}

TEST(RedisSessionStoreExtra, LoadAndCleanupHandleMalformedPayloads) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.empty()) {
            return {};
        }
        if (args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (args[0] == "GET" && args.size() >= 2) {
            if (args[1] == "session:malformed-load") {
                return redis_reply::make_string("garbage");
            }
            if (args[1] == "session:invalid-load") {
                return redis_reply::make_string(serialized_invalidated_session("invalid-load"));
            }
            if (args[1] == "session:bad-cleanup") {
                return redis_reply::make_string("garbage");
            }
            if (args[1] == "session:skip-cleanup") {
                return redis_reply::make_integer(5);
            }
            if (args[1] == "misc:no-prefix") {
                return redis_reply::make_string("garbage");
            }
            return {};
        }
        if (args[0] == "SCAN") {
            return redis_reply::make_array({redis_reply::make_string("0"),
                                            redis_reply::make_array({redis_reply::make_string("session:bad-cleanup"),
                                                                     redis_reply::make_string("session:skip-cleanup"),
                                                                     redis_reply::make_string("misc:no-prefix")})});
        }
        if (args[0] == "DEL") {
            return redis_reply::make_integer(1);
        }
        return redis_reply::make_status("OK");
    };
    redis_session_store store({seed}, {}, make_factory(registry));
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    EXPECT_FALSE(store.load("malformed-load").has_value());
    EXPECT_FALSE(store.load("invalid-load").has_value());
    const auto load_events = log.snapshot();
    ASSERT_EQ(load_events.size(), 2u);
    EXPECT_EQ(load_events[0].type, session_event_type::invalidated);
    EXPECT_EQ(load_events[0].reason, "malformed payload");
    EXPECT_EQ(load_events[1].type, session_event_type::invalidated);
    EXPECT_EQ(load_events[1].reason, "invalidated");

    log.clear();
    store.cleanup();
    const auto cleanup_events = log.snapshot();
    ASSERT_EQ(cleanup_events.size(), 2u);
    bool saw_prefixed = false;
    bool saw_raw = false;
    for (const auto& event: cleanup_events) {
        EXPECT_EQ(event.type, session_event_type::invalidated);
        EXPECT_EQ(event.reason, "malformed payload");
        if (event.session_id == "bad-cleanup") {
            saw_prefixed = true;
        }
        if (event.session_id == "misc:no-prefix") {
            saw_raw = true;
        }
    }
    EXPECT_TRUE(saw_prefixed);
    EXPECT_TRUE(saw_raw);
}

TEST(RedisSessionStoreExtra, SaveRemoveSuppressionAndDefaultTtls) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    int mode = 0;
    vector<string> last_setex;
    vector<string> last_expire;
    transport->handler = [&mode, &last_setex, &last_expire](const vector<string>& args) -> redis_reply {
        if (args.empty()) {
            return {};
        }
        if (args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (args[0] == "SETEX") {
            last_setex = args;
            return mode == 0 ? redis_reply::make_error("ERR write") : redis_reply{};
        }
        if (args[0] == "DEL") {
            return mode == 0 ? redis_reply::make_error("ERR del") : redis_reply{};
        }
        if (args[0] == "GET") {
            http_session session;
            session.id = "ttl";
            session.max_age = seconds{0};
            session.create_time = datetime::now() - 5;
            session.last_access = datetime::now();
            return redis_reply::make_string(redis_session_store::serialize_session(session));
        }
        if (args[0] == "EXPIRE") {
            last_expire = args;
            return redis_reply::make_integer(1);
        }
        return redis_reply::make_status("OK");
    };
    redis_session_store store({seed}, {}, make_factory(registry));
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    http_session session;
    session.id = "ttl";
    session.max_age = seconds{0};
    EXPECT_THROW(store.save(session), session_store_exception);
    store.remove("ttl");
    auto failed = log.snapshot();
    ASSERT_EQ(failed.size(), 1u);
    EXPECT_EQ(failed[0].type, session_event_type::save_failed);
    EXPECT_EQ(failed[0].session_id, "ttl");
    ASSERT_GE(last_setex.size(), 3u);
    EXPECT_EQ(last_setex[2], "1800");

    log.clear();
    mode = 1;
    EXPECT_THROW(store.save(session), session_store_exception);
    store.remove("ttl");
    failed = log.snapshot();
    ASSERT_EQ(failed.size(), 1u);
    EXPECT_EQ(failed[0].type, session_event_type::save_failed);

    log.clear();
    const auto loaded = store.load("ttl");
    ASSERT_TRUE(loaded.has_value());
    ASSERT_GE(last_expire.size(), 3u);
    EXPECT_EQ(last_expire[2], "1800");
    auto loaded_events = log.snapshot();
    ASSERT_EQ(loaded_events.size(), 1u);
    EXPECT_EQ(loaded_events[0].type, session_event_type::loaded);
}

TEST(RedisSessionStoreExtra, ScanVariantsAndMultipleSeedTargets) {
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed1 = endpoint("127.0.0.1", ports{7000});
        const redis_endpoint seed2 = endpoint("127.0.0.1", ports{7001});
        int call = 0;
        auto first = registry->get(seed1);
        first->handler = [&call](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            if (args[0] == "SCAN") {
                ++call;
                if (call == 1) {
                    return redis_reply::make_array({redis_reply::make_string("7"),
                                                    redis_reply::make_array({redis_reply::make_string("session:a"),
                                                                             redis_reply::make_integer(1),
                                                                             redis_reply::make_status("session:b")})});
                }
                return redis_reply::make_array({redis_reply::make_status("0"),
                                                redis_reply::make_array({redis_reply::make_string("session:c")})});
            }
            return redis_reply::make_status("OK");
        };
        auto second = registry->get(seed2);
        second->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            if (args[0] == "SCAN") {
                return redis_reply::make_array({redis_reply::make_string("0"),
                                                redis_reply::make_array({redis_reply::make_string("session:d")})});
            }
            return redis_reply::make_status("OK");
        };
        redis_session_store store({seed1, seed2}, {}, make_factory(registry));
        EXPECT_EQ(store.count(), 4u);
        EXPECT_EQ(call, 2);
    }
    const vector<redis_reply> bad_scans = {
            redis_reply::make_error("ERR scan"),
            redis_reply::make_array({redis_reply::make_string("0")}),
            redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_array({})}),
            redis_reply::make_array({redis_reply::make_string("0"), redis_reply::make_integer(1)}),
            redis_reply::make_array(
                    {redis_reply::make_string("0"), redis_reply::make_array({redis_reply::make_integer(2)})}),
    };
    for (const auto& reply: bad_scans) {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
        registry->get(seed)->handler = [reply](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "CLUSTER") {
                return redis_reply::make_error("ERR cluster disabled");
            }
            if (args[0] == "SCAN") {
                return reply;
            }
            return redis_reply::make_status("OK");
        };
        redis_session_store store({seed}, {}, make_factory(registry));
        EXPECT_EQ(store.count(), 0u);
    }
}

TEST(RedisSessionStoreExtra, ClusterSlotsParsingRangesAndMasters) {
    const redis_endpoint unreachable_node = endpoint("127.0.0.1", ports{7999});
    const redis_endpoint master1 = endpoint("127.0.0.1", ports{7001});
    const redis_endpoint master2 = endpoint("127.0.0.1", ports{7002});
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed1 = endpoint("10.0.0.1", ports{7000});
    const redis_endpoint seed2 = endpoint("10.0.0.2", ports{7001});
    auto seed1_transport = registry->get(seed1);
    seed1_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR seed1 down");
        }
        return redis_reply::make_status("OK");
    };
    auto seed2_transport = registry->get(seed2);
    seed2_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_array(
                    {redis_reply::make_string("bad-range"), redis_reply::make_array({redis_reply::make_integer(0)}),
                     redis_reply::make_array(
                             {redis_reply::make_string("0"), redis_reply::make_integer(1),
                              redis_reply::make_array({redis_reply::make_string("h"), redis_reply::make_integer(1)})}),
                     redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(1),
                                              redis_reply::make_string("node")}),
                     redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(1),
                                              redis_reply::make_array({redis_reply::make_string("h")})}),
                     redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(1),
                                              redis_reply::make_array({redis_reply::make_integer(1),
                                                                       redis_reply::make_integer(7001)})}),
                     redis_reply::make_array({redis_reply::make_integer(-5), redis_reply::make_integer(1),
                                              redis_reply::make_array({redis_reply::make_string(""),
                                                                       redis_reply::make_string("7001")})}),
                     redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(0),
                                              redis_reply::make_array({redis_reply::make_string("127.0.0.1"),
                                                                       redis_reply::make_integer(7001)})}),
                     redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(0),
                                              redis_reply::make_array({redis_reply::make_string("127.0.0.1"),
                                                                       redis_reply::make_status("bad")})}),
                     redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(0),
                                              redis_reply::make_array({redis_reply::make_string("127.0.0.1"),
                                                                       redis_reply::make_string("notaport")})}),
                     redis_reply::make_array({redis_reply::make_integer(2), redis_reply::make_integer(3),
                                              redis_reply::make_array({redis_reply::make_string("127.0.0.1"),
                                                                       redis_reply::make_integer(7002)})}),
                     redis_reply::make_array({redis_reply::make_integer(5), redis_reply::make_integer(4),
                                              redis_reply::make_array({redis_reply::make_string("127.0.0.1"),
                                                                       redis_reply::make_integer(7002)})}),
                     redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(0),
                                              redis_reply::make_array({redis_reply::make_string("127.0.0.1"),
                                                                       redis_reply::make_integer(7999)})})});
        }
        if (args[0] == "SCAN") {
            return redis_reply::make_array({redis_reply::make_string("0"), redis_reply::make_array({})});
        }
        return redis_reply::make_status("OK");
    };
    auto registry_factory = [registry, unreachable_node](const redis_endpoint& target) -> shared_ptr<redis_transport> {
        if (target.host == unreachable_node.host && target.port == unreachable_node.port) {
            return {};
        }
        return registry->get(target);
    };
    auto master1_transport = registry->get(master1);
    master1_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args[0] == "SCAN") {
            return redis_reply::make_array({redis_reply::make_string("0"), redis_reply::make_array({})});
        }
        return redis_reply::make_status("OK");
    };
    auto master2_transport = registry->get(master2);
    master2_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args[0] == "SCAN") {
            return redis_reply::make_array({redis_reply::make_string("0"), redis_reply::make_array({})});
        }
        return redis_reply::make_status("OK");
    };

    redis_session_store store({seed1, seed2}, {}, move(registry_factory));
    EXPECT_EQ(store.count(), 0u);
    size_t master1_scans = 0;
    for (const auto& command: master1_transport->commands) {
        if (!command.empty() && command[0] == "SCAN") {
            ++master1_scans;
        }
    }
    size_t master2_scans = 0;
    for (const auto& command: master2_transport->commands) {
        if (!command.empty() && command[0] == "SCAN") {
            ++master2_scans;
        }
    }
    EXPECT_EQ(master1_scans, 1u);
    EXPECT_EQ(master2_scans, 1u);
    EXPECT_FALSE(seed1_transport->commands.empty());
    EXPECT_FALSE(seed2_transport->commands.empty());
}

TEST(SessionStoreAdditional, InvalidSessionsAreNotLoadedAndMissingRemovalsEmitNothing) {
    memory_session_store store;
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    http_session invalid;
    invalid.id = "invalid-load";
    invalid.invalidated = true;
    store.save(invalid);
    log.clear();

    EXPECT_FALSE(store.exists("invalid-load"));
    EXPECT_FALSE(store.load("invalid-load").has_value());
    EXPECT_TRUE(log.snapshot().empty());
    store.remove("missing-session");
    EXPECT_TRUE(log.snapshot().empty());
    EXPECT_EQ(store.count(), 1u);
}

TEST(SessionStoreAdditional, ClearingEventHandlerStopsNotifications) {
    memory_session_store store;
    session_event_log log;
    store.set_event_handler(recording_handler(log));
    EXPECT_TRUE(static_cast<bool>(store.event_handler()));

    http_session first;
    first.id = "handler-copy";
    store.save(first);
    EXPECT_EQ(log.size(), 1u);

    store.set_event_handler(session_event_handler{});
    EXPECT_FALSE(static_cast<bool>(store.event_handler()));
    http_session second;
    second.id = "after-clear";
    store.save(second);
    EXPECT_EQ(log.size(), 1u);
    EXPECT_TRUE(store.exists("after-clear"));
}

TEST(RedisSessionStoreExtra, KeyPrefixEscapesGlobCharacters) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    string scanned_match;
    transport->handler = [&scanned_match](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (!args.empty() && args[0] == "SCAN") {
            for (size_t i = 0; i + 1 < args.size(); ++i) {
                if (args[i] == "MATCH") {
                    scanned_match = args[i + 1];
                }
            }
            return redis_reply::make_array({redis_reply::make_string("0"), redis_reply::make_array({})});
        }
        return redis_reply::make_status("OK");
    };

    redis_session_options options;
    options.key_prefix = "sess*?[]\\:";
    redis_session_store store({seed}, options, make_factory(registry));
    EXPECT_EQ(store.count(), 0u);
    EXPECT_EQ(scanned_match, "sess\\*\\?\\[\\]\\\\:*");
}

TEST(RedisSessionStoreExtra, CachedTransportReconnectsAndDropsFailedEndpoint) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (!args.empty() && args[0] == "SCAN") {
            return redis_reply::make_array({redis_reply::make_string("0"), redis_reply::make_array({})});
        }
        if (!args.empty() && args[0] == "GET" && args.size() >= 2) {
            return redis_reply::make_string(serialized_session(args[1]));
        }
        return redis_reply::make_status("OK");
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    ASSERT_TRUE(store.load("cached").has_value());

    transport->disconnect();
    EXPECT_EQ(store.count(), 0u);

    transport->disconnect();
    transport->connect_failures_remaining = 1;
    EXPECT_EQ(store.count(), 0u);
}

TEST(RedisSessionStoreExtra, SentinelEmptySeedsAndUnavailableMaster) {
    redis_session_options options;
    options.mode = redis_topology_mode::sentinel;
    options.sentinel_master = "mymaster";

    {
        redis_session_store store(vector<redis_endpoint>{}, options);
        EXPECT_THROW(store.load("sentinel"), session_store_exception);
        EXPECT_EQ(store.count(), 0u);
    }
    {
        auto registry = make_shared<fake_registry>();
        const redis_endpoint sentinel = endpoint("127.0.0.1", ports{26379});
        registry->get(sentinel)->handler = [](const vector<string>& args) -> redis_reply {
            if (args.size() >= 2 && args[0] == "SENTINEL") {
                return redis_reply::make_array(
                        {redis_reply::make_string("127.0.0.1"), redis_reply::make_string("7002")});
            }
            return redis_reply::make_status("OK");
        };
        const auto factory = [registry, sentinel](const redis_endpoint& target) -> shared_ptr<redis_transport> {
            if (target.host == sentinel.host && target.port == sentinel.port) {
                return registry->get(target);
            }
            return {};
        };
        redis_session_store store({sentinel}, options, factory);
        EXPECT_THROW(store.load("missing-master"), session_store_exception);
        EXPECT_EQ(store.count(), 0u);
    }
}

TEST(RedisSessionStoreExtra, SentinelFallsBackToHealthySeed) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint down_seed = endpoint("127.0.0.1", ports{26379});
    const redis_endpoint healthy_seed = endpoint("127.0.0.1", ports{26380});
    const redis_endpoint master = endpoint("127.0.0.1", ports{7002});
    registry->get(healthy_seed)->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "SENTINEL") {
            return redis_reply::make_array({redis_reply::make_string("127.0.0.1"), redis_reply::make_integer(7002)});
        }
        return redis_reply::make_status("OK");
    };
    registry->get(master)->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "GET") {
            return redis_reply::make_string(serialized_session("sentinel-seed"));
        }
        return redis_reply::make_status("OK");
    };
    const auto factory = [&](const redis_endpoint& target) -> shared_ptr<redis_transport> {
        if (target.host == down_seed.host && target.port == down_seed.port) {
            return make_shared<unreachable_transport>(target);
        }
        return registry->get(target);
    };

    redis_session_options options;
    options.mode = redis_topology_mode::sentinel;
    options.sentinel_master = "mymaster";
    redis_session_store store({down_seed, healthy_seed}, options, factory);
    ASSERT_TRUE(store.load("sentinel-seed").has_value());

    redis_session_store all_down({down_seed}, options, factory);
    EXPECT_THROW(all_down.load("sentinel-seed"), session_store_exception);
}

TEST(RedisSessionStoreExtra, ClusterTopologyRefreshRoutesRequestsAndScanTargets) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    const redis_endpoint master = endpoint("127.0.0.1", ports{7001});
    registry->get(seed)->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_array(
                    {redis_reply::make_array({redis_reply::make_integer(0), redis_reply::make_integer(16383),
                                              redis_reply::make_array({redis_reply::make_string("127.0.0.1"),
                                                                       redis_reply::make_integer(7001)})})});
        }
        return redis_reply::make_status("OK");
    };
    auto master_transport = registry->get(master);
    master_transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "GET") {
            return redis_reply::make_string(serialized_session(args[1]));
        }
        if (!args.empty() && args[0] == "SCAN") {
            return redis_reply::make_array({redis_reply::make_string("0"),
                                            redis_reply::make_array({redis_reply::make_string("session:mapped")})});
        }
        return redis_reply::make_status("OK");
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    ASSERT_TRUE(store.load("mapped").has_value());
    EXPECT_EQ(store.count(), 1u);

    size_t seed_gets = 0;
    for (const auto& command: registry->get(seed)->commands) {
        if (!command.empty() && command[0] == "GET") {
            ++seed_gets;
        }
    }
    EXPECT_EQ(seed_gets, 0u);
    size_t master_gets = 0;
    for (const auto& command: master_transport->commands) {
        if (!command.empty() && command[0] == "GET") {
            ++master_gets;
        }
    }
    EXPECT_EQ(master_gets, 1u);
}

TEST(RedisSessionStoreExtra, ClusterEmptyNodeHostUsesSeedFallbackAndRejectsEmptySeedHost) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("", ports{7000});
    auto transport = registry->get(seed);
    transport->handler = [](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_array({redis_reply::make_array(
                    {redis_reply::make_integer(0), redis_reply::make_integer(16383),
                     redis_reply::make_array({redis_reply::make_string(""), redis_reply::make_integer(7001)})})});
        }
        if (args.size() >= 2 && args[0] == "GET") {
            return redis_reply::make_string(serialized_session(args[1]));
        }
        return redis_reply::make_status("OK");
    };
    redis_session_store store({seed}, {}, make_factory(registry));
    EXPECT_TRUE(store.load("empty-host").has_value());
}

TEST(RedisSessionStoreExtra, AskSecondHopUnavailableReturnsFailure) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    const redis_endpoint middle = endpoint("127.0.0.1", ports{7001});
    const redis_endpoint final_node = endpoint("127.0.0.1", ports{7002});
    const uint16_t slot = redis_cluster_slot("session:ask-missing");
    registry->get(seed)->handler = [slot](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7001");
    };
    registry->get(middle)->handler = [slot](const vector<string>& args) -> redis_reply {
        if (args.size() == 1 && args[0] == "ASKING") {
            return redis_reply::make_status("OK");
        }
        return redis_reply::make_error("ASK " + to_string(slot) + " 127.0.0.1:7002");
    };
    const auto factory = [registry, final_node](const redis_endpoint& target) -> shared_ptr<redis_transport> {
        if (target.host == final_node.host && target.port == final_node.port) {
            return {};
        }
        return registry->get(target);
    };
    redis_session_store store({seed}, {}, factory);
    EXPECT_THROW(store.load("ask-missing"), session_store_exception);
}

TEST(RedisSessionStoreExtra, ClusterReconnectFailureRetriesUntilRedirectLimit) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    auto* transport_ptr = transport.get();
    int get_calls = 0;
    transport->handler = [transport_ptr, &get_calls](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (!args.empty() && args[0] == "GET") {
            ++get_calls;
            if (get_calls == 1) {
                return redis_reply::make_string(serialized_session("reconnect"));
            }
            transport_ptr->disconnect();
            transport_ptr->connect_failures_remaining = 10;
            return redis_reply::make_transport_failure("down");
        }
        return redis_reply::make_status("OK");
    };

    redis_session_options options;
    options.max_redirects = 1;
    redis_session_store store({seed}, options, make_factory(registry));
    ASSERT_TRUE(store.load("reconnect").has_value());
    EXPECT_THROW(store.load("reconnect"), session_store_exception);
    EXPECT_GE(transport->connect_failures_remaining, 1);
}

TEST(RedisSessionStoreExtra, ClusterTransportFailureRefreshesAndRetriesSameRoute) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    int get_calls = 0;
    transport->handler = [&get_calls](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "CLUSTER") {
            return redis_reply::make_error("ERR cluster disabled");
        }
        if (!args.empty() && args[0] == "GET") {
            ++get_calls;
            if (get_calls == 1) {
                return redis_reply::make_transport_failure("down");
            }
            return redis_reply::make_string(serialized_session(args[1]));
        }
        if (!args.empty() && args[0] == "EXPIRE") {
            return redis_reply::make_integer(1);
        }
        return redis_reply::make_status("OK");
    };
    redis_session_store store({seed}, {}, make_factory(registry));
    const auto loaded = store.load("retry-transport");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(get_calls, 2);
}

TEST_F(MemorySessionStoreTest, RegenerateRotatesIdAndRemovesOldKey) {
    http_session session;
    session.id = "old-id";
    session.set("user", "alice");
    session.max_age = seconds{600};
    store.save(session);
    ASSERT_TRUE(store.exists("old-id"));

    const string new_id = store.regenerate("old-id", session);
    ASSERT_FALSE(new_id.empty());
    EXPECT_NE(new_id, "old-id");
    EXPECT_EQ(session.id, new_id);
    EXPECT_TRUE(session.is_new);
    EXPECT_FALSE(store.exists("old-id"));
    ASSERT_TRUE(store.exists(new_id));
    const auto loaded = store.load(new_id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->get("user"), "alice");
    EXPECT_EQ(loaded->max_age.count(), 600);

    http_session unknown;
    unknown.id = "missing";
    EXPECT_TRUE(store.regenerate("missing", unknown).empty());
    EXPECT_EQ(unknown.id, "missing");
    EXPECT_TRUE(store.regenerate("", unknown).empty());
}

TEST(SessionEventTest, RedisStoreRegenerateRotatesKeyAndEmitsEvents) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    redis_memory_backend backend;
    transport->handler = [&backend](const vector<string>& args) -> redis_reply { return backend.handle(args); };

    redis_session_store store({seed}, {}, make_factory(registry));
    session_event_log log;
    store.set_event_handler(recording_handler(log));

    http_session session;
    session.id = "rotate-old";
    session.set("k", "v");
    session.max_age = seconds{120};
    store.save(session);

    const string new_id = store.regenerate("rotate-old", session);
    ASSERT_FALSE(new_id.empty());
    EXPECT_EQ(session.id, new_id);
    EXPECT_TRUE(session.is_new);
    EXPECT_FALSE(store.exists("rotate-old"));
    ASSERT_TRUE(store.exists(new_id));
    const auto loaded = store.load(new_id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->get("k"), "v");

    const auto events = log.snapshot();
    ASSERT_GE(events.size(), 4u);
    EXPECT_EQ(events[1].type, session_event_type::removed);
    EXPECT_EQ(events[1].session_id, "rotate-old");
    EXPECT_EQ(events[2].type, session_event_type::created);
    EXPECT_EQ(events[2].session_id, new_id);

    http_session missing;
    missing.id = "absent";
    EXPECT_TRUE(store.regenerate("absent", missing).empty());
    EXPECT_EQ(missing.id, "absent");
}

TEST(RedisSessionStoreExtra, RegenerateRollsBackWhenOldKeyDeletionFails) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    redis_memory_backend backend;
    bool fail_delete = false;
    transport->handler = [&backend, &fail_delete](const vector<string>& args) -> redis_reply {
        if (fail_delete && args.size() >= 2 && args[0] == "DEL" && args[1] == "session:keep-old") {
            return redis_reply::make_error("ERR delete failed");
        }
        return backend.handle(args);
    };

    redis_session_store store({seed}, {}, make_factory(registry));
    http_session session;
    session.id = "keep-old";
    session.set("k", "v");
    session.max_age = seconds{120};
    store.save(session);

    fail_delete = true;
    http_session rotated = session;
    EXPECT_TRUE(store.regenerate("keep-old", rotated).empty());
    EXPECT_EQ(rotated.id, "keep-old");
    ASSERT_TRUE(store.exists("keep-old"));
    const auto loaded = store.load("keep-old");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->get("k"), "v");
    // Only the old session key remains; the newly written key was rolled back.
    size_t key_count = 0;
    for (const auto& entry: backend.values) {
        if (entry.first.starts_with("session:")) {
            ++key_count;
        }
    }
    EXPECT_EQ(key_count, 1u);
}

TEST(RedisSessionStoreExtra, ConcurrentAccessSerializesSharedConnectionCommands) {
    auto registry = make_shared<fake_registry>();
    const redis_endpoint seed = endpoint("127.0.0.1", ports{7000});
    auto transport = registry->get(seed);
    redis_memory_backend backend;
    http_session session;
    session.id = "shared";
    session.set("k", "v");
    session.max_age = seconds{120};
    backend.handle({"SETEX", "session:shared", "120", redis_session_store::serialize_session(session)});
    atomic<int> active{0};
    atomic<int> max_active{0};
    transport->handler = [&](const vector<string>& args) -> redis_reply {
        const int now = active.fetch_add(1) + 1;
        int observed = max_active.load();
        while (now > observed && !max_active.compare_exchange_weak(observed, now)) {
        }
        this_thread::sleep_for_ms(1);
        active.fetch_sub(1);
        return backend.handle(args);
    };
    redis_session_store store({seed}, {}, make_factory(registry));
    vector<thread> workers;
    for (int i = 0; i < 4; ++i) {
        workers.emplace_back([&] {
            for (int round = 0; round < 10; ++round) {
                const auto loaded = store.load("shared");
                EXPECT_TRUE(loaded.has_value());
            }
        });
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_EQ(max_active.load(), 1);
}

TEST(RedisSessionStoreExtra, SerializationPreservesAbsoluteMaxLifetime) {
    http_session session;
    session.id = "lifetime";
    session.max_age = seconds{60};
    session.max_lifetime = seconds{42};
    session.set("k", "v");
    const string payload = redis_session_store::serialize_session(session);
    const auto loaded = redis_session_store::deserialize_session("lifetime", payload.view());
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->max_lifetime, seconds{42});
    EXPECT_EQ(loaded->max_age, seconds{60});
    EXPECT_EQ(loaded->get("k"), "v");

    http_session legacy = session;
    legacy.max_lifetime = seconds{7};
    const string legacy_payload = redis_session_store::serialize_session(legacy);
    const auto reloaded = redis_session_store::deserialize_session("lifetime", legacy_payload.view());
    ASSERT_TRUE(reloaded.has_value());
    EXPECT_EQ(reloaded->max_lifetime, seconds{7});
}
