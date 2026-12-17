#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/network/smtp/smtp_queue.hpp>
#include <helper/network_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::smtp;
using neforce::test::make_temp_path;
using neforce::test::make_test_message;

class SmtpQueueTest : public ::testing::Test {
protected:
    void SetUp() override {
        directory_ = path(make_temp_path());
        ignore = filesystem::remove_all(directory_);
    }

    void TearDown() override { ignore = filesystem::remove_all(directory_); }

    smtp_queue::config queue_config() const {
        smtp_queue::config cfg;
        cfg.directory = directory_;
        cfg.retry_interval = seconds(0);
        return cfg;
    }

    path directory_;
};

TEST_F(SmtpQueueTest, EnqueueListLoadRoundTrip) {
    smtp_queue queue(queue_config());
    smtp_message message = make_test_message();
    message.smtp_utf8 = true;
    message.dsn_return_full = true;
    message.dsn_envid = "env-123";
    message.dsn_notify = "FAILURE,DELAY";
    message.raw_content = "From: sender@example.org\r\nContent-Type: multipart/mixed; boundary=b\r\n\r\n--b--\r\n";
    const string id = queue.enqueue(message, "relay.example.org");
    ASSERT_FALSE(id.empty());
    EXPECT_EQ(queue.size(), 1u);

    auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, id);
    EXPECT_EQ(entries[0].next_hop, "relay.example.org");
    EXPECT_EQ(entries[0].attempts, 0u);
    EXPECT_EQ(entries[0].message.from, message.from);
    ASSERT_EQ(entries[0].message.to.size(), 2u);
    EXPECT_EQ(entries[0].message.to[0], "bob@example.org");
    EXPECT_EQ(entries[0].message.to[1], "carol@example.net");
    ASSERT_EQ(entries[0].message.cc.size(), 1u);
    EXPECT_EQ(entries[0].message.cc[0], "dave@example.org");
    ASSERT_EQ(entries[0].message.bcc.size(), 1u);
    EXPECT_EQ(entries[0].message.bcc[0], "eve@example.net");
    EXPECT_EQ(entries[0].message.subject, message.subject);
    EXPECT_EQ(entries[0].message.body, message.body);
    EXPECT_TRUE(entries[0].message.is_html);
    EXPECT_EQ(entries[0].message.extra_headers["X-Custom"], "value%with\ttab");
    EXPECT_EQ(entries[0].message.extra_headers["X-Newline"], "line1\nline2");
    EXPECT_TRUE(entries[0].message.smtp_utf8);
    EXPECT_TRUE(entries[0].message.dsn_return_full);
    EXPECT_FALSE(entries[0].message.dsn_return_headers);
    EXPECT_EQ(entries[0].message.dsn_envid, "env-123");
    EXPECT_EQ(entries[0].message.dsn_notify, "FAILURE,DELAY");
    EXPECT_EQ(entries[0].message.raw_content, message.raw_content);

    auto loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->message.body, message.body);
    EXPECT_EQ(loaded->message.extra_headers["X-Newline"], "line1\nline2");
}

TEST_F(SmtpQueueTest, MarkAttemptUpdatesMetadata) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message());
    const auto next_retry = system_clock::now() + seconds(120);
    EXPECT_TRUE(queue.mark_attempt(id, "550 rejected", next_retry));

    auto loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->attempts, 1u);
    EXPECT_EQ(loaded->last_error, "550 rejected");
    EXPECT_EQ(system_clock::to_seconds(loaded->next_retry).count(), system_clock::to_seconds(next_retry).count());
    EXPECT_FALSE(queue.mark_attempt("missing-entry", "error", next_retry));
}

TEST_F(SmtpQueueTest, RemoveAndUpdateEntries) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "custom-entry");
    EXPECT_EQ(id, "custom-entry");

    auto loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    smtp_queue::entry updated = *loaded;
    updated.message.subject = "updated subject";
    updated.attempts = 3;
    EXPECT_TRUE(queue.update(updated));

    loaded = queue.load(id);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->message.subject, "updated subject");
    EXPECT_EQ(loaded->attempts, 3u);

    EXPECT_TRUE(queue.remove(id));
    EXPECT_FALSE(queue.remove(id));
    EXPECT_FALSE(queue.load(id).has_value());
    EXPECT_EQ(queue.size(), 0u);
}

