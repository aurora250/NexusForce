#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/network/smtp/smtp_relay.hpp>
#include <NeForce/network/smtp/smtp_transport_policy.hpp>
#include <NeForce/network/util/ip_address.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_SMTP__

namespace {
    constexpr string_view relay_hops_header = "X-NeForce-Relay-Hops";
    constexpr auto max_error_length = 1_KB;

    NEFORCE_NODISCARD string truncate_text(const string& text) {
        if (text.size() <= max_error_length.bytes()) {
            return text;
        }
        return text.head(max_error_length.bytes());
    }

    NEFORCE_NODISCARD int extract_smtp_status(const string& error) {
        for (size_t i = 0; i + 3 <= error.size(); ++i) {
            const char first = error[i];
            const char second = error[i + 1];
            const char third = error[i + 2];
            if (first < '0' || first > '9' || second < '0' || second > '9' || third < '0' || third > '9') {
                continue;
            }
            const int code = (first - '0') * 100 + (second - '0') * 10 + (third - '0');
            if (code >= 400 && code <= 599) {
                return code;
            }
        }
        return 0;
    }

    NEFORCE_NODISCARD bool is_permanent_error(const string& error) {
        const int status = extract_smtp_status(error);
        if (status >= 500 && status <= 599) {
            return true;
        }
        return error.find("hop limit") != string::npos || error.find("no MX record") != string::npos ||
               error.find("recipient without domain") != string::npos ||
               error.find("empty envelope sender") != string::npos || error.find("no recipients") != string::npos;
    }

    void append_recipients(vector<string>& output, const smtp_message& message) {
        output.insert(output.end(), message.to.begin(), message.to.end());
        output.insert(output.end(), message.cc.begin(), message.cc.end());
        output.insert(output.end(), message.bcc.begin(), message.bcc.end());
    }

    NEFORCE_NODISCARD string domain_of(const string& address) {
        const size_t at = address.find_last_of('@');
        string domain = at == string::npos ? address : address.substr(at + 1);
        return domain.trim().lowercase();
    }

