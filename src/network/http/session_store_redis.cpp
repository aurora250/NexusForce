#include <NeForce/network/http/session_store_redis.hpp>
#include <NeForce/core/time/datetime.hpp>
#ifdef NEFORCE_SUPPORT_HIREDIS
#    include <hiredis/hiredis.h>
#    include <NeForce/db/redis/redis_connect.hpp>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr char serialization_magic[] = {'N', 'F', 'S', '1'};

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

    struct binary_reader {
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

    uint16_t crc16_xmodem(const string_view text) noexcept {
        uint16_t crc = 0;
        for (const char raw: text) {
            crc ^= static_cast<uint16_t>(static_cast<unsigned char>(raw) << 8);
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc & 0x8000U) != 0 ? static_cast<uint16_t>((crc << 1) ^ 0x1021U)
                                           : static_cast<uint16_t>(crc << 1);
            }
        }
        return crc;
    }

    string_view hash_tag(const string_view key) noexcept {
        const size_t open = key.find('{');
        if (open == string_view::npos) {
            return key;
        }
        const size_t close = key.find('}', open + 1);
        if (close == string_view::npos || close == open + 1) {
            return key;
        }
        return key.view(open + 1, close - open - 1);
    }

    string_view trim_view(const string_view value) noexcept {
        size_t begin = 0;
        size_t end = value.size();
        while (begin < end && (value[begin] == ' ' || value[begin] == '\t')) {
            ++begin;
        }
        while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t')) {
            --end;
        }
        return value.view(begin, end - begin);
    }

    bool parse_port(const string_view text, ports& port) noexcept {
        if (text.empty() || text.size() > 5) {
            return false;
        }
        uint32_t value = 0;
        for (const char c: text) {
            if (c < '0' || c > '9') {
                return false;
            }
            value = value * 10 + static_cast<uint32_t>(c - '0');
        }
        if (value == 0 || value > 65535) {
            return false;
        }
        port = ports(value);
        return true;
    }

    bool parse_host_port(const string_view text, redis_endpoint& endpoint) {
        if (text.empty()) {
            return false;
        }
        const size_t colon = text.rfind(':');
        if (colon == string_view::npos) {
            endpoint.host = string(text);
            endpoint.port = ports::redis;
            return !endpoint.host.empty();
        }
        string_view host = text.head(colon);
        if (host.size() >= 2 && host.front() == '[' && host.back() == ']') {
            host = host.view(1, host.size() - 2);
        }
        if (host.empty() || !parse_port(text.tail(colon + 1), endpoint.port)) {
            return false;
        }
        endpoint.host = string(host);
        return true;
    }

    string escape_glob(const string_view pattern) {
        string escaped;
        escaped.reserve(pattern.size() + 8);
        for (const char c: pattern) {
            if (c == '*' || c == '?' || c == '[' || c == ']' || c == '\\') {
                escaped += '\\';
            }
            escaped += c;
        }
        return escaped;
    }

    string endpoint_key(const redis_endpoint& endpoint) {
        return endpoint.host + ":" + to_string(endpoint.port.value());
    }

    redis_reply transport_failure(string message) { return redis_reply::make_transport_failure(move(message)); }