TEST_F(SmtpQueueTest, EntriesSurviveReopen) {
    string id;
    {
        smtp_queue queue(queue_config());
        id = queue.enqueue(make_test_message());
    }
    {
        smtp_queue reopened(queue_config());
        const auto entries = reopened.list();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].id, id);
        auto loaded = reopened.load(id);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(loaded->message.subject, "Hello from NeForce");
    }
}

TEST_F(SmtpQueueTest, DamagedFilesAreSkippedAndReported) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message());
    const path broken = directory_ / "broken.msg";
    ASSERT_TRUE(filesystem::create_and_write(broken, "garbage without a separator"));

    vector<smtp_queue::damage> damaged;
    const auto entries = queue.list(&damaged);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, id);
    ASSERT_EQ(damaged.size(), 1u);
    EXPECT_NE(damaged[0].file.find("broken.msg"), string::npos);
    EXPECT_EQ(queue.size(), 1u);
}

TEST_F(SmtpQueueTest, RejectsInvalidIdAndOversizedMessage) {
    smtp_queue queue(queue_config());
    EXPECT_THROW(queue.enqueue(make_test_message(), "", "../escape"), value_exception);
    EXPECT_THROW(static_cast<void>(queue.load("../escape")), value_exception);

    smtp_queue::config cfg = queue_config();
    cfg.max_message_size = 32_B;
    smtp_queue limited(cfg);
    EXPECT_THROW(limited.enqueue(make_test_message()), value_exception);
}

TEST_F(SmtpQueueTest, UnconfiguredQueueRejectsOperations) {
    smtp_queue queue;
    EXPECT_THROW(queue.enqueue(make_test_message()), value_exception);
    EXPECT_THROW(static_cast<void>(queue.list()), value_exception);
}


TEST_F(SmtpQueueTest, DueReturnsEntriesInRetryOrder) {
    smtp_queue queue(queue_config());
    const string first = queue.enqueue(make_test_message(), "", "due-a");
    const string second = queue.enqueue(make_test_message(), "", "due-b");
    const string third = queue.enqueue(make_test_message(), "", "due-c");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.mark_attempt(second, "retry later", now + seconds(5)));
    EXPECT_TRUE(queue.mark_attempt(first, "retry now", now));
    EXPECT_TRUE(queue.mark_attempt(third, "retry much later", now + seconds(600)));

    const auto entries = queue.due(now, 0);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, first);

    const auto later = queue.due(now + seconds(10), 0);
    ASSERT_EQ(later.size(), 2u);
    EXPECT_EQ(later[0].id, first);
    EXPECT_EQ(later[1].id, second);

    const auto limited = queue.due(now + seconds(10), 1);
    ASSERT_EQ(limited.size(), 1u);
    EXPECT_EQ(limited[0].id, first);

    EXPECT_EQ(queue.due(now + seconds(1), 0).size(), 1u);
    EXPECT_EQ(queue.due(now + seconds(600), 0).size(), 3u);
}

TEST_F(SmtpQueueTest, DueSkipsEntriesUnderLease) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "leased-due");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.due(now, 0).size() == 1u);
    EXPECT_TRUE(queue.claim(id, seconds(30), now));
    EXPECT_TRUE(queue.due(now, 0).empty());
    EXPECT_EQ(queue.due(now + seconds(31), 0).size(), 1u);
    EXPECT_FALSE(queue.release(id));
}

TEST_F(SmtpQueueTest, ClaimAndReleaseAreExclusive) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "claimed-entry");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.claim(id, seconds(30), now));
    EXPECT_FALSE(queue.claim(id, seconds(30), now));
    EXPECT_TRUE(queue.release(id));
    EXPECT_TRUE(queue.claim(id, seconds(30), now));
    EXPECT_TRUE(queue.release(id));
    EXPECT_FALSE(queue.release(id));
    EXPECT_FALSE(queue.claim("missing-entry", seconds(30), now));
}

TEST_F(SmtpQueueTest, ClaimLeaseExpires) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message(), "", "expiring-entry");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.claim(id, seconds(10), now));
    EXPECT_FALSE(queue.claim(id, seconds(10), now + seconds(5)));
    EXPECT_TRUE(queue.claim(id, seconds(10), now + seconds(11)));
    EXPECT_TRUE(queue.release(id));
}

