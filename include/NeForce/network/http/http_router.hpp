#ifndef NEFORCE_NETWORK_HTTP_HTTP_ROUTER_HPP__
#define NEFORCE_NETWORK_HTTP_HTTP_ROUTER_HPP__

/**
 * @file http_router.hpp
 * @brief HTTP路由器实现
 *
 * 此文件提供了HTTP路由器的实现，支持路径匹配、参数提取、中间件链和异常处理等功能。
 *
 * 在基础路由之上提供三项能力：
 * - 路由分组：`router.group("/api/v1", middleware)`，组内注册自动拼接前缀并共享中间件
 * - 内容协商：`produces(...)` / `consumes(...)` 声明媒体类型，按 Accept 的 q 值与 Content-Type 选择路由
 * - 路由优先级：`priority(...)` 为同路径的多个候选指定显式次序
 */

#include "NeForce/core/container/flat_unordered_map.hpp"
#include "NeForce/core/memory/shared_ptr.hpp"
#include "NeForce/core/string/regex.hpp"
#include "NeForce/network/http/filter/http_filter.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

/**
 * @addtogroup HTTP HTTP
 * @{
 */

class http_router;
class http_route_builder;
class http_route_group;


/**
 * @class http_router
 * @brief HTTP路由器类
 *
 * 提供HTTP请求路由功能，将请求分发到对应的处理函数。
 * 支持路径参数、正则表达式匹配和中间件链。
 *
 * 主要功能：
 * - RESTful风格路由注册
 * - 路径参数提取
 * - 通配符匹配
 * - 正则表达式路由支持
 * - 中间件链支持
 * - 自定义异常处理器
 * - 大小写敏感/不敏感路由
 * - 路由分组与分组中间件
 * - 基于 produces/consumes 的内容协商
 * - 同路径多候选的显式优先级
 *
 * 静态段、`:param` 参数段与 `*` 通配符段路由保存在段式Trie中，仅显式正则模式才保留在正则回退列表中。
 *
 * 使用示例：
 * @code
 * http_router router;
 *
 * // 静态路由
 * router.get("/", [](http_request& req, http_response& res) {
 *     res.body = "Hello World";
 * });
 *
 * // 路径参数
 * router.get("/users/:id", [](http_request& req, http_response& res) {
 *     string id = req.parameter("id");
 *     res.body = "User ID: " + id;
 * });
 *
 * // 通配符
 * router.get("/files/ *", [](http_request& req, http_response& res) {
 *     string path = req.parameter("*");
 *     // 处理文件请求
 * });
 *
 * // 正则表达式路由
 * router.route("GET", "/user/([0-9]+)", [](http_request& req, http_response& res) {
 *     string id = req.parameter("0");
 * });
 *
 * // 路由分组（组内路径自动拼接 /api/v1 前缀，并共享组中间件）
 * auto api = router.group("/api/v1", make_unique<logging_filter>());
 * api.get("/users", [](http_request& req, http_response& res) { res.body = "[]"; });
 * api.post("/users", [](http_request& req, http_response& res) { res.status = http_status::created; });
 *
 * // 内容协商
 * router.get("/report", handler)
 *         .produces({"application/json", "text/plain"})
 *         .consumes("application/json")
 *         .priority(10);
 *
 * // 添加中间件
 * router.use(make_unique<logging_filter>());
 * router.use(make_unique<cors_filter>());
 *
 * // 自定义404处理器
 * router.set_not_found_handler([](http_request& req, http_response& res) {
 *     res.body = "Custom 404 Page";
 * });
 *
 * // 处理请求
 * auto response = router.handle_request(request);
 * @endcode
 *
 * 同一方法、同一路径存在多个内容协商候选时，选择顺序为：显式 priority、路径模式具体度、Accept q 值、媒体类型具体度、注册顺序。
 */