#ifdef NEFORCE_SUPPORT_HIREDIS
    redis_reply convert_reply(redisReply* reply) {
        if (reply == nullptr) {
            return transport_failure("Redis transport failure");
        }
        redis_reply converted;
        switch (reply->type) {
            case REDIS_REPLY_STATUS:
                converted.type = redis_reply_type::status;
                converted.text.assign(reply->str != nullptr ? reply->str : "", reply->len);
                break;
            case REDIS_REPLY_ERROR:
                converted.type = redis_reply_type::error;
                converted.text.assign(reply->str != nullptr ? reply->str : "", reply->len);
                break;
            case REDIS_REPLY_INTEGER:
                converted.type = redis_reply_type::integer_value;
                converted.number = reply->integer;
                break;
            case REDIS_REPLY_STRING:
                converted.type = redis_reply_type::string_value;
                converted.text.assign(reply->str != nullptr ? reply->str : "", reply->len);
                break;
            case REDIS_REPLY_ARRAY:
                converted.type = redis_reply_type::array;
                converted.elements.reserve(reply->elements);
                for (size_t i = 0; i < reply->elements; ++i) {
                    converted.elements.push_back(make_shared<redis_reply>(convert_reply(reply->element[i])));
                }
                break;
            default:
                converted.type = redis_reply_type::nil;
                break;
        }
        return converted;
    }

    class hiredis_transport final : public redis_transport {
    public:
        explicit hiredis_transport(redis_endpoint endpoint) :
        endpoint_(move(endpoint)) {}

        NEFORCE_NODISCARD const redis_endpoint& endpoint() const noexcept override { return endpoint_; }

        bool connect(string& error) override {
            disconnect();
            db_config config = db_config::for_redis("0");
            config.host = endpoint_.host;
            config.port = ports(endpoint_.port);
            config.password = endpoint_.password;
            if (!connection_.connect(config)) {
                error = string(connection_.get_error());
                return false;
            }
            return true;
        }

        void disconnect() noexcept override { connection_.close(); }

        NEFORCE_NODISCARD bool connected() const noexcept override { return connection_.connected(); }

        redis_reply execute(const vector<string>& args) override {
            auto* context = static_cast<::redisContext*>(connection_.native_handle());
            if (context == nullptr || args.empty()) {
                return transport_failure("Redis connection is not available");
            }
            vector<const char*> argv;
            vector<size_t> lengths;
            argv.reserve(args.size());
            lengths.reserve(args.size());
            for (const auto& arg: args) {
                argv.push_back(arg.data());
                lengths.push_back(arg.size());
            }
            auto* reply = static_cast<::redisReply*>(
                    ::redisCommandArgv(context, static_cast<int>(argv.size()), argv.data(), lengths.data()));
            const redis_reply converted = convert_reply(reply);
            if (reply != nullptr) {
                ::freeReplyObject(reply);
            }
            return converted;
        }

    private:
        redis_endpoint endpoint_;
        redis_connect connection_;
    };

    class redis_connect_transport final : public redis_transport {
    public:
        explicit redis_connect_transport(redis_connect& connection) :
        connection_(&connection) {}

        NEFORCE_NODISCARD const redis_endpoint& endpoint() const noexcept override { return endpoint_; }

        bool connect(string& error) override {
            if (!connection_->connected()) {
                error = string(connection_->get_error());
                return false;
            }
            return true;
        }

        void disconnect() noexcept override {}

        NEFORCE_NODISCARD bool connected() const noexcept override { return connection_->connected(); }

        redis_reply execute(const vector<string>& args) override {
            auto* context = static_cast<::redisContext*>(connection_->native_handle());
            if (context == nullptr || args.empty()) {
                return transport_failure("Redis connection is not available");
            }
            vector<const char*> argv;
            vector<size_t> lengths;
            argv.reserve(args.size());
            lengths.reserve(args.size());
            for (const auto& arg: args) {
                argv.push_back(arg.data());
                lengths.push_back(arg.size());
            }
            auto* reply = static_cast<::redisReply*>(
                    ::redisCommandArgv(context, static_cast<int>(argv.size()), argv.data(), lengths.data()));
            const redis_reply converted = convert_reply(reply);
            if (reply != nullptr) {
                ::freeReplyObject(reply);
            }
            return converted;
        }

    private:
        redis_connect* connection_;
        redis_endpoint endpoint_;
    };

    redis_transport_factory default_transport_factory() {
        return [](const redis_endpoint& endpoint) -> shared_ptr<redis_transport> {
            return make_shared<hiredis_transport>(endpoint);
        };
    }
#else
    redis_transport_factory default_transport_factory() { return {}; }
#endif
} // namespace


redis_endpoint::redis_endpoint() = default;

redis_endpoint::redis_endpoint(string host, ports port, string password) :
host(move(host)),
port(port),
password(move(password)) {}

shared_ptr<redis_transport> redis_make_transport(const redis_endpoint& endpoint) {
    const auto factory = default_transport_factory();
    return factory ? factory(endpoint) : shared_ptr<redis_transport>{};
}

redis_reply redis_reply::make_status(string value) {
    redis_reply reply;
    reply.type = redis_reply_type::status;
    reply.text = move(value);
    return reply;
}

redis_reply redis_reply::make_error(string value) {
    redis_reply reply;
    reply.type = redis_reply_type::error;
    reply.text = move(value);
    return reply;
}

redis_reply redis_reply::make_transport_failure(string value) {
    redis_reply reply;
    reply.type = redis_reply_type::transport_error;
    reply.text = move(value);
    return reply;
}

redis_reply redis_reply::make_integer(const int64_t value) {
    redis_reply reply;
    reply.type = redis_reply_type::integer_value;
    reply.number = value;
    return reply;
}

