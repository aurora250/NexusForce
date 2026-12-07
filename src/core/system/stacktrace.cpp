#include <NeForce/core/system/stacktrace.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/system/dynamic_library.hpp>
#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/core/sync/mutex.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/sync/call_once.hpp>
#    include <windef.h>
#    include <WinBase.h>
#    ifdef NEFORCE_COMPILER_MSVC
#        include <verrsrc.h>
#    endif
#    ifdef NEFORCE_COMPILER_MINGW
#        include <winver.h>
#    endif
#    include <DbgHelp.h>
#else
#    include <cstdlib>
#    include <cxxabi.h>
#    include <dlfcn.h>
#    include <execinfo.h>
#endif
#include "stacktrace_dwarf.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
#ifdef NEFORCE_PLATFORM_WINDOWS
    void ensure_initialized() noexcept {
        static once_flag init_flag{};
        call_once(init_flag, []() {
            ::SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
            if (!::SymInitialize(::GetCurrentProcess(), nullptr, 1)) {
            }
        });
    }
    mutex& dbghelp_mutex() {
        static mutex mtx{};
        return mtx;
    }
#else
    struct symbol_info {
        string name;
        string file;
        size_t line{0};
        bool source_checked{false};
    };

    flat_unordered_map<void*, symbol_info>& symbol_cache() {
        static flat_unordered_map<void*, symbol_info> cache;
        return cache;
    }

    mutex& symbol_cache_mutex() {
        static mutex mtx{};
        return mtx;
    }

    string demangle_symbol(const char* symbol) {
        if (symbol == nullptr) {
            return {};
        }
        int status = 0;
        char* demangled = ::abi::__cxa_demangle(symbol, nullptr, nullptr, &status);
        if (status == 0 && demangled != nullptr) {
            string result(demangled);
            ::free(demangled);
            return result;
        }
        return symbol;
    }

    void resolve_source_location(void* address, symbol_info& info) {
        info.source_checked = true;
#    if defined(NEFORCE_PLATFORM_MACOS) && defined(NEFORCE_ARCH_ARM)
        address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(address) & 0x0000FFFFFFFFFFFFULL);
#    endif
        const string module_path = dynamic_library::symbol_location(address);
        if (module_path.empty()) {
            return;
        }
        ::Dl_info dl{};
        const uintptr_t base =
                ::dladdr(address, &dl) != 0 ? reinterpret_cast<uintptr_t>(dl.dli_fbase) : static_cast<uintptr_t>(0);
        const auto runtime = reinterpret_cast<uintptr_t>(address);
        inner::stacktrace_symbol resolved;
        if (!inner::resolve_stacktrace_symbol(module_path, runtime, base, resolved)) {
            return;
        }
        if (resolved.has_name && !resolved.name.empty()) {
            const string demangled = demangle_symbol(resolved.name.data());
            if (!demangled.empty()) {
                info.name = demangled;
            }
        }
        if (resolved.has_location && !resolved.file.empty() && resolved.line != 0) {
            info.file = move(resolved.file);
            info.line = static_cast<size_t>(resolved.line);
        }
    }

    symbol_info get_symbol(void* address, const bool need_source) {
        lock<mutex> guard(symbol_cache_mutex());
        auto& cache = symbol_cache();
        const auto found = cache.find(address);
        symbol_info info = found != cache.end() ? found->second : symbol_info{};
        if (info.name.empty() && !info.source_checked) {
            ::Dl_info dl{};
            if (::dladdr(address, &dl) != 0 && dl.dli_sname != nullptr) {
                info.name = demangle_symbol(dl.dli_sname);
            }
        }
        if ((need_source || info.name.empty()) && !info.source_checked) {
            resolve_source_location(address, info);
        }
        cache[address] = info;
        return info;
    }
#endif
} // namespace


