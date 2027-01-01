#ifndef NEXUSLIFT_MODEL_HPP__
#define NEXUSLIFT_MODEL_HPP__

/**
 * @file NexusLiftModel.hpp
 * @brief NexusLift P1 规范化 AST 内部模型。
 */

#include "NexusLiftCommon.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

/**
 * @enum nl_type_kind
 * @brief P1 类型种类。
 */
enum class nl_type_kind : uint8_t {
    scalar,  ///< 标量
    struct_, ///< 简单 struct
    pointer, ///< 指针（仅参数）
    array,   ///< 一维定长数组
    void_    ///< void（仅返回类型）
};

/**
 * @struct nl_type
 * @brief P1 类型模型。
 */
struct nl_type {
    nl_type_kind kind_ = nl_type_kind::scalar; ///< 类型种类
    string scalar_;                            ///< 标量规范名
    uint16_t width_ = 0;                       ///< 标量位宽
    string struct_name_;                       ///< struct 非限定名
    string struct_qualified_;                  ///< struct 限定名
    string spelling_;                          ///< 源码拼写
    bool is_const_ = false;                    ///< 顶层 const
    bool raw_builtin_ = false;                 ///< 是否裸 builtin 拼写
    bool signed_ = false;                      ///< 是否 signed 整数
    bool floating_ = false;                    ///< 是否浮点
    bool character_ = false;                   ///< 是否字符类型
    bool unsupported_ = false;                 ///< 是否不支持类型
    string pointee_;                           ///< 指针元素规范标量名
    string pointee_spelling_;                  ///< 指针元素拼写
    bool pointee_const_ = false;               ///< 指针元素 const
    string element_;                           ///< 数组元素规范标量名
    string element_spelling_;                  ///< 数组元素拼写
    uint64_t length_ = 0;                      ///< 数组长度
};

/**
 * @struct nl_name_binding
 * @brief 名称绑定。
 */
struct nl_name_binding {
    enum class kind : uint8_t {
        local,     ///< 局部变量
        parameter, ///< 参数
        constant   ///< 命名空间常量
    };
    kind kind_ = kind::local; ///< 绑定类别
    string id_;               ///< 参数/局部 ID
    string qualified_name_;   ///< 常量限定名
};

/**
 * @enum nl_expr_kind
 * @brief 表达式规范种类。
 */
enum class nl_expr_kind : uint8_t {
    literal,       ///< 字面量
    name,          ///< 名称
    member,        ///< 成员访问
    index_array,   ///< 本地数组索引
    index_pointer, ///< 指针参数索引
    unary,         ///< 一元运算
    binary,        ///< 二元运算
    cast,          ///< 显式转换
    call,          ///< 函数调用
    conditional    ///< 条件表达式
};

/**
 * @struct nl_expr
 * @brief 表达式模型。
 */
struct nl_expr {
    nl_expr_kind kind_ = nl_expr_kind::literal; ///< 表达式种类
    nl_source_span span_;                       ///< 源码位置
    nl_type type_;                              ///< 表达式类型
    string literal_value_;                      ///< 字面量值
    nl_name_binding binding_;                   ///< 名称绑定
    string member_field_;                       ///< 成员名
    string pointer_parameter_;                  ///< 指针参数名
    string op_;                                 ///< 运算符
    string callee_;                             ///< 被调函数限定名
    nl_expr* base_ = nullptr;                   ///< 基表达式
    nl_expr* index_ = nullptr;                  ///< 索引表达式
    nl_expr* operand_ = nullptr;                ///< 一元/转换操作数
    nl_expr* left_ = nullptr;                   ///< 二元左操作数
    nl_expr* right_ = nullptr;                  ///< 二元右操作数
    nl_expr* condition_ = nullptr;              ///< 条件表达式条件
    nl_expr* then_ = nullptr;                   ///< 条件表达式真分支
    nl_expr* else_ = nullptr;                   ///< 条件表达式假分支
    nl_type target_type_;                       ///< 转换目标类型
    vector<nl_expr*> arguments_;                ///< 调用实参
};

/**
 * @enum nl_initializer_kind
 * @brief 局部初始化器种类。
 */
enum class nl_initializer_kind : uint8_t {
    expression, ///< 表达式初始化
    zero,       ///< 空括号零初始化
    default_    ///< 默认初始化
};

/**
 * @struct nl_initializer
 * @brief 局部初始化器模型。
 */
struct nl_initializer {
    nl_initializer_kind kind_ = nl_initializer_kind::expression; ///< 种类
    nl_expr* expr_ = nullptr;                                    ///< 表达式
};

/**
 * @struct nl_parameter
 * @brief 函数参数模型。
 */
struct nl_parameter {
    string id_;                 ///< 参数 ID
    string name_;               ///< 参数名
    nl_type type_;              ///< 参数类型
    bool is_const_ = false;     ///< 顶层 const
    vector<string> attributes_; ///< 允许的属性
    nl_source_span span_;       ///< 源码位置
    string clang_id_;           ///< Clang 节点 ID
};

/**
 * @struct nl_local_fact
 * @brief 契约校验使用的局部变量事实。
 */
struct nl_local_fact {
    string id_;       ///< 局部 ID
    string name_;     ///< 名称
    string clang_id_; ///< Clang 节点 ID
    nl_type type_;    ///< 类型
};

/**
 * @struct nl_local_decl
 * @brief 局部变量声明模型。
 */