redis_reply redis_reply::make_string(string value) {
    redis_reply reply;
    reply.type = redis_reply_type::string_value;
    reply.text = move(value);
    return reply;
}

redis_reply redis_reply::make_array(vector<redis_reply> value) {
    redis_reply reply;
    reply.type = redis_reply_type::array;
    for (auto& item: value) {
        reply.elements.push_back(make_shared<redis_reply>(move(item)));
    }
    return reply;
}

size_t redis_reply::element_count() const noexcept { return elements.size(); }

const redis_reply& redis_reply::element(size_t index) const noexcept {
    static const redis_reply empty_value{};
    return index < elements.size() && elements[index] ? *elements[index] : empty_value;
}

uint16_t redis_cluster_slot(const string_view key) noexcept {
    return static_cast<uint16_t>(crc16_xmodem(hash_tag(key)) & 0x3FFFU);
}

optional<redis_redirect> redis_parse_redirect(const string_view error_message) {
    const string_view message = trim_view(error_message);
    const size_t first_space = message.find(' ');
    if (first_space == string_view::npos) {
        return none;
    }
    const string_view kind = message.head(first_space);
    if (kind != "MOVED" && kind != "ASK") {
        return none;
    }
    const size_t second_space = message.find(' ', first_space + 1);
    if (second_space == string_view::npos) {
        return none;
    }
    uint32_t slot = 0;
    const string_view slot_text = message.view(first_space + 1, second_space - first_space - 1);
    if (slot_text.empty() || slot_text.size() > 5) {
        return none;
    }
    for (const char c: slot_text) {
        if (c < '0' || c > '9') {
            return none;
        }
        slot = slot * 10 + static_cast<uint32_t>(c - '0');
    }
    if (slot > 16383) {
        return none;
    }

    redis_redirect redirect;
    redirect.ask = kind == "ASK";
    redirect.slot = static_cast<uint16_t>(slot);
    if (!parse_host_port(trim_view(message.tail(second_space + 1)), redirect.endpoint)) {
        return none;
    }
    return redirect;
}

string redis_session_store::serialize_session(const http_session& session) {
    const http_session copy = session.clone();
    const auto snapshot = copy.data_snapshot();
    string output(serialization_magic, sizeof(serialization_magic));
    append_bytes(output, copy.create_time.to_RFC3339().view());
    append_bytes(output, copy.last_access.to_RFC3339().view());
    append_u64(output, static_cast<uint64_t>(copy.max_age.count()));
    append_u64(output, static_cast<uint64_t>(copy.max_lifetime.count()));
    output.push_back(copy.invalidated ? '1' : '0');
    output.push_back(copy.is_new ? '1' : '0');
    append_u32(output, static_cast<uint32_t>(snapshot.size()));
    for (const auto& pair: snapshot) {
        append_bytes(output, pair.first.view());
        append_bytes(output, pair.second.view());
    }
    return output;
}

optional<http_session> redis_session_store::deserialize_session(const string& id, const string_view payload) {
    // TODO: P2 provide backward-compatible deserialization/migration for older session payloads; adding
    // max_lifetime made legacy records malformed and they are currently dropped on load.
    if (payload.size() < sizeof(serialization_magic) ||
        payload.substr(0, sizeof(serialization_magic)) !=
                string_view(serialization_magic, sizeof(serialization_magic))) {
        return none;
    }
    binary_reader reader_data{payload.tail(sizeof(serialization_magic)), 0};
    string create_time;
    string last_access;
    uint64_t max_age = 0;
    uint64_t max_lifetime = 0;
    if (!reader_data.read_string(create_time) || !reader_data.read_string(last_access) ||
        !reader_data.read_u64(max_age) || !reader_data.read_u64(max_lifetime) ||
        reader_data.position + 2 > reader_data.data.size()) {
        return none;
    }
    const bool invalidated = reader_data.data[reader_data.position++] == '1';
    const bool is_new = reader_data.data[reader_data.position++] == '1';
    uint32_t data_count = 0;
    if (!reader_data.read_u32(data_count)) {
        return none;
    }

    http_session session;
    session.id = id;
    session.invalidated = invalidated;
    session.is_new = is_new;
    session.max_age = seconds{static_cast<int64_t>(max_age)};
    session.max_lifetime = seconds{static_cast<int64_t>(max_lifetime)};
    try {
        session.create_time = datetime::parse_RFC3339(create_time.view());
        session.last_access = datetime::parse_RFC3339(last_access.view());
    } catch (...) {
        return none;
    }

    for (uint32_t i = 0; i < data_count; ++i) {
        string key;
        string value;
        if (!reader_data.read_string(key) || !reader_data.read_string(value)) {
            return none;
        }
        session.data[move(key)] = move(value);
    }
    return session;
}