    NEFORCE_NODISCARD uint32_t relay_hops(const smtp_message& message) {
        for (const auto& header: message.extra_headers) {
            if (header.first.compare_ignore_case(relay_hops_header) != 0) {
                continue;
            }
            size_t index = 0;
            try {
                const uint32_t value = to_uint32(header.second.view(), &index);
                if (index == header.second.size()) {
                    return value;
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // Malformed hop counter is treated as absent.
            }
            return 0;
        }
        return 0;
    }

    void set_relay_hops(smtp_message& message, const uint32_t hops) {
        const string value = to_string(static_cast<int64_t>(hops));
        for (auto& header: message.extra_headers) {
            if (header.first.compare_ignore_case(relay_hops_header) == 0) {
                header.second = value;
                return;
            }
        }
        message.extra_headers[relay_hops_header] = value;
    }

    struct mx_host {
        uint32_t priority;
        string host;
    };

    NEFORCE_NODISCARD vector<mx_host> parse_mx_records(const vector<string>& records) {
        vector<mx_host> hosts;
        hosts.reserve(records.size());
        for (const auto& record: records) {
            if (record.trim().empty()) {
                continue;
            }
            string trimmed = record;
            trimmed.trim_left();
            uint32_t priority = 0;
            string host = trimmed;
            const size_t space = trimmed.find(' ');
            if (space != string::npos) {
                const string_view priority_text = trimmed.view().head(space);
                size_t index = 0;
                try {
                    priority = to_uint32(priority_text, &index);
                } catch (...) {
                    priority = 0;
                }
                if (index != priority_text.size()) {
                    priority = 0;
                }
                host = trimmed.tail(space + 1).trim();
            }
            while (!host.empty() && host.back() == '.') {
                host.pop_back();
            }
            if (host.empty()) {
                // RFC 7505 null MX: the domain does not accept mail.
                continue;
            }
            mx_host entry;
            entry.priority = priority;
            entry.host = move(host);
            hosts.push_back(move(entry));
        }
        sort(hosts.begin(), hosts.end(), [](const mx_host& lhs, const mx_host& rhs) {
            if (lhs.priority != rhs.priority) {
                return lhs.priority < rhs.priority;
            }
            return lhs.host < rhs.host;
        });
        return hosts;
    }

    NEFORCE_NODISCARD size_t recipient_count(const smtp_message& message) {
        return message.to.size() + message.cc.size() + message.bcc.size();
    }

    struct recipient_group {
        vector<string> to;
        vector<string> cc;
        vector<string> bcc;
    };
} // namespace


class smtp_relay::domain_guard {
private:
    smtp_relay* relay_;
    string domain_;
    bool acquired_;

public:
    domain_guard(smtp_relay& relay, string domain) :
    relay_(&relay),
    domain_(move(domain)),
    acquired_(relay.acquire_domain(domain_)) {}
    ~domain_guard() {
        if (acquired_) {
            relay_->release_domain(domain_);
        }
    }
    domain_guard(const domain_guard&) = delete;
    domain_guard& operator=(const domain_guard&) = delete;
    NEFORCE_NODISCARD bool acquired() const noexcept { return acquired_; }
};

smtp_relay::smtp_relay() = default;

smtp_relay::smtp_relay(config cfg) { set_config(move(cfg)); }

void smtp_relay::set_config(config cfg) {
    if (cfg.hostname.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP relay hostname is empty"));
    }
    if (cfg.max_hops == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP relay max_hops must be positive"));
    }
    if (!cfg.port) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP relay port is invalid"));
    }
    if (cfg.auth != auth_method::none && cfg.username.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP relay authentication requires a username"));
    }
    if (cfg.retry_lease.count() <= 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("SMTP relay retry_lease must be positive"));
    }

    unique_ptr<ssl_context> context;
    if (cfg.mode != tls_mode::none && cfg.tls_context == nullptr) {
        context = make_unique<ssl_context>(ssl_method::tls_client);
        if (!cfg.ca_file.empty() || !cfg.ca_path.empty()) {
            if (!context->load_verify_locations(cfg.ca_file, cfg.ca_path)) {
                NEFORCE_THROW_EXCEPTION(ssl_exception("Failed to load SMTP relay CA locations"));
            }
        }
        if (!cfg.verify_peer) {
            context->set_verify_mode(ssl_verify::none);
        }
    }
    config_ = move(cfg);
    ssl_context_ = move(context);
}

const smtp_relay::config& smtp_relay::get_config() const noexcept { return config_; }

bool smtp_relay::send_to_host(const smtp_message& message, const string& host, const bool authenticate, string& error) {
    if (host.empty()) {
        error = "empty SMTP host";
        return false;
    }

    vector<string> addresses;
    const auto literal = ip_address::parse(host, config_.port);
    if (literal) {
        addresses.push_back(host);
    } else {
        if (config_.dns == nullptr) {
            error = "DNS resolver required to resolve " + host;
            return false;
        }
        try {
            addresses = config_.dns->resolve_a(host.view());
        } catch (const exception& e) {
            error = "DNS lookup failed for " + host + ": " + e.what();
            return false;
        } catch (...) {
            error = "DNS lookup failed for " + host;
            return false;
        }
    }
    if (addresses.empty()) {
        error = "no address resolved for " + host;
        return false;
    }

    const string sni_hostname = literal ? string() : host;
    const ssl_context* context = config_.tls_context != nullptr ? config_.tls_context : ssl_context_.get();
    string last_error;
    for (const auto& address_text: addresses) {
        const auto endpoint = ip_address::parse(address_text, config_.port);
        if (!endpoint) {
            continue;
        }
        smtp_client client;
        try {
            client.connect(*endpoint, config_.hostname, config_.mode, context, sni_hostname);
            client.set_send_timeout(config_.timeout);
            client.set_receive_timeout(config_.timeout);
            if (authenticate && config_.auth != auth_method::none) {
                client.authenticate(config_.username, config_.password, config_.auth);
            }
            client.send(message);
            try {
                client.disconnect();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // The message was accepted; failing QUIT must not turn delivery into a failure.
            }
            return true;
        } catch (const exception& e) {
            last_error = host + " (" + address_text + "): " + e.what();
        } catch (...) {
            last_error = host + " (" + address_text + "): unknown SMTP error";
        }
    }

    error = last_error.empty() ? "no usable address for " + host : last_error;
    return false;
}

