#include <NeForce/network/ssl/sni_manager.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    bool match_wildcard(const string& pattern, const string& hostname) {
        if (pattern.size() < 3 || pattern[0] != '*' || pattern[1] != '.') {
            return false;
        }

        const string_view suffix = pattern.view(1);
        if (hostname.size() <= suffix.size()) {
            return false;
        }
        if (hostname.view(hostname.size() - suffix.size()) != suffix) {
            return false;
        }
        const string_view prefix = hostname.view(0, hostname.size() - suffix.size());
        return !prefix.empty() && !prefix.contains('.');
    }
} // namespace


sni_manager::sni_manager() = default;

void sni_manager::add_host(const string& hostname, ssl_context ctx) {
    lock<mutex> guard(mutex_);
    hosts_[hostname.lowercase()] = move(ctx);
}

void sni_manager::remove_host(const string& hostname) {
    lock<mutex> guard(mutex_);
    hosts_.erase(hostname.lowercase());
}

void sni_manager::set_default_context(ssl_context ctx) {
    lock<mutex> guard(mutex_);
    default_context_ = move(ctx);
    has_default_ = true;
}

bool sni_manager::has_host(const string& hostname) const {
    lock<mutex> guard(mutex_);
    return hosts_.contains(hostname.lowercase());
}

optional<ssl_context> sni_manager::share_context(const string& server_name) const {
    lock<mutex> guard(mutex_);
    const auto* context = select_context(server_name);
    if (context != nullptr) {
        return context->share();
    }
    return none;
}

void* sni_manager::select_ssl_ctx(const string& server_name) const {
    const ssl_context* context = select_context(server_name);
    return context != nullptr ? context->native_handle() : nullptr;
}

const ssl_context* sni_manager::select_context(const string& server_name) const {
    if (server_name.empty()) {
        return has_default_ ? &default_context_ : nullptr;
    }
    const string normalized = server_name.lowercase();
    const auto it = hosts_.find(normalized);
    if (it != hosts_.end()) {
        return &it->second;
    }
    for (const auto& pair: hosts_) {
        if (match_wildcard(pair.first, normalized)) {
            return &pair.second;
        }
    }
    return has_default_ ? &default_context_ : nullptr;
}

NEFORCE_END_NAMESPACE__