TEST_F(SmtpQueueTest, ConcurrentClaimsAreExclusive) {
    smtp_queue setup(queue_config());
    const string id = setup.enqueue(make_test_message(), "", "contended-entry");
    const auto now = system_clock::now();
    atomic<int> wins{0};
    vector<thread> workers;
    for (int index = 0; index < 8; ++index) {
        workers.emplace_back([this, &wins, &id, now] {
            smtp_queue queue(queue_config());
            if (queue.claim(id, seconds(60), now)) {
                ++wins;
            }
        });
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_EQ(wins.load(), 1);
}

TEST_F(SmtpQueueTest, BounceEntryRoundTripsAcrossReopen) {
    const smtp_message original = make_test_message();
    string id;
    {
        smtp_queue queue(queue_config());
        id = queue.enqueue_bounce(original, "550 mailbox unavailable", 550);
        ASSERT_FALSE(id.empty());
        const auto entries = queue.list();
        ASSERT_EQ(entries.size(), 1u);
        ASSERT_TRUE(entries[0].bounce.has_value());
        EXPECT_EQ(entries[0].bounce->original_from, original.from);
        ASSERT_EQ(entries[0].bounce->recipients.size(), 4u);
        EXPECT_EQ(entries[0].bounce->status, 550);
        EXPECT_EQ(entries[0].bounce->reason, "550 mailbox unavailable");
        ASSERT_EQ(entries[0].message.to.size(), 1u);
        EXPECT_EQ(entries[0].message.to[0], original.from);
        EXPECT_NE(entries[0].message.subject.find("Delivery Status"), string::npos);
    }

    smtp_queue reopened(queue_config());
    const auto loaded = reopened.load(id);
    ASSERT_TRUE(loaded.has_value());
    ASSERT_TRUE(loaded->bounce.has_value());
    EXPECT_EQ(loaded->bounce->original_from, original.from);
    ASSERT_EQ(loaded->bounce->recipients.size(), 4u);
    EXPECT_EQ(loaded->bounce->status, 550);
    EXPECT_EQ(loaded->message.to[0], original.from);

    smtp_message anonymous = make_test_message();
    anonymous.from.clear();
    EXPECT_TRUE(reopened.enqueue_bounce(anonymous, "no sender", 550).empty());
}

TEST_F(SmtpQueueTest, StatisticsAggregateQueueState) {
    smtp_queue queue(queue_config());
    const string first = queue.enqueue(make_test_message(), "", "stats-a");
    ignore = queue.enqueue(make_test_message(), "", "stats-b");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.mark_attempt(first, "451 temporary", now));

    auto snapshot = queue.stats();
    EXPECT_EQ(snapshot.pending, 2u);
    EXPECT_EQ(snapshot.attempts, 1u);
    EXPECT_EQ(snapshot.failures, 1u);
    EXPECT_EQ(snapshot.last_error, "451 temporary");

    EXPECT_TRUE(queue.mark_attempt("stats-b", "550 permanent", now));
    snapshot = queue.stats();
    EXPECT_EQ(snapshot.pending, 2u);
    EXPECT_EQ(snapshot.attempts, 2u);
    EXPECT_EQ(snapshot.failures, 2u);
    EXPECT_EQ(snapshot.last_error, "550 permanent");
}

TEST_F(SmtpQueueTest, RejectsInvalidLease) {
    smtp_queue queue(queue_config());
    const string id = queue.enqueue(make_test_message());
    EXPECT_THROW(static_cast<void>(queue.claim(id, milliseconds(0))), value_exception);
    EXPECT_THROW(static_cast<void>(queue.claim(id, milliseconds(-1))), value_exception);
    EXPECT_FALSE(queue.release("missing-entry"));
}