bool smtp_relay::send_relay(const smtp_message& message, const string& host, const uint32_t hops, string& error) {
    if (host.empty()) {
        error = "empty relay host";
        return false;
    }
    if (hops >= config_.max_hops) {
        error = "SMTP relay hop limit reached";
        return false;
    }
    smtp_message forwarded = message;
    set_relay_hops(forwarded, hops + 1);
    const bool authenticate = !config_.smarthost.empty() && host == config_.smarthost;
    return send_to_host(forwarded, host, authenticate, error);
}

bool smtp_relay::deliver_mx(const smtp_message& message, string& error, optional<smtp_message>& failed_message) {
    if (config_.dns == nullptr) {
        error = "DNS resolver required for MX delivery";
        return false;
    }

    map<string, recipient_group> groups;
    const auto group_list = [&groups](const vector<string>& recipients, const int category) {
        for (const auto& address: recipients) {
            recipient_group& group = groups[domain_of(address)];
            if (category == 0) {
                group.to.push_back(address);
            } else if (category == 1) {
                group.cc.push_back(address);
            } else {
                group.bcc.push_back(address);
            }
        }
    };
    group_list(message.to, 0);
    group_list(message.cc, 1);
    group_list(message.bcc, 2);

    smtp_message failed;
    failed.from = message.from;
    failed.subject = message.subject;
    failed.body = message.body;
    failed.raw_content = message.raw_content;
    failed.is_html = message.is_html;
    failed.extra_headers = message.extra_headers;

    for (const auto& item: groups) {
        const string& domain = item.first;
        const recipient_group& group = item.second;

        const domain_guard guard(*this, domain);
        bool delivered = false;
        string domain_error;
        if (!guard.acquired()) {
            domain_error = "domain concurrency limit reached for " + domain;
        } else if (domain.empty()) {
            domain_error = "recipient without domain";
        } else {
            smtp_message part = message;
            part.to = group.to;
            part.cc = group.cc;
            part.bcc = group.bcc;
            // smtp_client::send() requires a non-empty To envelope;
            // promote Cc/Bcc when a domain has no direct To recipients.
            if (part.to.empty()) {
                if (!part.cc.empty()) {
                    part.to = move(part.cc);
                    part.cc.clear();
                } else {
                    part.to = move(part.bcc);
                    part.bcc.clear();
                }
            }

            try {
                vector<mx_host> hosts = parse_mx_records(config_.dns->resolve_mx(domain.view()));
                if (config_.mta_sts != nullptr && !hosts.empty()) {
                    const mta_sts_result sts = config_.mta_sts->fetch(domain.view());
                    if (!sts.is_ok() && config_.require_mta_sts) {
                        domain_error = "MTA-STS policy unavailable for " + domain + ": " + sts.reason;
                        hosts.clear();
                    } else if (sts.is_ok() && sts.policy.mode == mta_sts_mode::enforce) {
                        vector<mx_host> permitted;
                        for (const auto& host: hosts) {
                            if (permits(sts.policy, host.host.view())) {
                                permitted.push_back(host);
                            }
                        }
                        if (permitted.empty()) {
                            domain_error = "MTA-STS policy permits no MX for " + domain;
                        }
                        hosts = move(permitted);
                    }
                }
                if (hosts.empty()) {
                    if (domain_error.empty()) {
                        domain_error = "no MX record for " + domain;
                    }
                } else {
                    string last_error;
                    size_t cursor = 0;
                    while (cursor < hosts.size() && !delivered) {
                        size_t tier_end = cursor;
                        while (tier_end < hosts.size() && hosts[tier_end].priority == hosts[cursor].priority) {
                            ++tier_end;
                        }
                        const size_t tier_size = tier_end - cursor;
                        const size_t start = next_rotation(domain, tier_size);
                        for (size_t attempt = 0; attempt < tier_size; ++attempt) {
                            const size_t index = cursor + ((start + attempt) % tier_size);
                            string send_error;
                            if (send_to_host(part, hosts[index].host, false, send_error)) {
                                delivered = true;
                                break;
                            }
                            if (last_error.empty()) {
                                last_error = move(send_error);
                            }
                        }
                        cursor = tier_end;
                    }
                    if (!delivered) {
                        domain_error = "MX delivery failed for " + domain + ": " + last_error;
                    }
                }
            } catch (const exception& e) {
                domain_error = "MX lookup failed for " + domain + ": " + e.what();
            } catch (...) {
                domain_error = "MX lookup failed for " + domain;
            }
        }

        if (delivered) {
            continue;
        }
        if (error.empty()) {
            error = domain_error;
        } else if (!domain_error.empty()) {
            error += "; ";
            error += domain_error;
        }
        failed.to.insert(failed.to.end(), group.to.begin(), group.to.end());
        failed.cc.insert(failed.cc.end(), group.cc.begin(), group.cc.end());
        failed.bcc.insert(failed.bcc.end(), group.bcc.begin(), group.bcc.end());
    }

    if (failed.to.empty() && failed.cc.empty() && failed.bcc.empty()) {
        return true;
    }
    failed_message = move(failed);
    if (error.empty()) {
        error = "MX delivery failed";
    }
    return false;
}

