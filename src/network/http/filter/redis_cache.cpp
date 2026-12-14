#include <NeForce/network/http/filter/redis_cache.hpp>
#include <NeForce/core/time/datetime.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr string_view cache_magic = "NFC1";

    void append_u32(string& output, const uint32_t value) {
        output.push_back(static_cast<char>((value >> 24) & 0xFFU));
        output.push_back(static_cast<char>((value >> 16) & 0xFFU));
        output.push_back(static_cast<char>((value >> 8) & 0xFFU));
        output.push_back(static_cast<char>(value & 0xFFU));
    }

    void append_u64(string& output, const uint64_t value) {
        append_u32(output, static_cast<uint32_t>(value >> 32));
        append_u32(output, static_cast<uint32_t>(value & 0xFFFFFFFFU));
    }

    void append_bytes(string& output, const string_view value) {
        append_u32(output, static_cast<uint32_t>(value.size()));
        output += string(value.data(), value.size());
    }

    struct cache_reader {
        string_view data;
        size_t position{0};

        NEFORCE_NODISCARD bool read_u32(uint32_t& value) noexcept {
            if (position + 4 > data.size()) {
                return false;
            }
            value = (static_cast<uint32_t>(static_cast<unsigned char>(data[position])) << 24) |
                    (static_cast<uint32_t>(static_cast<unsigned char>(data[position + 1])) << 16) |
                    (static_cast<uint32_t>(static_cast<unsigned char>(data[position + 2])) << 8) |
                    static_cast<uint32_t>(static_cast<unsigned char>(data[position + 3]));
            position += 4;
            return true;
        }

        NEFORCE_NODISCARD bool read_u64(uint64_t& value) noexcept {
            uint32_t high = 0;
            uint32_t low = 0;
            if (!read_u32(high) || !read_u32(low)) {
                return false;
            }
            value = (static_cast<uint64_t>(high) << 32) | low;
            return true;
        }

        NEFORCE_NODISCARD bool read_string(string& value) {
            uint32_t size = 0;
            if (!read_u32(size) || position + size > data.size()) {
                return false;
            }
            value.assign(data.data() + position, size);
            position += size;
            return true;
        }
    };
} // namespace


redis_cache_store::redis_cache_store(shared_ptr<redis_transport> transport, redis_cache_options options,
                                     redis_transport_factory factory) :
transport_(move(transport)),
factory_(move(factory)),
options_(move(options)) {}

redis_cache_store::redis_cache_store(redis_endpoint endpoint, redis_cache_options options) :
transport_(redis_make_transport(endpoint)),
options_(move(options)) {}

void redis_cache_store::set_transport(shared_ptr<redis_transport> transport) {
    lock<mutex> lk(mutex_);
    transport_ = move(transport);
}

void redis_cache_store::set_transport_factory(redis_transport_factory factory) {
    lock<mutex> lk(mutex_);
    factory_ = move(factory);
}

string redis_cache_store::serialize_response(const response_cache::cached_response& response) {
    string output(cache_magic);
    append_u32(output, static_cast<uint32_t>(response.status));
    append_bytes(output, response.status_message.view());
    append_u32(output, static_cast<uint32_t>(response.headers.size()));
    for (const auto& header: response.headers) {
        append_bytes(output, header.first.view());
        append_bytes(output, header.second.view());
    }
    append_bytes(output, response.body.view());
    append_bytes(output, response.etag.view());
    append_bytes(output, response.cached_at.to_RFC3339().view());
    append_u64(output, static_cast<uint64_t>(response.max_age.count()));
    append_bytes(output, response.vary.view());
    output.push_back(response.must_revalidate ? '1' : '0');
    return output;
}

optional<response_cache::cached_response> redis_cache_store::deserialize_response(const string_view payload) {
    if (payload.size() < cache_magic.size() || payload.substr(0, cache_magic.size()) != cache_magic) {
        return none;
    }
    cache_reader reader_data{payload.tail(cache_magic.size()), 0};
    uint32_t status = 0;
    uint32_t header_count = 0;
    uint64_t max_age = 0;
    string cached_at;
    response_cache::cached_response response;
    if (!reader_data.read_u32(status) || !reader_data.read_string(response.status_message) ||
        !reader_data.read_u32(header_count) || header_count > 10000) {
        return none;
    }
    response.status = static_cast<http_status>(static_cast<uint16_t>(status));
    for (uint32_t i = 0; i < header_count; ++i) {
        string name;
        string value;
        if (!reader_data.read_string(name) || !reader_data.read_string(value)) {
            return none;
        }
        response.headers[move(name)] = move(value);
    }
    if (!reader_data.read_string(response.body) || !reader_data.read_string(response.etag) ||
        !reader_data.read_string(cached_at) || !reader_data.read_u64(max_age) ||
        !reader_data.read_string(response.vary) || reader_data.position >= reader_data.data.size()) {
        return none;
    }
    response.max_age = seconds{static_cast<int64_t>(max_age)};
    response.must_revalidate = reader_data.data[reader_data.position++] == '1';
    try {
        response.cached_at = datetime::parse_RFC3339(cached_at.view());
    } catch (...) {
        return none;
    }
    return response;
}