TEST_F(SmtpQueueTest, LegacySpoolFileStillLoads) {
    string legacy = "NEFORCE-SMTP-SPOOL 1\n";
    legacy += "id=legacy-entry\n";
    legacy += "next_hop=\n";
    legacy += "attempts=2\n";
    legacy += "created=1700000000\n";
    legacy += "next_retry=1700000100\n";
    legacy += "last_error=451 try later\n";
    legacy += "from=alice@example.com\n";
    legacy += "to=bob@example.org\n";
    legacy += "subject=legacy\n";
    legacy += "is_html=0\n";
    legacy += "smtp_utf8=0\n";
    legacy += "dsn_full=0\n";
    legacy += "dsn_headers=0\n";
    legacy += "dsn_envid=\n";
    legacy += "dsn_notify=\n";
    legacy += "body_length=5\n";
    legacy += "\nhello";
    ASSERT_TRUE(filesystem::create_and_write(directory_ / "legacy-entry.msg", legacy));

    smtp_queue queue(queue_config());
    const auto entries = queue.list();
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].id, "legacy-entry");
    EXPECT_EQ(entries[0].attempts, 2u);
    EXPECT_EQ(entries[0].last_error, "451 try later");
    EXPECT_EQ(entries[0].message.body, "hello");
    EXPECT_FALSE(entries[0].bounce.has_value());
    EXPECT_EQ(system_clock::to_seconds(entries[0].next_retry).count(), 1700000100);

    const auto loaded = queue.load("legacy-entry");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->message.from, "alice@example.com");
}

TEST_F(SmtpQueueTest, CraftedSpoolFilesReportSpecificDamageReasons) {
    smtp_queue queue(queue_config());
    struct damaged_case {
        string name;
        string content;
        string expected;
    };
    const string magic = "NEFORCE-SMTP-SPOOL 1\n";
    const string valid_tail = "attempts=0\ncreated=1700000000\nnext_retry=1700000000\nfrom=alice@example.com\n"
                              "body_length=0\n\n";
    vector<damaged_case> cases;
    cases.push_back({"badmagic", "WRONG MAGIC\nid=x\n\n", "unknown spool format"});
    cases.push_back({"malformed", magic + "malformedline\n\n", "malformed header line"});
    cases.push_back({"escape", magic + "id=bad%ZZ\n\n", "invalid escape sequence in header"});
    cases.push_back({"attempts", magic + "id=attempts\nattempts=abc\n\n", "invalid attempts field"});
    cases.push_back({"attempts_overflow", magic + "id=attempts_overflow\nattempts=999999999999999999999999x\n\n",
                     "invalid attempts field"});
    cases.push_back({"created", magic + "id=created\ncreated=abc\n\n", "invalid created field"});
    cases.push_back({"nextretry", magic + "id=nextretry\nnext_retry=abc\n\n", "invalid next_retry field"});
    cases.push_back({"bounce_status_number", magic + "id=bounce_status_number\nbounce_status=abc\n\n",
                     "invalid bounce_status field"});
    cases.push_back({"bounce_status_tail", magic + "id=bounce_status_tail\nbounce_status=1x\n\n",
                     "invalid bounce_status field"});
    cases.push_back(
            {"bounce_created", magic + "id=bounce_created\nbounce_created=abc\n\n", "invalid bounce_created field"});
    cases.push_back({"hvalue", magic + "id=hvalue\nh_value=orphan\n\n", "extra header value without name"});
    cases.push_back({"hname", magic + "id=hname\nh_name=orphan\n\n", "extra header name without value"});
    cases.push_back({"required", magic + "id=required\nfrom=a@b\n\n", "missing required spool field"});
    cases.push_back({"bodylength", magic + "id=bodylength\nfrom=a@b\nbody_length=10\n\n", "body length mismatch"});
    cases.push_back(
            {"badbodylength", magic + "id=badbodylength\nfrom=a@b\nbody_length=abc\n\n", "invalid body_length field"});
    cases.push_back({"rawlength", magic + "id=rawlength\nfrom=a@b\nraw_length=abc\nbody_length=0\n\n",
                     "invalid raw_length field"});
    for (const auto& item: cases) {
        const path file = directory_ / (item.name + ".msg").view();
        ASSERT_TRUE(filesystem::create_and_write(file, item.content));
        vector<smtp_queue::damage> damaged;
        const auto entries = queue.list(&damaged);
        EXPECT_TRUE(entries.empty());
        ASSERT_EQ(damaged.size(), static_cast<size_t>(1));
        EXPECT_NE(damaged[0].reason.find(item.expected), string::npos);
        EXPECT_NE(damaged[0].file.find(item.name), string::npos);
        ignore = filesystem::remove(file);
    }
    const path mismatch = directory_ / "mismatch.msg";
    ASSERT_TRUE(filesystem::create_and_write(mismatch, magic + "id=other\n" + valid_tail));
    vector<smtp_queue::damage> mismatch_damage;
    EXPECT_TRUE(queue.list(&mismatch_damage).empty());
    ASSERT_EQ(mismatch_damage.size(), static_cast<size_t>(1));
    EXPECT_NE(mismatch_damage[0].reason.find("entry id does not match file name"), string::npos);
    ignore = filesystem::remove(mismatch);
}

