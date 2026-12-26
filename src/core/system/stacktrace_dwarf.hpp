#ifndef NEFORCE_CORE_SYSTEM_STACKTRACE_DWARF_HPP__
#define NEFORCE_CORE_SYSTEM_STACKTRACE_DWARF_HPP__
#include "NeForce/core/string/string.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

struct stacktrace_symbol {
    string name;
    string file;
    uint64_t line{0};
    bool has_name{false};
    bool has_location{false};
};

NEFORCE_NODISCARD NEFORCE_API bool resolve_stacktrace_symbol(const string& module, uint64_t runtime_address,
                                                             uint64_t image_base, stacktrace_symbol& symbol,
                                                             bool resolve_source = true);

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_SYSTEM_STACKTRACE_DWARF_HPP__