class NEFORCE_API http_router {
public:
    using http_handler_t = function<void(http_request&, http_response&)>;                        ///< HTTP处理器类型
    using exception_handler_t = function<void(http_request&, http_response&, const exception&)>; ///< 异常处理器类型

private:
    class route_trie;

    struct route_entry {
        string pattern;                ///< 路由模式
        http_handler_t handler;        ///< 处理器函数
        optional<regex> regex_pattern; ///< 正则表达式模式
        vector<string> param_names;    ///< 参数名称列表
        bool is_regex = false;         ///< 是否为正则路由
        vector<string> produces;       ///< 可生成的媒体类型
        vector<string> consumes;       ///< 可接受的请求媒体类型
        int priority = 0;              ///< 显式优先级，数值越大越优先
        size_t sequence = 0;           ///< 注册序号
        int path_specificity = 0;      ///< 路径模式具体度，3 静态、2 参数、1 通配/正则
    };

    /**
     * @struct route_match
     * @brief 路由匹配结果
     */
    struct route_match {
        /**
         * @brief 匹配状态
         */
        enum class status {
            found,             ///< 命中处理器
            not_acceptable,    ///< 无候选满足 Accept
            unsupported_media, ///< 无候选接受请求 Content-Type
            not_found          ///< 无路径候选
        };

        status state = status::not_found;    ///< 匹配状态
        http_handler_t handler;              ///< 命中的处理器
        vector<pair<string, string>> params; ///< 路径参数
        bool negotiated = false;             ///< 是否经内容协商选择，需 Vary: Accept
        bool content_type_dependent = false; ///< 选择是否依赖请求 Content-Type，需 Vary: Content-Type
    };

    flat_unordered_map<string, vector<route_entry>> routes_;            ///< HTTP 方法到路由条目的映射
    flat_unordered_map<string, vector<route_entry>> negotiated_routes_; ///< HTTP 方法到内容协商路由条目的映射
    flat_unordered_map<string, shared_ptr<route_trie>> tries_;          ///< 每方法的路由 Trie
    http_filter_chain middleware_chain_;                                ///< 中间件链
    size_t next_sequence_ = 0;                                          ///< 下一个注册序号

    http_handler_t not_found_handler_;          ///< 404 处理器
    http_handler_t method_not_allowed_handler_; ///< 405 处理器
    exception_handler_t exception_handler_;     ///< 异常处理器

public:
    bool case_sensitive = true;  ///< 是否大小写敏感
    bool strict_routing = false; ///< 是否严格匹配尾部斜杠

private:
    friend class http_server;

    NEFORCE_NODISCARD http_handler_t find_handler(const http_method& method, const string& path, http_request& request);
    NEFORCE_NODISCARD http_handler_t find_legacy_handler(const http_method& method, const string& path,
                                                         http_request& request);
    NEFORCE_NODISCARD string allowed_methods(const string& path) const;
    NEFORCE_NODISCARD string normalize_path(const string& path) const;
    NEFORCE_NODISCARD bool path_exists(const string& path) const;
    NEFORCE_NODISCARD bool has_negotiated_routes(const http_method& method) const;
    NEFORCE_NODISCARD route_match match_route(const http_method& method, const string& path, http_request& request,
                                              size_t depth);
    void handle_exception(http_request& request, http_response& response, const exception& e);
    void resolve_handler(http_request& request, http_response& response);

    void setup_default_handlers();

    void add_legacy_route(const string& method, const string& path, const http_handler_t& handler);
    void register_route(const string& method, const string& path, http_handler_t handler, vector<string> produces,
                        vector<string> consumes, int priority);
    void dispatch_async(shared_ptr<http_server_request> request,
                        function<void(http_server_request&, http_server_response)> cb);

    friend class http_route_builder;
    friend class http_route_group;

public:
    http_router();
    ~http_router() = default;

    http_router(const http_router&) = delete;
    http_router& operator=(const http_router&) = delete;
    http_router(http_router&&) noexcept = default;
    http_router& operator=(http_router&&) noexcept = default;