TEST_F(SmtpQueueTest, InvalidIdsAndDirectoryConfigurationErrors) {
    smtp_queue queue(queue_config());
    const auto now = system_clock::now();
    EXPECT_THROW(static_cast<void>(queue.enqueue(make_test_message(), "", "bad:id")), value_exception);
    EXPECT_THROW(static_cast<void>(queue.enqueue(make_test_message(), "", "bad id")), value_exception);
    EXPECT_THROW(static_cast<void>(queue.enqueue(make_test_message(), "", string(129, 'a'))), value_exception);
    EXPECT_THROW(queue.remove("bad:id"), value_exception);
    EXPECT_THROW(queue.mark_attempt("bad:id", "error", now), value_exception);
    EXPECT_THROW(static_cast<void>(queue.claim("bad:id", seconds(10), now)), value_exception);
    EXPECT_THROW(queue.release("bad:id"), value_exception);
    smtp_queue::entry invalid;
    invalid.id = "bad/id";
    EXPECT_THROW(queue.update(invalid), value_exception);

    smtp_queue::config empty;
    EXPECT_THROW(smtp_queue{empty}, value_exception);

    const path blocker = directory_ / "blocker";
    ASSERT_TRUE(filesystem::create_and_write(blocker, "not a directory"));
    smtp_queue::config nested = queue_config();
    nested.directory = blocker / "sub";
    EXPECT_THROW(queue.set_config(nested), file_exception);

    smtp_queue::config not_directory = queue_config();
    not_directory.directory = blocker;
    EXPECT_THROW(queue.set_config(not_directory), value_exception);
}

TEST_F(SmtpQueueTest, DamagedLoadAndMarkAttemptReturnFalse) {
    smtp_queue queue(queue_config());
    const string bad = "NEFORCE-SMTP-SPOOL 1\nmalformed\n\n";
    ASSERT_TRUE(filesystem::create_and_write(directory_ / "badload.msg", bad));
    ASSERT_TRUE(filesystem::create_and_write(directory_ / "badmark.msg", bad));
    EXPECT_FALSE(queue.load("badload").has_value());
    EXPECT_FALSE(queue.mark_attempt("badmark", "error", system_clock::now()));

    const path occupied = directory_ / "occupied.msg";
    ASSERT_TRUE(filesystem::create_directories(occupied));
    ASSERT_TRUE(filesystem::create_and_write(occupied / "child", "x"));
    EXPECT_THROW(static_cast<void>(queue.enqueue(make_test_message(), "", "occupied")), file_exception);
}

TEST_F(SmtpQueueTest, ListAndDueTieBreakByEntryId) {
    smtp_queue queue(queue_config());
    const string magic = "NEFORCE-SMTP-SPOOL 1\n";
    const string tail = "attempts=0\ncreated=1700000000\nnext_retry=1700000000\nfrom=alice@example.com\n"
                        "body_length=0\n\n";
    ASSERT_TRUE(filesystem::create_and_write(directory_ / "tie-b.msg", magic + "id=tie-b\n" + tail));
    ASSERT_TRUE(filesystem::create_and_write(directory_ / "tie-a.msg", magic + "id=tie-a\n" + tail));
    const auto entries = queue.list();
    ASSERT_EQ(entries.size(), static_cast<size_t>(2));
    EXPECT_EQ(entries[0].id, "tie-a");
    EXPECT_EQ(entries[1].id, "tie-b");

    ignore = filesystem::remove(directory_ / "tie-a.msg");
    ignore = filesystem::remove(directory_ / "tie-b.msg");
    queue.enqueue(make_test_message(), "", "due-b");
    queue.enqueue(make_test_message(), "", "due-a");
    const auto now = system_clock::now();
    EXPECT_TRUE(queue.mark_attempt("due-a", "first", now));
    EXPECT_TRUE(queue.mark_attempt("due-b", "second", now));
    const auto due = queue.due(now, 0);
    ASSERT_EQ(due.size(), static_cast<size_t>(2));
    EXPECT_EQ(due[0].id, "due-a");
    EXPECT_EQ(due[1].id, "due-b");
}
