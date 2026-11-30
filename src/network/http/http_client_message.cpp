#include <NeForce/network/http/http_client_message.hpp>
#include <NeForce/network/util/url.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

string_view http_client_response::header(const string& key) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return entry.second.empty() ? string_view{} : entry.second[0].view();
        }
    }
    return "";
}

const vector<string>& http_client_response::headers_all(const string& key) const {
    static const vector<string> empty;
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return entry.second;
        }
    }
    return empty;
}

bool http_client_response::has_header(const string& key) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return true;
        }
    }
    return false;
}

void http_client_response::set_header(const string& key, string value) {
    for (auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            entry.second.clear();
            entry.second.push_back(move(value));
            return;
        }
    }
    headers[key] = vector<string>{move(value)};
}

string_view http_client_response::content_type() const { return header("Content-Type"); }

string_view http_client_request::header(const string& key) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return entry.second.view();
        }
    }
    return "";
}

void http_client_request::set_header(const string& key, string value) {
    for (auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            entry.second = move(value);
            return;
        }
    }
    headers[key] = move(value);
}

void http_client_request::add_query_param(const string& key, string value) { query_params[key] = _NEFORCE move(value); }

string http_client_request::build_full_path() const {
    string full_path = path;

    if (!query_params.empty()) {
        full_path += "?";
        bool first = true;
        for (const auto& pair: query_params) {
            const auto& key = pair.first;
            const auto& value = pair.second;
            if (!first) {
                full_path += "&";
            }
            full_path += url::encode(key.view()) + "=" + url::encode(value.view());
            first = false;
        }
    }

    return full_path;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