redis_session_store::redis_session_store(redis_endpoint seed, redis_session_options options,
                                         redis_transport_factory factory) :
redis_session_store(vector<redis_endpoint>{move(seed)}, move(options), move(factory)) {}

redis_session_store::redis_session_store(vector<redis_endpoint> seeds, redis_session_options options,
                                         redis_transport_factory factory) :
options_(move(options)),
factory_(move(factory)),
seeds_(move(seeds)) {
    if (!factory_) {
        factory_ = default_transport_factory();
    }
}

#ifdef NEFORCE_SUPPORT_HIREDIS
redis_session_store::redis_session_store(redis_connect& conn) {
    legacy_transport_ = make_shared<redis_connect_transport>(conn);
    options_.key_prefix = "session:";
}
#endif

redis_session_store::~redis_session_store() = default;

shared_ptr<redis_transport> redis_session_store::make_transport(const redis_endpoint& endpoint) const {
    if (!factory_) {
        return redis_make_transport(endpoint);
    }
    return factory_(endpoint);
}

shared_ptr<redis_transport> redis_session_store::transport_for(const redis_endpoint& endpoint) const {
    // TODO: P2 replace the recursive_mutex around every Redis command with a connection pool/per-thread transport
    // (and bounded command timeout/circuit breaker); correctness is fixed but all worker threads serialize on I/O.
    lock<recursive_mutex> command_lock(command_mutex_);
    // Cluster redirects and Sentinel master addresses do not carry credentials;
    // inherit the seed password so authenticated deployments keep working.
    redis_endpoint target = endpoint;
    if (target.password.empty() && !seeds_.empty()) {
        target.password = seeds_.front().password;
    }
    const string key = endpoint_key(target);
    shared_ptr<redis_transport> cached;
    {
        lock<mutex> lk(mutex_);
        const auto it = endpoint_cache_.find(key);
        if (it != endpoint_cache_.end()) {
            cached = it->second;
        }
    }
    if (cached) {
        if (cached->connected()) {
            return cached;
        }
        string error;
        if (cached->connect(error)) {
            return cached;
        }
        lock<mutex> lk(mutex_);
        const auto it = endpoint_cache_.find(key);
        if (it != endpoint_cache_.end() && it->second == cached) {
            endpoint_cache_.erase(it);
        }
    }

    auto transport = make_transport(target);
    if (!transport) {
        return {};
    }
    string error;
    if (!transport->connect(error)) {
        return {};
    }

    lock<mutex> lk(mutex_);
    const auto it = endpoint_cache_.find(key);
    if (it != endpoint_cache_.end()) {
        return it->second;
    }
    endpoint_cache_[key] = transport;
    return transport;
}

redis_reply redis_session_store::execute_on(const redis_endpoint& endpoint, const vector<string>& args) const {
    lock<recursive_mutex> command_lock(command_mutex_);
    const auto transport = transport_for(endpoint);
    if (!transport) {
        return transport_failure("Unable to connect Redis endpoint " + endpoint_key(endpoint));
    }
    redis_reply reply = transport->execute(args);
    if (reply.is_transport_failure()) {
        transport->disconnect();
        string error;
        if (transport->connect(error)) {
            reply = transport->execute(args);
        }
    }
    return reply;
}

shared_ptr<redis_transport> redis_session_store::sentinel_connection() const {
    lock<recursive_mutex> command_lock(command_mutex_);
    {
        lock<mutex> lk(mutex_);
        if (sentinel_transport_ && sentinel_transport_->connected()) {
            return sentinel_transport_;
        }
    }
    if (seeds_.empty()) {
        return {};
    }
    const size_t attempts = seeds_.size();
    for (size_t i = 0; i < attempts; ++i) {
        redis_endpoint seed;
        {
            lock<mutex> lk(mutex_);
            seed = seeds_[(round_robin_ + i) % seeds_.size()];
        }
        const auto transport = transport_for(seed);
        if (transport) {
            {
                lock<mutex> lk(mutex_);
                sentinel_transport_ = transport;
            }
            return transport;
        }
    }
    return {};
}