string stacktrace::frame::name() const {
    if (address_ == nullptr) {
        return "<empty>";
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    ensure_initialized();

    lock<mutex> lock(dbghelp_mutex());

    char buffer[sizeof(::SYMBOL_INFO) + MAX_SYM_NAME * sizeof(::TCHAR)];
    auto* const symbol = reinterpret_cast<::PSYMBOL_INFO>(buffer);
    symbol->SizeOfStruct = sizeof(::SYMBOL_INFO);
    symbol->MaxNameLen = MAX_SYM_NAME;

    ::DWORD64 displacement = 0;
    if (::SymFromAddr(::GetCurrentProcess(), reinterpret_cast<::DWORD64>(address_), &displacement, symbol) == TRUE) {
        return {symbol->Name};
    }
    return "<unknown>";
#else
    const symbol_info info = get_symbol(address_, false);
    if (info.name.empty()) {
        return {"<unknown>"};
    }
    return info.name;
#endif
}

string stacktrace::frame::source_file() const {
    if (address_ == nullptr) {
        return "";
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    ensure_initialized();
    lock<mutex> lock(dbghelp_mutex());

    ::IMAGEHLP_LINE64 line{};
    line.SizeOfStruct = sizeof(line);
    ::DWORD displacement = 0;
    if (::SymGetLineFromAddr64(::GetCurrentProcess(), reinterpret_cast<::DWORD64>(address_), &displacement, &line) ==
        TRUE) {
        return {line.FileName};
    }
    return "";
#else
    return get_symbol(address_, true).file;
#endif
}

size_t stacktrace::frame::source_line() const {
    if (address_ == nullptr) {
        return 0;
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    ensure_initialized();
    lock<mutex> lock(dbghelp_mutex());

    ::IMAGEHLP_LINE64 line{};
    line.SizeOfStruct = sizeof(line);
    ::DWORD disp = 0;
    if (::SymGetLineFromAddr64(::GetCurrentProcess(), reinterpret_cast<::DWORD64>(address_), &disp, &line) == TRUE) {
        return static_cast<size_t>(line.LineNumber);
    }
    return 0;
#else
    return get_symbol(address_, true).line;
#endif
}

string stacktrace::frame::to_string() const {
    if (address_ == nullptr) {
        return "<empty>";
    }
    string result = address_string(address_);
    string symbol = name();
    if (!symbol.empty() && symbol != "<unknown>") {
        result += " in " + move(symbol);
    }
    return result;
}

stacktrace stacktrace::current(const size_t skip, const size_t max_depth) { return stacktrace(skip + 1, max_depth); }

stacktrace::stacktrace(const size_t skip, const size_t max_depth) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    vector<void*> buffer(max_depth);
    const ::USHORT captured = ::CaptureStackBackTrace(static_cast<::DWORD>(skip + 1), static_cast<::DWORD>(max_depth),
                                                      buffer.data(), nullptr);
    frames_.reserve(captured);
    for (::USHORT i = 0; i < captured; ++i) {
        frames_.emplace_back(buffer[i]);
    }
#else
    vector<void*> buffer(max_depth + skip + 2);
    const int captured = ::backtrace(buffer.data(), static_cast<int>(buffer.size()));
    if (captured <= 0) {
        return;
    }

    const size_t to_skip = min(static_cast<size_t>(captured), skip + 1);
    const size_t valid_frames = captured - to_skip;

    frames_.reserve(valid_frames);
    for (size_t i = to_skip; compare_less(i, captured) && frames_.size() < max_depth; ++i) {
        frames_.emplace_back(buffer[i]);
    }
#endif
}

string stacktrace::to_string() const { return to_string(FMT_DEFAULT); }

string stacktrace::to_string(const format_flags flags) const {
    string result;
    for (size_t i = 0; i < frames_.size(); ++i) {
        const auto& f = frames_[i];
        result += "#" + _NEFORCE to_string(i) + " ";
        if ((flags & FMT_NO_ADDRESS) == 0) {
            result += address_string(f.address());
            result += " ";
        }
        const string sym_name = f.name();
        if (!sym_name.empty() && sym_name != "<unknown>") {
            result += "in " + sym_name;
        }
        if ((flags & FMT_SHOW_SOURCE) != 0) {
            const string src = f.source_file();
            if (!src.empty()) {
                result += " at " + src;
                const size_t line = f.source_line();
                if (line > 0) {
                    result += ":" + _NEFORCE to_string(line);
                }
            }
        }
        if (i + 1 < frames_.size()) {
            result += "\n";
        }
    }
    return result;
}

stacktrace stacktrace::from_exception(const exception_ptr& ep, const size_t max_depth) {
    ignore = ep;
    return current(1, max_depth);
}

NEFORCE_END_NAMESPACE__