bool smtp_relay::route_message(const smtp_message& message, const string& next_hop, string& error,
                               optional<smtp_message>& failed_message) {
    const uint32_t hops = relay_hops(message);
    if (hops >= config_.max_hops) {
        error = "SMTP relay hop limit reached";
        return false;
    }
    if (!next_hop.empty()) {
        if (send_relay(message, next_hop, hops, error)) {
            return true;
        }
        if (!config_.smarthost.empty() && config_.smarthost != next_hop && hops + 1 < config_.max_hops) {
            string fallback_error;
            if (send_relay(message, config_.smarthost, hops + 1, fallback_error)) {
                return true;
            }
            error += "; smarthost fallback failed: ";
            error += fallback_error;
        }
        return false;
    }
    if (!config_.smarthost.empty()) {
        return send_relay(message, config_.smarthost, hops, error);
    }
    return deliver_mx(message, error, failed_message);
}

void smtp_relay::enqueue_failure(const smtp_message& message, const string& next_hop, const string& error) {
    if (config_.queue == nullptr) {
        return;
    }
    try {
        const string id = config_.queue->enqueue(message, next_hop);
        if (id.empty()) {
            return;
        }
        const seconds delay = config_.queue->get_config().retry_interval;
        config_.queue->mark_attempt(id, truncate_text(error), system_clock::now() + delay);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Queue persistence errors must not mask the original delivery failure.
    }
}

size_t smtp_relay::next_rotation(const string& domain, const size_t count) {
    if (count == 0) {
        return 0;
    }
    unique_lock<mutex> guard(rotation_mutex_);
    uint32_t& value = rotations_[domain];
    const auto start = static_cast<size_t>(value % count);
    ++value;
    return start;
}

bool smtp_relay::acquire_domain(const string& domain) {
    if (config_.max_per_domain == 0) {
        return true;
    }
    lock<mutex> guard(domain_mutex_);
    size_t& active = active_domains_[domain];
    if (active >= config_.max_per_domain) {
        return false;
    }
    ++active;
    return true;
}

void smtp_relay::release_domain(const string& domain) noexcept {
    lock<mutex> guard(domain_mutex_);
    const auto position = active_domains_.find(domain);
    if (position == active_domains_.end()) {
        return;
    }
    if (position->second > 1) {
        --position->second;
    } else {
        active_domains_.erase(position);
    }
}

void smtp_relay::enqueue_bounce_and_remove(const smtp_queue::entry& stored, const string& error) {
    if (config_.queue == nullptr) {
        return;
    }
    try {
        // An empty id means the original envelope has no sender, so the DSN cannot be routed.
        // Removing the exhausted entry in either case prevents an endless retry loop.
        config_.queue->enqueue_bounce(stored.message, truncate_text(error), extract_smtp_status(error));
        config_.queue->remove(stored.id);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Keep the exhausted entry if the bounce cannot be persisted.
    }
}