    /**
     * @brief 注册GET路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder get(const string& path, http_handler_t handler);

    /**
     * @brief 注册POST路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder post(const string& path, http_handler_t handler);

    /**
     * @brief 注册PUT路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder put(const string& path, http_handler_t handler);

    /**
     * @brief 注册DELETE路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder del(const string& path, http_handler_t handler);

    /**
     * @brief 注册HEAD路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder head(const string& path, http_handler_t handler);

    /**
     * @brief 注册OPTIONS路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder options(const string& path, http_handler_t handler);

    /**
     * @brief 注册TRACE路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder trace(const string& path, http_handler_t handler);

    /**
     * @brief 注册CONNECT路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder connect(const string& path, http_handler_t handler);

    /**
     * @brief 注册PATCH路由
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder patch(const string& path, http_handler_t handler);

    /**
     * @brief 同时注册GET和POST
     * @param path 路由路径
     * @param handler 处理器
     */
    void get_post(const string& path, http_handler_t handler);

    /**
     * @brief 同时注册POST和DELETE
     * @param path 路由路径
     * @param handler 处理器
     */
    void post_delete(const string& path, http_handler_t handler);

    /**
     * @brief 注册所有HTTP方法
     * @param path 路由路径
     * @param handler 处理器
     */
    void all(const string& path, http_handler_t handler);

    /**
     * @brief 通用路由注册
     * @param method HTTP方法
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     *
     * 路由模式语法：
     * - `/users/:id` - 路径参数，匹配`/users/123`，提取id=123
     * - `/files/ *` - 通配符，匹配`/files/a/b/c`，提取`*`=a/b/c，参数名固定为 `"*"`
     * - `/user/([0-9]+)` - 显式正则表达式，匹配数字ID
     *
     * @note 不含 `(`/`[` 的普通模式进入段式Trie，显式正则模式保留在回退列表中，仅在Trie未命中时按注册顺序尝试
     * @note 通配符 `*` 必须作为路径的最后一个段
     * @note 追加 `produces`/`consumes`/`priority` 后该路由转入内容协商候选集合，其他行为不变
     */
    http_route_builder route(const http_method& method, const string& path, const http_handler_t& handler);

    /**
     * @brief 通用路由注册
     * @param method HTTP方法名，可为逗号分隔的多个方法
     * @param path 路由路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder route(const string& method, const string& path, http_handler_t handler);

    /**
     * @brief 创建路由分组
     * @param prefix 分组路径前缀，可为空
     * @return 路由分组对象，组内注册的路径自动拼接前缀
     * @note 返回的分组对象只负责注册，析构后已注册的路由仍然有效
     */
    http_route_group group(const string& prefix);

    /**
     * @brief 创建带中间件的路由分组
     * @param prefix 分组路径前缀
     * @param middlewares 分组共享的中间件对象，所有权将被转移给分组
     * @return 路由分组对象
     */
    template <typename... Middlewares>
    http_route_group group(const string& prefix, Middlewares&&... middlewares);

    /**
     * @brief 添加全局中间件
     * @param middleware 中间件对象
     */
    void use(unique_ptr<http_filter> middleware);

    /**
     * @brief 获取中间件链引用
     * @return 中间件链引用
     */
    http_filter_chain& middleware_chain() noexcept;

    /**
     * @brief 设置404处理器
     * @param handler 处理器
     */
    void set_not_found_handler(http_handler_t handler);

    /**
     * @brief 设置405处理器
     * @param handler 处理器
     */
    void set_method_not_allowed_handler(http_handler_t handler);

    /**
     * @brief 设置异常处理器
     * @param handler 处理器
     */
    void set_exception_handler(exception_handler_t handler);