shared_ptr<redis_transport> redis_session_store::master_connection() const {
    lock<recursive_mutex> command_lock(command_mutex_);
    {
        lock<mutex> lk(mutex_);
        if (master_transport_ && master_transport_->connected()) {
            return master_transport_;
        }
    }

    const auto sentinel = sentinel_connection();
    if (!sentinel) {
        return {};
    }
    const redis_reply reply = sentinel->execute({"SENTINEL", "get-master-addr-by-name", options_.sentinel_master});
    if (reply.type != redis_reply_type::array || reply.element_count() < 2) {
        return {};
    }
    const redis_reply& host_reply = reply.element(0);
    const redis_reply& port_reply = reply.element(1);
    redis_endpoint endpoint;
    if (host_reply.type == redis_reply_type::string_value || host_reply.type == redis_reply_type::status) {
        endpoint.host = host_reply.text;
    } else {
        return {};
    }
    if (port_reply.type == redis_reply_type::integer_value) {
        endpoint.port = ports(port_reply.number);
    } else if (port_reply.type == redis_reply_type::string_value) {
        if (!parse_port(port_reply.text.view(), endpoint.port)) {
            return {};
        }
    } else {
        return {};
    }

    auto transport = transport_for(endpoint);
    if (!transport) {
        return {};
    }
    lock<mutex> lk(mutex_);
    master_transport_ = transport;
    return transport;
}

bool redis_session_store::refresh_cluster_topology() const {
    lock<recursive_mutex> command_lock(command_mutex_);
    if (seeds_.empty()) {
        return false;
    }
    for (size_t attempt = 0; attempt < seeds_.size(); ++attempt) {
        size_t index = 0;
        {
            lock<mutex> lk(mutex_);
            index = round_robin_++ % seeds_.size();
        }
        const redis_reply reply = execute_on(seeds_[index], {"CLUSTER", "SLOTS"});
        if (reply.type != redis_reply_type::array || reply.element_count() == 0) {
            continue;
        }

        flat_unordered_map<uint16_t, shared_ptr<redis_transport>> new_slots;
        vector<redis_endpoint> new_masters;
        for (size_t range_index = 0; range_index < reply.element_count(); ++range_index) {
            const redis_reply& range = reply.element(range_index);
            if (range.type != redis_reply_type::array || range.element_count() < 3) {
                continue;
            }
            const redis_reply& start = range.element(0);
            const redis_reply& end = range.element(1);
            const redis_reply& node = range.element(2);
            if (start.type != redis_reply_type::integer_value || end.type != redis_reply_type::integer_value ||
                node.type != redis_reply_type::array || node.element_count() < 2) {
                continue;
            }
            redis_endpoint endpoint;
            const redis_reply& host = node.element(0);
            const redis_reply& port = node.element(1);
            if (host.type != redis_reply_type::string_value && host.type != redis_reply_type::status) {
                continue;
            }
            endpoint.host = host.text;
            if (endpoint.host.empty() && !seeds_.empty()) {
                endpoint.host = seeds_.front().host;
            }
            if (endpoint.host.empty()) {
                continue;
            }
            if (port.type == redis_reply_type::integer_value) {
                endpoint.port = ports(port.number);
            } else if (port.type == redis_reply_type::string_value && !parse_port(port.text.view(), endpoint.port)) {
                continue;
            } else {
                continue;
            }
            auto transport = transport_for(endpoint);
            if (!transport) {
                continue;
            }
            const int64_t first = start.number < 0 ? 0 : start.number;
            const int64_t last = end.number > 16383 ? 16383 : end.number;
            bool duplicate = false;
            for (const auto& master: new_masters) {
                if (master.host == endpoint.host && master.port == endpoint.port) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                new_masters.push_back(endpoint);
            }
            for (int64_t slot = first; slot <= last; ++slot) {
                new_slots[static_cast<uint16_t>(slot)] = transport;
            }
        }

        if (!new_slots.empty()) {
            lock<mutex> lk(mutex_);
            slot_cache_ = move(new_slots);
            masters_ = move(new_masters);
            return true;
        }
    }
    return false;
}

