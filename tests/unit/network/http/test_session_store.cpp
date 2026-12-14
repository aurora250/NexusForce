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
        bool connect(string& /*error*/) override {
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

    private:
        redis_endpoint endpoint_;
        bool connected_ = false;
    };

    struct fake_registry {
        flat_unordered_map<string, shared_ptr<scripted_transport>> nodes;

        shared_ptr<scripted_transport> get(const redis_endpoint& endpoint) {
            const string key = endpoint.host + ":" + to_string(endpoint.port);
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
            return redis_reply::make_status("OK");
        }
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
    EXPECT_FALSE(store.load("missing").has_value());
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
    session_event_log log;
    manager.set_event_handler(recording_handler(log));

    const auto expired = manager.acquire_session("", true);
    ASSERT_TRUE(expired != nullptr);
    expired->max_age = seconds{1};
    expired->last_access = datetime::now() - 10;

    const auto invalidated = manager.acquire_session("", true);
    ASSERT_TRUE(invalidated != nullptr);
    invalidated->invalidated = true;

    log.clear();
    manager.cleanup_expired_sessions_now();

    const auto events = log.snapshot();
    ASSERT_EQ(events.size(), 2u);
    size_t expired_count = 0;
    size_t invalidated_count = 0;
    for (const auto& event: events) {
        if (event.type == session_event_type::expired) {
            ++expired_count;
            EXPECT_EQ(event.session_id, expired->session_id());
            EXPECT_EQ(event.reason, "expired");
        } else if (event.type == session_event_type::invalidated) {
            ++invalidated_count;
            EXPECT_EQ(event.session_id, invalidated->session_id());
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