    /**
     * @brief 处理HTTP请求
     * @param request HTTP请求对象
     * @return HTTP响应对象
     *
     * 处理流程：
     * 1. 执行预过滤器
     * 2. 执行核心过滤器
     * 3. 查找匹配的路由处理器
     * 4. 执行处理器
     * 5. 逆序执行后过滤器
     * 6. 返回响应
     *
     * 当路径候选存在但没有任何候选满足 Accept 时返回 406，
     * 没有任何候选接受请求 Content-Type 时返回 415。
     */
    http_response handle_request(http_request& request);

    /**
     * @brief 异步处理HTTP请求
     * @param request HTTP请求对象
     * @param cb 处理完成回调，接收响应对象
     *
     * 与 handle_request 等效，但支持 async_filter 中间件。
     *
     * 处理流程：
     * 1. 执行异步预过滤器链
     * 2. 查找匹配的路由处理器并执行
     * 3. 逆序执行异步后过滤器链
     * 4. 调用 cb(response)
     */
    void handle_request_async(http_request request, function<void(http_response)> cb);

    /**
     * @brief 异步处理请求并保留请求对象
     * @param request HTTP请求
     * @param cb 完成回调，参数为请求与响应
     * @note request 引用仅在回调执行期间有效
     */
    void handle_request_async_with_request(http_request request, function<void(http_request&, http_response)> cb);

    /**
     * @brief 检查是否存在指定路由
     * @param method HTTP方法
     * @param path 路由路径
     * @return 存在返回true
     */
    NEFORCE_NODISCARD bool has_route(const http_method& method, const string& path) const;

    /**
     * @brief 获取路由总数
     * @return 路由数量，包含内容协商路由
     */
    NEFORCE_NODISCARD size_t route_count() const noexcept;

    /**
     * @brief 清空所有路由
     */
    void clear_routes() noexcept;
};


/**
 * @class http_route_builder
 * @brief 链式路由构建器
 *
 * `http_router` 与 `http_route_group` 的注册函数返回本对象，
 * 用于在注册前链式声明 `produces` / `consumes` / `priority`。
 *
 * @code
 * router.get("/report", handler)
 *         .produces({"application/json", "text/plain"})
 *         .consumes("application/json")
 *         .priority(10);
 * @endcode
 *
 * @warning 未提交的构建器不会参与匹配，请勿在开始处理请求后再持有构建器
 */
class NEFORCE_API http_route_builder {
    friend class http_router;
    friend class http_route_group;

public:
    /**
     * @brief 构造不注册任何路由的空构建器
     */
    http_route_builder() noexcept;

    /**
     * @brief 移动构造
     * @param other 源构建器
     * @note 源对象不再持有待注册路由
     */
    http_route_builder(http_route_builder&& other) noexcept;

    /**
     * @brief 移动赋值
     * @param other 源构建器
     * @return 自身引用
     */
    http_route_builder& operator=(http_route_builder&& other) noexcept;

    /**
     * @brief 析构函数
     *
     * 若仍有未提交的路由则在此提交，提交失败时丢弃并记录异常。
     */
    ~http_route_builder();

    http_route_builder(const http_route_builder&) = delete;
    http_route_builder& operator=(const http_route_builder&) = delete;

    /**
     * @brief 声明路由可生成的媒体类型
     * @param media_type 媒体类型
     * @return 自身引用
     *
     * 匹配时支持精确类型、类型通配与完全通配形式，非法取值会被忽略。
     */
    http_route_builder& produces(const string& media_type);

    /**
     * @brief 声明路由可生成的媒体类型集合
     * @param media_types 媒体类型列表
     * @return 自身引用
     */
    http_route_builder& produces(const vector<string>& media_types);

    /**
     * @brief 声明路由可生成的媒体类型集合
     * @param media_types 媒体类型列表
     * @return 自身引用
     */
    http_route_builder& produces(std::initializer_list<string> media_types);

    /**
     * @brief 声明多个可生成的媒体类型
     * @param first 第一个媒体类型
     * @param second 第二个媒体类型
     * @param rest 其余媒体类型
     * @return 自身引用
     */
    template <typename First, typename Second, typename... Rest>
    http_route_builder& produces(First&& first, Second&& second, Rest&&... rest);