shared_ptr<redis_transport> redis_session_store::route_for(const string_view key, uint16_t& slot) const {
    if (legacy_transport_) {
        slot = 0;
        return legacy_transport_;
    }
    if (is_sentinel()) {
        slot = 0;
        return master_connection();
    }

    slot = redis_cluster_slot(key);
    {
        lock<mutex> lk(mutex_);
        const auto it = slot_cache_.find(slot);
        if (it != slot_cache_.end()) {
            return it->second;
        }
    }
    static_cast<void>(refresh_cluster_topology());
    {
        lock<mutex> lk(mutex_);
        const auto it = slot_cache_.find(slot);
        if (it != slot_cache_.end()) {
            return it->second;
        }
    }

    if (seeds_.empty()) {
        return {};
    }
    redis_endpoint seed;
    {
        lock<mutex> lk(mutex_);
        seed = seeds_[round_robin_++ % seeds_.size()];
    }
    const auto fallback = transport_for(seed);
    if (fallback) {
        // Cache the seed guess; a later MOVED reply overwrites it.
        lock<mutex> lk(mutex_);
        slot_cache_[slot] = fallback;
    }
    return fallback;
}

redis_reply redis_session_store::execute_any(const vector<string>& args) const {
    lock<recursive_mutex> command_lock(command_mutex_);
    if (legacy_transport_) {
        return legacy_transport_->execute(args);
    }
    if (is_sentinel()) {
        const auto sentinel = sentinel_connection();
        return sentinel ? sentinel->execute(args) : transport_failure("Redis Sentinel is unavailable");
    }
    if (seeds_.empty()) {
        return transport_failure("Redis seed list is empty");
    }
    redis_endpoint seed;
    {
        lock<mutex> lk(mutex_);
        seed = seeds_[round_robin_++ % seeds_.size()];
    }
    return execute_on(seed, args);
}

redis_reply redis_session_store::execute_key(const string_view key, const vector<string>& args) const {
    lock<recursive_mutex> command_lock(command_mutex_);
    if (legacy_transport_) {
        redis_reply reply = legacy_transport_->execute(args);
        if (reply.is_transport_failure()) {
            string error;
            if (legacy_transport_->connect(error)) {
                reply = legacy_transport_->execute(args);
            }
        }
        return reply;
    }

    if (is_sentinel()) {
        for (size_t attempt = 0; attempt <= options_.max_redirects; ++attempt) {
            const auto transport = master_connection();
            if (!transport) {
                return transport_failure("Redis Sentinel master is unavailable");
            }
            redis_reply reply = transport->execute(args);
            if (!reply.is_transport_failure()) {
                const bool failover_error =
                        reply.is_error() && (reply.text.starts_with("READONLY") ||
                                             reply.text.starts_with("MASTERDOWN") || reply.text.starts_with("LOADING"));
                if (!failover_error) {
                    return reply;
                }
            }
            lock<mutex> lk(mutex_);
            master_transport_.reset();
        }
        return transport_failure("Redis Sentinel master is unavailable");
    }

    uint16_t slot = 0;
    auto transport = route_for(key, slot);
    if (!transport) {
        return transport_failure("Redis Cluster node is unavailable");
    }

    for (size_t attempt = 0; attempt <= options_.max_redirects; ++attempt) {
        if (!transport) {
            return transport_failure("Redis Cluster route is unavailable");
        }
        if (!transport->connected()) {
            string error;
            if (!transport->connect(error)) {
                static_cast<void>(refresh_cluster_topology());
                transport = route_for(key, slot);
                continue;
            }
        }
        redis_reply reply = transport->execute(args);
        if (!reply.is_error() && !reply.is_transport_failure()) {
            return reply;
        }
        if (reply.is_transport_failure()) {
            static_cast<void>(refresh_cluster_topology());
            transport = route_for(key, slot);
            continue;
        }
        const auto redirect = redis_parse_redirect(reply.text.view());
        if (!redirect) {
            return reply;
        }
        auto next = transport_for(redirect->endpoint);
        if (!next) {
            return transport_failure("Redis redirect target is unavailable");
        }
        if (redirect->ask) {
            next->execute({"ASKING"});
            reply = next->execute(args);
            if (!reply.is_error() && !reply.is_transport_failure()) {
                return reply;
            }
            if (!reply.is_error()) {
                return reply;
            }
            const auto second = redis_parse_redirect(reply.text.view());
            if (!second) {
                return reply;
            }
            auto resolved = transport_for(second->endpoint);
            if (!resolved) {
                return transport_failure("Redis redirect target is unavailable");
            }
            if (second->ask) {
                resolved->execute({"ASKING"});
            }
            {
                lock<mutex> lk(mutex_);
                slot_cache_[second->slot] = resolved;
            }
            transport = resolved;
            continue;
        }
        {
            lock<mutex> lk(mutex_);
            slot_cache_[redirect->slot] = next;
        }
        transport = next;
    }
    return transport_failure("Redis Cluster redirect limit exceeded");
}