shared_ptr<redis_transport> redis_cache_store::make_redirect_transport(const redis_endpoint& endpoint,
                                                                       const redis_endpoint& current) {
    redis_endpoint target = endpoint;
    if (target.password.empty()) {
        target.password = current.password;
    }
    shared_ptr<redis_transport> transport;
    if (factory_) {
        transport = factory_(target);
    } else {
        transport = redis_make_transport(target);
    }
    if (!transport) {
        return {};
    }
    string error;
    if (!transport->connect(error)) {
        return {};
    }
    return transport;
}

redis_reply redis_cache_store::execute(const vector<string>& args) {
    try {
        lock<mutex> lk(mutex_);
        if (!transport_) {
            ++errors_;
            return redis_reply::make_transport_failure("Redis cache transport is not configured");
        }
        if (!transport_->connected()) {
            string error;
            if (!transport_->connect(error)) {
                ++errors_;
                return redis_reply::make_transport_failure(move(error));
            }
        }

        const redis_endpoint current = transport_->endpoint();
        redis_reply reply = transport_->execute(args);
        for (size_t attempt = 0; attempt < options_.redirect_retries; ++attempt) {
            if (reply.is_transport_failure()) {
                ++errors_;
                return reply;
            }
            if (!reply.is_error()) {
                return reply;
            }
            const auto redirect = redis_parse_redirect(reply.text.view());
            if (!redirect) {
                return reply;
            }
            ++redirects_;
            const auto target = make_redirect_transport(redirect->endpoint, current);
            if (!target) {
                ++errors_;
                return redis_reply::make_transport_failure("Redis redirect target is unavailable");
            }
            if (redirect->ask) {
                target->execute({"ASKING"});
                reply = target->execute(args);
            } else {
                transport_ = target;
                reply = transport_->execute(args);
            }
        }
        return reply;
    } catch (...) {
        ++errors_;
        return redis_reply::make_transport_failure("Redis cache transport raised an exception");
    }
}

optional<response_cache::cached_response> redis_cache_store::get(const string& key) {
    try {
        const string redis_key = options_.key_prefix + key;
        const redis_reply reply = execute({"GET", redis_key});
        if (reply.is_transport_failure()) {
            return none;
        }
        if (reply.is_error()) {
            ++errors_;
            return none;
        }
        if (reply.type != redis_reply_type::string_value) {
            ++misses_;
            return none;
        }
        auto cached = deserialize_response(reply.text.view());
        if (!cached) {
            ++errors_;
            return none;
        }
        if (seconds{datetime::now() - cached->cached_at} >= cached->max_age) {
            ++misses_;
            static_cast<void>(execute({"DEL", redis_key}));
            return none;
        }
        ++hits_;
        return cached;
    } catch (...) {
        ++errors_;
        return none;
    }
}

bool redis_cache_store::put(const string& key, const response_cache::cached_response& response, seconds ttl) {
    try {
        const int64_t effective_ttl = ttl.count() > 0 ? ttl.count() : options_.default_ttl.count();
        if (effective_ttl <= 0) {
            return false;
        }
        const string redis_key = options_.key_prefix + key;
        const redis_reply reply = execute({"SETEX", redis_key, to_string(effective_ttl), serialize_response(response)});
        if (reply.is_transport_failure() || reply.is_error()) {
            if (reply.is_error()) {
                ++errors_;
            }
            return false;
        }
        ++writes_;
        return true;
    } catch (...) {
        ++errors_;
        return false;
    }
}

bool redis_cache_store::remove(const string& key) {
    try {
        const string redis_key = options_.key_prefix + key;
        const redis_reply reply = execute({"DEL", redis_key});
        return !reply.is_transport_failure() && !reply.is_error();
    } catch (...) {
        ++errors_;
        return false;
    }
}

seconds redis_cache_store::default_ttl() const noexcept { return options_.default_ttl; }

redis_cache_stats redis_cache_store::stats() const {
    redis_cache_stats snapshot;
    snapshot.hits = hits_.load();
    snapshot.misses = misses_.load();
    snapshot.errors = errors_.load();
    snapshot.writes = writes_.load();
    snapshot.redirects = redirects_.load();
    return snapshot;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