    /**
     * @brief 声明路由可接受的请求媒体类型
     * @param media_type 媒体类型
     * @return 自身引用
     *
     * 未声明时表示不限制，请求未携带 Content-Type 且无正文时视为通过。
     * 匹配时支持精确类型、类型通配与完全通配形式，非法取值会被忽略。
     */
    http_route_builder& consumes(const string& media_type);

    /**
     * @brief 声明路由可接受的请求媒体类型集合
     * @param media_types 媒体类型列表
     * @return 自身引用
     */
    http_route_builder& consumes(const vector<string>& media_types);

    /**
     * @brief 声明路由可接受的请求媒体类型集合
     * @param media_types 媒体类型列表
     * @return 自身引用
     */
    http_route_builder& consumes(std::initializer_list<string> media_types);

    /**
     * @brief 声明多个可接受的请求媒体类型
     * @param first 第一个媒体类型
     * @param second 第二个媒体类型
     * @param rest 其余媒体类型
     * @return 自身引用
     */
    template <typename First, typename Second, typename... Rest>
    http_route_builder& consumes(First&& first, Second&& second, Rest&&... rest);

    /**
     * @brief 设置显式优先级
     * @param value 优先级，数值越大越优先
     * @return 自身引用
     */
    http_route_builder& priority(int value);

    /**
     * @brief 检查构建器是否仍持有待注册的路由
     * @return 可提交返回true
     */
    NEFORCE_NODISCARD bool valid() const noexcept;

    /**
     * @brief 立即提交待注册的路由
     * @throws exception 路由表分配失败时抛出
     */
    void commit();

private:
    http_route_builder(http_router& owner, string method, string path, http_router::http_handler_t handler);

    void commit_if_pending() noexcept;
    void add_media_type(vector<string>& target, string media_type);

    http_router* owner_{nullptr};         ///< 所属路由器
    string method_;                       ///< HTTP 方法
    string path_;                         ///< 路由路径
    http_router::http_handler_t handler_; ///< 处理器
    vector<string> produces_;             ///< 待声明的可生成媒体类型
    vector<string> consumes_;             ///< 待声明的可接受媒体类型
    int priority_{0};                     ///< 显式优先级
    bool committed_{false};               ///< 是否已提交
};

/**
 * @class http_route_group
 * @brief HTTP路由分组
 *
 * 由 `http_router::group(prefix, middleware...)` 创建，
 * 组内注册的路径自动拼接前缀并共享分组中间件，支持嵌套分组。
 *
 * @code
 * auto api = router.group("/api/v1", make_unique<logging_filter>());
 * api.get("/users", list_users);
 * auto admin = api.group("/admin", make_unique<auth_filter>());
 * admin.del("/users/:id", delete_user);
 * @endcode
 *
 * 分组对象只负责注册路由，析构后已注册的路由仍然有效，它不持有路由器所有权。
 */
class NEFORCE_API http_route_group {
    friend class http_router;

public:
    http_route_group(http_route_group&& other) noexcept;

    http_route_group& operator=(http_route_group&& other) noexcept;

    ~http_route_group() = default;

    http_route_group(const http_route_group&) = delete;
    http_route_group& operator=(const http_route_group&) = delete;

    /**
     * @brief 检查分组是否有效
     * @return 可继续注册路由返回true
     */
    NEFORCE_NODISCARD bool valid() const noexcept;

    /**
     * @brief 获取分组路径前缀
     * @return 规范化后的前缀，根分组返回空字符串
     */
    NEFORCE_NODISCARD const string& prefix() const noexcept;

    /**
     * @brief 添加分组中间件
     * @param middleware 中间件对象
     * @note 嵌套分组同时执行外层与内层的中间件，外层先于内层
     */
    void use(unique_ptr<http_filter> middleware);