struct nl_local_decl {
    string id_;                  ///< 局部 ID
    string name_;                ///< 名称
    nl_type type_;               ///< 类型
    bool is_const_ = false;      ///< 是否 const
    bool is_constexpr_ = false;  ///< 是否 constexpr
    nl_initializer initializer_; ///< 初始化器
    vector<string> attributes_;  ///< 允许的属性
    nl_source_span span_;        ///< 源码位置
    string clang_id_;            ///< Clang 节点 ID
};

/**
 * @enum nl_stmt_kind
 * @brief 语句种类。
 */
enum class nl_stmt_kind : uint8_t {
    block,     ///< 语句块
    var_decl,  ///< 局部声明
    assign,    ///< 赋值
    inc_dec,   ///< 自增自减
    if_,       ///< if
    for_,      ///< for
    while_,    ///< while
    do_while_, ///< do-while
    break_,    ///< break
    continue_, ///< continue
    return_,   ///< return
    expr_stmt  ///< 表达式语句
};

/**
 * @struct nl_stmt
 * @brief 语句模型。
 */
struct nl_stmt {
    nl_stmt_kind kind_ = nl_stmt_kind::block; ///< 语句种类
    nl_source_span span_;                     ///< 源码位置
    vector<nl_stmt*> statements_;             ///< block 子语句
    vector<nl_local_decl> declarations_;      ///< var_decl 声明
    nl_expr* target_ = nullptr;               ///< 赋值/自增自减目标
    string op_;                               ///< 运算符
    nl_expr* value_ = nullptr;                ///< 赋值/return 值
    nl_expr* condition_ = nullptr;            ///< 条件
    nl_stmt* then_ = nullptr;                 ///< if 真分支
    nl_stmt* else_ = nullptr;                 ///< if 假分支
    nl_stmt* init_ = nullptr;                 ///< for 初始化
    nl_stmt* step_ = nullptr;                 ///< for 步进
    nl_stmt* body_ = nullptr;                 ///< 循环体
    string loop_id_;                          ///< 循环 ID
    nl_expr* expr_ = nullptr;                 ///< 表达式语句表达式
};

/**
 * @struct nl_loop_fact
 * @brief 循环契约事实。
 */
struct nl_loop_fact {
    string loop_id_;                ///< 循环 ID
    nl_source_span span_;           ///< 源码位置
    vector<string> visible_locals_; ///< 循环处可见局部名
};

/**
 * @struct nl_pointer_access
 * @brief 指针参数访问事实。
 */
struct nl_pointer_access {
    string name_;        ///< 参数名
    bool read_ = false;  ///< 是否有读访问
    bool write_ = false; ///< 是否有写访问
};

/**
 * @struct nl_call_fact
 * @brief 调用事实。
 */
struct nl_call_fact {
    string callee_;       ///< 被调函数限定名
    nl_source_span span_; ///< 调用位置
    string callee_id_;    ///< Clang 节点 ID
};

/**
 * @struct nl_function
 * @brief 函数模型。
 */
struct nl_function {
    string qualified_name_;                      ///< 限定名
    string name_;                                ///< 名称
    vector<string> namespace_;                   ///< 命名空间
    nl_type return_type_;                        ///< 返回类型
    vector<nl_parameter> parameters_;            ///< 参数
    bool is_noexcept_ = true;                    ///< 是否 noexcept
    vector<string> specifiers_;                  ///< inline/static
    vector<string> attributes_;                  ///< 允许的属性
    nl_stmt* body_ = nullptr;                    ///< 函数体
    nl_source_span span_;                        ///< 函数位置
    string source_file_;                         ///< 定义文件
    string clang_id_;                            ///< Clang 节点 ID
    vector<nl_loop_fact> loops_;                 ///< 循环事实
    vector<nl_local_fact> locals_;               ///< 局部变量事实
    vector<nl_pointer_access> pointer_accesses_; ///< 指针访问事实
    vector<nl_call_fact> calls_;                 ///< 调用事实
    vector<unique_ptr<nl_expr>> expr_pool_;      ///< 表达式节点池
    vector<unique_ptr<nl_stmt>> stmt_pool_;      ///< 语句节点池
};

/**
 * @struct nl_field_init
 * @brief struct 字段默认初始化器。
 */
struct nl_field_init {
    bool zero_ = true; ///< 是否零初始化
    string value_;     ///< 常量值
};

/**
 * @struct nl_struct_field
 * @brief 简单 struct 字段。
 */
struct nl_struct_field {
    string name_;               ///< 字段名
    nl_type type_;              ///< 字段类型
    nl_field_init initializer_; ///< 默认初始化器
    nl_source_span span_;       ///< 源码位置
};

/**
 * @struct nl_struct_def
 * @brief 简单 struct 定义。
 */
struct nl_struct_def {
    string name_;                    ///< 非限定名
    string qualified_name_;          ///< 限定名
    vector<string> namespace_;       ///< 命名空间
    vector<nl_struct_field> fields_; ///< 字段
    nl_source_span span_;            ///< 定义位置
    string source_file_;             ///< 定义文件
};

/**
 * @struct nl_constant
 * @brief 命名空间作用域 constexpr 标量常量。
 */
struct nl_constant {
    string name_;              ///< 非限定名
    string qualified_name_;    ///< 限定名
    vector<string> namespace_; ///< 命名空间
    nl_type type_;             ///< 标量类型
    string value_;             ///< 常量值
    bool is_constexpr_ = true; ///< 是否 constexpr
    nl_source_span span_;      ///< 定义位置
    string source_file_;       ///< 定义文件
};

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEXUSLIFT_MODEL_HPP__