optional<http_session> redis_session_store::load(const string& id) {
    const string key = options_.key_prefix + id;
    const redis_reply reply = execute_key(key.view(), {"GET", key});
    if (reply.type == redis_reply_type::transport_error || reply.type == redis_reply_type::error ||
        reply.type == redis_reply_type::nil) {
        // A nil reply is also what some transports return when they cannot reach the backend;
        // distinguish a real miss (nil integer/status is not used by GET) only when no error was reported.
        // Hiredis GET reports a miss as nil without error, while transport failures carry transport_error/error.
        if (reply.type == redis_reply_type::nil && reply.text.empty()) {
            return none;
        }
        const string message =
                string("Redis session load failed: ") + (reply.text.empty() ? string("backend error") : reply.text);
        NEFORCE_THROW_EXCEPTION(session_store_exception(message.data()));
    }
    if (reply.type != redis_reply_type::string_value) {
        return none;
    }
    auto session = deserialize_session(id, reply.text.view());
    if (!session) {
        static_cast<void>(execute_key(key.view(), {"DEL", key}));
        emit_event(session_event_type::invalidated, id, "malformed payload");
        return none;
    }
    if (session->invalidated) {
        static_cast<void>(execute_key(key.view(), {"DEL", key}));
        emit_event(session_event_type::invalidated, id, "invalidated");
        return none;
    }
    if (session->expired()) {
        static_cast<void>(execute_key(key.view(), {"DEL", key}));
        emit_event(session_event_type::expired, id, "expired");
        return none;
    }
    const int64_t ttl = session->max_age.count() > 0 ? session->max_age.count() : 1800;
    static_cast<void>(execute_key(key.view(), {"EXPIRE", key, to_string(ttl)}));
    emit_event(session_event_type::loaded, id);
    return session;
}

void redis_session_store::save(const http_session& session) {
    const string key = options_.key_prefix + session.session_id();
    const string id = session.session_id();
    const int64_t ttl = session.max_age.count() > 0 ? session.max_age.count() : 1800;
    const redis_reply reply = execute_key(key.view(), {"SETEX", key, to_string(ttl), serialize_session(session)});
    if (reply.type == redis_reply_type::transport_error || reply.type == redis_reply_type::error ||
        reply.type == redis_reply_type::nil) {
        const string reason = reply.text.empty() ? string("backend error or timeout") : reply.text;
        try {
            emit_event(session_event_type::save_failed, id, reason);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        const string message = string("Redis session save failed: ") + reason;
        NEFORCE_THROW_EXCEPTION(session_store_exception(message.data()));
    }
    emit_event(session_event_type::saved, id);
}

void redis_session_store::remove(const string& id) {
    const string key = options_.key_prefix + id;
    const redis_reply reply = execute_key(key.view(), {"DEL", key});
    if (reply.type != redis_reply_type::transport_error && reply.type != redis_reply_type::error &&
        reply.type != redis_reply_type::nil) {
        emit_event(session_event_type::removed, id);
    }
}

string redis_session_store::regenerate(const string& old_id, http_session& session) {
    if (old_id.empty()) {
        return {};
    }
    lock<recursive_mutex> command_lock(command_mutex_);
    const string old_key = options_.key_prefix + old_id;
    // Do not rotate a session that does not exist (or whose id does not match the caller's view).
    const redis_reply exists_reply = execute_key(old_key.view(), {"EXISTS", old_key});
    if (exists_reply.type != redis_reply_type::integer_value || exists_reply.number <= 0) {
        return {};
    }
    string new_id = http_session::generate_id();
    string new_key = options_.key_prefix + new_id;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const redis_reply collision = execute_key(new_key.view(), {"EXISTS", new_key});
        if (collision.type == redis_reply_type::integer_value && collision.number == 0) {
            break;
        }
        new_id = http_session::generate_id();
        new_key = options_.key_prefix + new_id;
    }

    http_session rotated = session.clone();
    rotated.id = new_id;
    rotated.is_new = true;
    rotated.invalidated = false;
    rotated.last_access = datetime::now();
    const int64_t ttl = rotated.max_age.count() > 0 ? rotated.max_age.count() : 1800;
    const redis_reply saved =
            execute_key(new_key.view(), {"SETEX", new_key, to_string(ttl), serialize_session(rotated)});
    if (saved.type == redis_reply_type::error || saved.type == redis_reply_type::transport_error ||
        saved.type == redis_reply_type::nil) {
        return {};
    }
    const redis_reply removed = execute_key(old_key.view(), {"DEL", old_key});
    if (removed.type == redis_reply_type::error || removed.type == redis_reply_type::transport_error ||
        removed.type == redis_reply_type::nil) {
        // Roll back the new key so that the old id stays the only valid record.
        static_cast<void>(execute_key(new_key.view(), {"DEL", new_key}));
        return {};
    }
    session.id = new_id;
    session.is_new = true;
    session.last_access = rotated.last_access;
    emit_event(session_event_type::removed, old_id, "rotated");
    emit_event(session_event_type::created, new_id, "rotated");
    return new_id;
}