    /**
     * @brief 创建嵌套分组
     * @param prefix 相对于当前分组的前缀
     * @return 继承了外层中间件的嵌套分组
     */
    http_route_group group(const string& prefix);

    /**
     * @brief 创建带中间件的嵌套分组
     * @param prefix 相对于当前分组的前缀
     * @param middlewares 嵌套分组私有的中间件对象
     * @return 嵌套分组
     */
    template <typename... Middlewares>
    http_route_group group(const string& prefix, Middlewares&&... middlewares);

    /**
     * @brief 注册GET路由
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder get(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 注册POST路由
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder post(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 注册PUT路由
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder put(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 注册DELETE路由
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder del(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 注册PATCH路由
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder patch(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 注册HEAD路由
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder head(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 注册OPTIONS路由
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder options(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 通用路由注册
     * @param method HTTP方法
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder route(const http_method& method, const string& path, http_router::http_handler_t handler);

    /**
     * @brief 通用路由注册
     * @param method HTTP方法名，可为逗号分隔的多个方法
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     * @return 路由构建器
     */
    http_route_builder route(const string& method, const string& path, http_router::http_handler_t handler);

    /**
     * @brief 同时注册GET和POST
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     */
    void get_post(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 同时注册POST和DELETE
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     */
    void post_delete(const string& path, http_router::http_handler_t handler);

    /**
     * @brief 注册所有HTTP方法
     * @param path 相对于分组前缀的路径
     * @param handler 处理器
     */
    void all(const string& path, http_router::http_handler_t handler);

private:
    /**
     * @struct state
     * @brief 分组共享状态
     */
    struct state {
        string prefix;                                ///< 规范化路径前缀
        vector<shared_ptr<http_filter_chain>> chains; ///< 外层到内层的过滤器链
    };

    http_route_group() noexcept = default;

    http_route_group(http_router& owner, shared_ptr<state> group_state) noexcept;

    NEFORCE_NODISCARD static http_router::http_handler_t wrap_handler(const shared_ptr<state>& group_state,
                                                                      http_router::http_handler_t handler);

    http_router* router_{nullptr}; ///< 所属路由器
    shared_ptr<state> state_;      ///< 分组共享状态
};


template <typename... Middlewares>
http_route_group http_router::group(const string& prefix, Middlewares&&... middlewares) {
    http_route_group result = group(prefix);
    const int unused[] = {0, (result.use(_NEFORCE forward<Middlewares>(middlewares)), 0)...};
    static_cast<void>(unused);
    return result;
}

template <typename... Middlewares>
http_route_group http_route_group::group(const string& prefix, Middlewares&&... middlewares) {
    http_route_group result = group(prefix);
    const int unused[] = {0, (result.use(_NEFORCE forward<Middlewares>(middlewares)), 0)...};
    static_cast<void>(unused);
    return result;
}

template <typename First, typename Second, typename... Rest>
http_route_builder& http_route_builder::produces(First&& first, Second&& second, Rest&&... rest) {
    add_media_type(produces_, string(_NEFORCE forward<First>(first)));
    add_media_type(produces_, string(_NEFORCE forward<Second>(second)));
    const int unused[] = {0, (add_media_type(produces_, string(_NEFORCE forward<Rest>(rest))), 0)...};
    static_cast<void>(unused);
    return *this;
}

template <typename First, typename Second, typename... Rest>
http_route_builder& http_route_builder::consumes(First&& first, Second&& second, Rest&&... rest) {
    add_media_type(consumes_, string(_NEFORCE forward<First>(first)));
    add_media_type(consumes_, string(_NEFORCE forward<Second>(second)));
    const int unused[] = {0, (add_media_type(consumes_, string(_NEFORCE forward<Rest>(rest))), 0)...};
    static_cast<void>(unused);
    return *this;
}

/** @} */ // HTTP

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_NETWORK_HTTP_HTTP_ROUTER_HPP__