smtp_relay::delivery_result smtp_relay::deliver_with_result(const smtp_message& message) {
    delivery_result result;
    if (message.from.empty() || recipient_count(message) == 0) {
        result.status = delivery_status::permfail;
        result.error = message.from.empty() ? "empty envelope sender" : "no recipients";
        append_recipients(result.failed_recipients, message);
        return result;
    }

    string error;
    optional<smtp_message> failed_message;
    bool delivered = false;
    try {
        delivered = route_message(message, "", error, failed_message);
    } catch (const exception& e) {
        error = e.what();
    } catch (...) {
        error = "unknown SMTP relay error";
    }
    if (delivered) {
        return result;
    }

    const smtp_message& pending = failed_message.has_value() ? *failed_message : message;
    enqueue_failure(pending, config_.smarthost.empty() ? "" : config_.smarthost, error);

    if (failed_message.has_value()) {
        append_recipients(result.failed_recipients, *failed_message);
        const size_t total = recipient_count(message);
        const size_t failed = recipient_count(*failed_message);
        if (failed < total) {
            result.status = delivery_status::partial;
        } else {
            result.status = is_permanent_error(error) ? delivery_status::permfail : delivery_status::tempfail;
        }
    } else {
        append_recipients(result.failed_recipients, message);
        result.status = is_permanent_error(error) ? delivery_status::permfail : delivery_status::tempfail;
    }
    result.error = error;
    return result;
}

bool smtp_relay::deliver(const smtp_message& message) { return deliver_with_result(message).succeeded(); }

size_t smtp_relay::retry_due(const size_t limit) { return retry_due_impl(limit, true); }

size_t smtp_relay::retry_once() { return retry_due_impl(0, false); }

size_t smtp_relay::retry_due_impl(const size_t limit, const bool bounce_on_exhaustion) {
    if (config_.queue == nullptr) {
        return 0;
    }

    const auto now = system_clock::now();
    vector<smtp_queue::entry> entries;
    try {
        entries = config_.queue->due(now, limit);
    } catch (...) {
        return 0;
    }

    const smtp_queue::config queue_config = config_.queue->get_config();
    size_t retried = 0;
    for (const auto& item: entries) {
        if (now < item.next_retry) {
            continue;
        }
        const bool exhausted = queue_config.max_attempts > 0 && item.attempts >= queue_config.max_attempts;
        if (exhausted && !bounce_on_exhaustion) {
            continue;
        }

        bool claimed = false;
        try {
            claimed = config_.queue->claim(item.id, config_.retry_lease, now);
        } catch (...) {
            claimed = false;
        }
        if (!claimed) {
            continue;
        }
        ++retried;

        if (exhausted) {
            enqueue_bounce_and_remove(item, item.last_error);
            try {
                config_.queue->release(item.id);
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // The lease expires on its own; a failed release must not stop the batch.
            }
            continue;
        }

        string error;
        optional<smtp_message> failed_message;
        bool delivered = false;
        try {
            delivered = route_message(item.message, item.next_hop, error, failed_message);
        } catch (const exception& e) {
            error = e.what();
        } catch (...) {
            error = "unknown SMTP relay error";
        }

        try {
            if (delivered) {
                config_.queue->remove(item.id);
            } else {
                smtp_queue::entry updated = item;
                if (failed_message.has_value()) {
                    updated.message = move(*failed_message);
                }
                if (updated.attempts != 0xFFFFFFFFU) {
                    ++updated.attempts;
                }
                updated.last_error = truncate_text(error);
                updated.next_retry = system_clock::now() + queue_config.retry_interval;
                const bool reached = bounce_on_exhaustion && queue_config.max_attempts > 0 &&
                                     updated.attempts >= queue_config.max_attempts;
                if (reached) {
                    enqueue_bounce_and_remove(updated, error);
                } else {
                    config_.queue->update(updated);
                }
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Keep retrying the remaining entries even if one spool update fails.
        }
        try {
            config_.queue->release(item.id);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // The lease expires on its own; a failed release must not stop the batch.
        }
    }
    return retried;
}

NEFORCE_END_SMTP__
NEFORCE_END_NAMESPACE__