bool redis_session_store::exists(const string& id) const {
    const string key = options_.key_prefix + id;
    const redis_reply reply = execute_key(key.view(), {"EXISTS", key});
    return reply.type == redis_reply_type::integer_value && reply.number > 0;
}

vector<shared_ptr<redis_transport>> redis_session_store::scan_targets() const {
    if (legacy_transport_) {
        return {legacy_transport_};
    }
    if (is_sentinel()) {
        const auto master = master_connection();
        return master ? vector<shared_ptr<redis_transport>>{master} : vector<shared_ptr<redis_transport>>{};
    }
    bool need_refresh = false;
    {
        lock<mutex> lk(mutex_);
        need_refresh = masters_.empty();
    }
    if (need_refresh) {
        static_cast<void>(refresh_cluster_topology());
    }
    vector<redis_endpoint> master_endpoints;
    {
        lock<mutex> lk(mutex_);
        master_endpoints = masters_;
    }
    vector<shared_ptr<redis_transport>> targets;
    for (const auto& endpoint: master_endpoints) {
        const auto transport = transport_for(endpoint);
        if (transport) {
            targets.push_back(transport);
        }
    }
    if (targets.empty()) {
        for (const auto& seed: seeds_) {
            const auto transport = transport_for(seed);
            if (transport) {
                targets.push_back(transport);
            }
        }
    }
    return targets;
}

vector<string> redis_session_store::scan_keys(const shared_ptr<redis_transport>& transport,
                                              const string_view match) const {
    lock<recursive_mutex> command_lock(command_mutex_);
    vector<string> keys;
    if (!transport) {
        return keys;
    }
    string cursor = "0";
    do {
        const redis_reply reply = transport->execute(
                {"SCAN", cursor, "MATCH", string(match.data(), match.size()), "COUNT", to_string(options_.scan_count)});
        if (reply.type != redis_reply_type::array || reply.element_count() < 2) {
            break;
        }
        const redis_reply& next_cursor = reply.element(0);
        if (next_cursor.type == redis_reply_type::string_value || next_cursor.type == redis_reply_type::status) {
            cursor = next_cursor.text;
        } else {
            break;
        }
        const redis_reply& batch = reply.element(1);
        if (batch.type == redis_reply_type::array) {
            for (size_t item_index = 0; item_index < batch.element_count(); ++item_index) {
                const redis_reply& item = batch.element(item_index);
                if (item.type == redis_reply_type::string_value || item.type == redis_reply_type::status) {
                    keys.push_back(item.text);
                }
            }
        }
    } while (cursor != "0");
    return keys;
}

size_t redis_session_store::count() const {
    const string match = escape_glob(options_.key_prefix.view()) + "*";
    size_t total = 0;
    for (const auto& transport: scan_targets()) {
        total += scan_keys(transport, match.view()).size();
    }
    return total;
}

void redis_session_store::cleanup() {
    const string match = escape_glob(options_.key_prefix.view()) + "*";
    for (const auto& transport: scan_targets()) {
        for (const auto& key: scan_keys(transport, match.view())) {
            const redis_reply value = execute_key(key.view(), {"GET", key});
            if (value.type != redis_reply_type::string_value) {
                continue;
            }
            const string id =
                    key.starts_with(options_.key_prefix.view())
                            ? string(key.view(options_.key_prefix.size(), key.size() - options_.key_prefix.size()))
                            : key;
            const auto session = deserialize_session(id, value.text.view());
            if (!session) {
                static_cast<void>(execute_key(key.view(), {"DEL", key}));
                emit_event(session_event_type::invalidated, id, "malformed payload");
            } else if (session->invalidated) {
                static_cast<void>(execute_key(key.view(), {"DEL", key}));
                emit_event(session_event_type::invalidated, id, "invalidated");
            } else if (session->expired()) {
                static_cast<void>(execute_key(key.view(), {"DEL", key}));
                emit_event(session_event_type::expired, id, "expired");
            }
        }
    }
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
