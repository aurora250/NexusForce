#ifndef NEFORCE_NETWORK_HTTP_RADIX_ROUTER_HPP__
#define NEFORCE_NETWORK_HTTP_RADIX_ROUTER_HPP__
#include <NeForce/core/functional/function.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/http/http_router.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

class http_router::route_trie {
public:
    using handler_type = function<void(http_request&, http_response&)>;

    struct node {
        string segment;                                        ///< 节点对应的路径段
        flat_unordered_map<string, size_t> children;           ///< 静态段 → 子节点索引
        size_t param_index = numeric_traits<size_t>::max();    ///< :param 子节点索引
        size_t wildcard_index = numeric_traits<size_t>::max(); ///< * 通配符子节点索引
        vector<string> param_names;                            ///< 该节点处理器的参数名（按段顺序）
        handler_type handler;                                  ///< 路由处理器
        bool has_handler = false;                              ///< 是否有处理器
    };

private:
    vector<node> nodes_{1};

    NEFORCE_NODISCARD static vector<string_view> split_path(string_view path) {
        vector<string_view> segments;
        if (path.size() <= 1) {
            return segments;
        }
        size_t pos = 1;
        while (pos <= path.size()) {
            size_t slash = path.find('/', pos);
            if (slash == string_view::npos) {
                slash = path.size();
            }
            segments.push_back(path.view(pos, slash - pos));
            if (slash >= path.size()) {
                break;
            }
            pos = slash + 1;
        }
        return segments;
    }

    NEFORCE_NODISCARD size_t find_child(const node& parent, const string_view segment,
                                        const bool case_sensitive) const {
        const auto exact = parent.children.find(string(segment));
        if (case_sensitive) {
            return exact != parent.children.end() ? exact->second : numeric_traits<size_t>::max();
        }
        if (exact != parent.children.end()) {
            return exact->second;
        }
        for (const auto& child: parent.children) {
            if (http_iequals(child.first.view(), segment)) {
                return child.second;
            }
        }
        return numeric_traits<size_t>::max();
    }

    static void bind_params(const node& leaf, const vector<string>& values, vector<pair<string, string>>& params) {
        params.clear();
        params.reserve(values.size());
        for (size_t i = 0; i < values.size(); ++i) {
            if (i < leaf.param_names.size()) {
                params.emplace_back(leaf.param_names[i], values[i]);
            } else {
                params.emplace_back(string("*"), values[i]);
            }
        }
    }

public:
    route_trie() = default;

    void insert(const string& pattern, handler_type handler) {
        if (pattern.empty() || pattern.front() != '/') {
            return;
        }

        const vector<string_view> segments = split_path(pattern.view());
        size_t node_idx = 0;
        vector<string> param_names;

        for (size_t segment_index = 0; segment_index < segments.size(); ++segment_index) {
            const string_view segment = segments[segment_index];
            const bool is_last = segment_index + 1 == segments.size();
            const node& current = nodes_[node_idx];

            if (segment.size() > 1 && segment[0] == ':') {
                if (current.param_index == numeric_traits<size_t>::max()) {
                    const size_t next = nodes_.size();
                    nodes_.emplace_back();
                    nodes_.back().segment = string(segment);
                    nodes_[node_idx].param_index = next;
                }
                node_idx = nodes_[node_idx].param_index;
                param_names.emplace_back(segment.tail(1));
                continue;
            }

            if (is_last && segment == "*") {
                if (current.wildcard_index == numeric_traits<size_t>::max()) {
                    const size_t next = nodes_.size();
                    nodes_.emplace_back();
                    nodes_.back().segment = "*";
                    nodes_[node_idx].wildcard_index = next;
                }
                node_idx = nodes_[node_idx].wildcard_index;
                continue;
            }

            const string key(segment);
            const auto it = nodes_[node_idx].children.find(key);
            if (it == nodes_[node_idx].children.end()) {
                const size_t next = nodes_.size();
                nodes_.emplace_back();
                nodes_.back().segment = key;
                nodes_[node_idx].children[key] = next;
                node_idx = next;
            } else {
                node_idx = it->second;
            }
        }

        nodes_[node_idx].handler = move(handler);
        nodes_[node_idx].has_handler = true;
        nodes_[node_idx].param_names = move(param_names);
    }

    NEFORCE_NODISCARD handler_type match(const string& path, const bool case_sensitive,
                                         vector<pair<string, string>>& params) const {
        params.clear();
        if (path.empty() || path.front() != '/') {
            return handler_type{};
        }

        const vector<string_view> segments = split_path(path.view());

        struct frame {
            size_t node_index;
            size_t segment_index;
            vector<string> values;
        };

        vector<frame> stack;
        stack.push_back({0, 0, {}});

        while (!stack.empty()) {
            frame current = move(stack.back());
            stack.pop_back();

            const node& current_node = nodes_[current.node_index];

            if (current.segment_index >= segments.size()) {
                if (current_node.has_handler) {
                    bind_params(current_node, current.values, params);
                    return current_node.handler;
                }
                // A wildcard is allowed to match zero remaining segments.
                if (current_node.wildcard_index != numeric_traits<size_t>::max()) {
                    const node& wildcard = nodes_[current_node.wildcard_index];
                    if (wildcard.has_handler) {
                        current.values.emplace_back();
                        bind_params(wildcard, current.values, params);
                        return wildcard.handler;
                    }
                }
                continue;
            }

            const string_view segment = segments[current.segment_index];

            // Lowest priority: wildcard consumes every remaining segment.
            if (current_node.wildcard_index != numeric_traits<size_t>::max()) {
                const node& wildcard = nodes_[current_node.wildcard_index];
                if (wildcard.has_handler) {
                    string remaining;
                    for (size_t i = current.segment_index; i < segments.size(); ++i) {
                        if (i > current.segment_index) {
                            remaining += '/';
                        }
                        remaining += segments[i];
                    }
                    vector<string> values = current.values;
                    values.emplace_back(move(remaining));
                    stack.push_back({current_node.wildcard_index, segments.size(), move(values)});
                }
            }

            // Medium priority: :param matches exactly one non-empty segment.
            if (current_node.param_index != numeric_traits<size_t>::max() && !segment.empty()) {
                vector<string> values = current.values;
                values.emplace_back(string(segment));
                stack.push_back({current_node.param_index, current.segment_index + 1, move(values)});
            }

            // Highest priority: static segment (pushed last => popped first).
            const size_t child = find_child(current_node, segment, case_sensitive);
            if (child != numeric_traits<size_t>::max()) {
                stack.push_back({child, current.segment_index + 1, move(current.values)});
            }
        }

        return handler_type{};
    }

    NEFORCE_NODISCARD bool contains_path(const string& path, const bool case_sensitive) const {
        vector<pair<string, string>> ignored;
        return static_cast<bool>(match(path, case_sensitive, ignored));
    }

    void clear() {
        nodes_.clear();
        nodes_.emplace_back();
    }

    NEFORCE_NODISCARD size_t size() const noexcept { return nodes_.size(); }
};

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_RADIX_ROUTER_HPP__
