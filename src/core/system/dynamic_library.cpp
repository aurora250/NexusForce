#include <NeForce/core/system/dynamic_library.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/string/utf.hpp>
#    include <NeForce/core/config/windef.hpp>
#    include <libloaderapi.h>
#    include <winnt.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <climits>
#    include <dlfcn.h>
#    include <unistd.h>
#endif
#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_FREEBSD)
#    include <elf.h>
#    include <link.h>
#endif
#ifdef NEFORCE_PLATFORM_FREEBSD
#    include <sys/sysctl.h>
#    include <sys/types.h>
#    ifndef ElfW
#        define ElfW(type) Elf64_##type
#    endif
#endif
#ifdef NEFORCE_PLATFORM_MACOS
#    include <mach-o/dyld.h>
#    include <mach-o/loader.h>
#    include <mach-o/nlist.h>
#    ifndef MH_DYLIB_IN_CACHE
#        define MH_DYLIB_IN_CACHE 0x80000000
#    endif
#endif
NEFORCE_BEGIN_NAMESPACE__

void dynamic_library::open() {
    if (handle_ != nullptr) {
        return;
    }
    if (path_.empty()) {
        NEFORCE_THROW_EXCEPTION(dynamic_library_exception("trying to open a empty dynamic library."));
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    ::DWORD flags = 0;
    const int mode_val = static_cast<int>(load_mode_);
    if ((mode_val & static_cast<int>(load_mode::now)) != 0) {
        flags |= LOAD_WITH_ALTERED_SEARCH_PATH;
    }

    const wstring wpath = character::to_wstring(path_.view());
    handle_ = ::LoadLibraryExW(wpath.data(), nullptr, flags);
    if (handle_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(dynamic_library_exception("dynamic library load failed."));
    }
#else
    int flags = RTLD_LAZY | RTLD_LOCAL;
    const int mode_val = static_cast<int>(load_mode_);

    if ((mode_val & static_cast<int>(load_mode::now)) != 0) {
        flags &= ~RTLD_LAZY;
        flags |= RTLD_NOW;
    }
    if ((mode_val & static_cast<int>(load_mode::global)) != 0) {
        flags &= ~RTLD_LOCAL;
        flags |= RTLD_GLOBAL;
    }
    if ((mode_val & static_cast<int>(load_mode::deep_bind)) != 0) {
#    if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_FREEBSD)
        flags |= RTLD_DEEPBIND;
#    endif
    }

    handle_ = ::dlopen(path_.data(), flags);
    if (handle_ == nullptr) {
        // NOLINTNEXTLINE(concurrency-mt-unsafe)
        const char* err = ::dlerror();
        NEFORCE_THROW_EXCEPTION(dynamic_library_exception(err));
    }
#endif
}

void dynamic_library::close() {
    if (handle_ != nullptr) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::FreeLibrary(static_cast<::HMODULE>(handle_));
#else
        ::dlclose(handle_);
#endif
        handle_ = nullptr;
    }
}

dynamic_library::dynamic_library(string pth) :
path_(move(pth)) {
    open();
}

dynamic_library::dynamic_library(string pth, const load_mode mode) :
path_(move(pth)),
load_mode_(mode) {
    open();
}

dynamic_library::dynamic_library(dynamic_library&& other) noexcept :
handle_(other.handle_),
path_(move(other.path_)),
load_mode_(other.load_mode_) {
    other.handle_ = nullptr;
    other.load_mode_ = load_mode::default_;
}

dynamic_library& dynamic_library::operator=(dynamic_library&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }

    close();
    handle_ = other.handle_;
    path_ = move(other.path_);
    load_mode_ = other.load_mode_;
    other.handle_ = nullptr;
    other.load_mode_ = load_mode::default_;
    return *this;
}

dynamic_library::~dynamic_library() { close(); }

void* dynamic_library::symbol(const string& name) const {
    if (!is_open()) {
        NEFORCE_THROW_EXCEPTION(dynamic_library_exception("Library not loaded"));
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    const ::FARPROC proc = ::GetProcAddress(static_cast<::HMODULE>(handle_), name.data());
    if (proc == nullptr) {
        NEFORCE_THROW_EXCEPTION(dynamic_library_exception("GetProcAddress failed"));
    }
    return reinterpret_cast<void*>(proc);
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    ::dlerror();
    void* sym = ::dlsym(handle_, name.data());
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    const char* error = ::dlerror();
    if (error != nullptr) {
        NEFORCE_THROW_EXCEPTION(dynamic_library_exception(error));
    }
    return sym;
#endif
}

bool dynamic_library::has_symbol(const string& name) const noexcept {
    if (!is_open()) {
        return false;
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    return ::GetProcAddress(static_cast<::HMODULE>(handle_), name.data()) != nullptr;
#else
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    ::dlerror();
    ignore = ::dlsym(handle_, name.data());
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    const char* error = ::dlerror();
    return error == nullptr;
#endif
}

dynamic_library dynamic_library::load_self() {
    dynamic_library lib;
#ifdef NEFORCE_PLATFORM_WINDOWS
    lib.handle_ = ::GetModuleHandleW(nullptr);
    lib.path_ = "";
    lib.load_mode_ = load_mode::default_;
#else
    lib.handle_ = ::dlopen(nullptr, RTLD_LAZY | RTLD_LOCAL);
    // Keep the main executable path so list_symbols() can skip dyld shared-cache images,
    // whose LC_SYMTAB offsets are not valid against the loaded image base.
    lib.path_ = program_location();
    lib.load_mode_ = load_mode::default_;
#endif
    return lib;
}

dynamic_library dynamic_library::load_by_name(const string& name, load_mode mode) {
    string resolved_name = name;
    if (!name.contains('/') && !name.contains('\\')) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (name.size() < 4 || !name.ends_with(".dll")) {
            resolved_name = name + ".dll";
        }
#else
        if (!name.starts_with("lib")) {
            resolved_name = "lib" + name;
        }
#    ifdef NEFORCE_PLATFORM_MACOS
        if (name.size() < 6 || (!name.ends_with(".dylib") && !name.contains(".dylib."))) {
            resolved_name += ".dylib";
        }
#    else
        if (name.size() < 3 || (!name.ends_with(".so") && !name.contains(".so."))) {
            resolved_name += ".so";
        }
#    endif
#endif
    }
    return {resolved_name, mode};
}

vector<string> dynamic_library::list_symbols(const string& name_filter) const {
    vector<string> symbols;
    if (!is_open()) {
        return symbols;
    }

#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_FREEBSD)
    ::link_map* lm = nullptr;
    // NOLINTNEXTLINE(bugprone-multi-level-implicit-pointer-conversion)
    if (::dlinfo(handle_, RTLD_DI_LINKMAP, static_cast<void*>(&lm)) != 0 || lm == nullptr) {
        return symbols;
    }

    const auto* dyn = reinterpret_cast<const ::ElfW(Dyn)*>(lm->l_ld);
    const auto bias = reinterpret_cast<uintptr_t>(lm->l_addr);
    // rtld leaves the dynamic string/symbol/hash pointers relative to
    // the load bias on some POSIX targets (FreeBSD),
    // while others hand out fully relocated addresses.
    const auto relocate = [bias](const uintptr_t value) noexcept { return value >= bias ? value : value + bias; };
    const char* strtab = nullptr;
    const ::ElfW(Sym)* symtab = nullptr;
    const ::ElfW(Word)* hash_table = nullptr;
    const ::ElfW(Word)* gnu_hash_table = nullptr;
    size_t syment = 0;

    for (; dyn->d_tag != DT_NULL; ++dyn) {
        if (dyn->d_tag == DT_STRTAB) {
            strtab = reinterpret_cast<const char*>(relocate(static_cast<uintptr_t>(dyn->d_un.d_ptr)));
        } else if (dyn->d_tag == DT_SYMTAB) {
            symtab = reinterpret_cast<const ElfW(Sym)*>(relocate(static_cast<uintptr_t>(dyn->d_un.d_ptr)));
        } else if (dyn->d_tag == DT_SYMENT) {
            syment = dyn->d_un.d_val;
        } else if (dyn->d_tag == DT_HASH) {
            hash_table = reinterpret_cast<const ElfW(Word)*>(relocate(static_cast<uintptr_t>(dyn->d_un.d_ptr)));
        } else if (dyn->d_tag == DT_GNU_HASH) {
            gnu_hash_table = reinterpret_cast<const ElfW(Word)*>(relocate(static_cast<uintptr_t>(dyn->d_un.d_ptr)));
        }
    }
    if (syment == 0) {
        syment = sizeof(::ElfW(Sym));
    }

    size_t nchain = 0;
    if (hash_table != nullptr) {
        nchain = static_cast<size_t>(hash_table[1]);
    } else if (gnu_hash_table != nullptr) {
        const uint32_t nbuckets = gnu_hash_table[0];
        const uint32_t symoffset = gnu_hash_table[1];
        const uint32_t bloom_size = gnu_hash_table[2];

        const size_t bloom_words = bloom_size;
        const uint32_t* buckets = &gnu_hash_table[4 + bloom_words * (sizeof(ElfW(Addr)) / sizeof(uint32_t))];
        const uint32_t* chains = &buckets[nbuckets];

        uint32_t max_idx = symoffset;

        for (uint32_t i = 0; i < nbuckets; ++i) {
            const uint32_t bidx = buckets[i];
            if (bidx < symoffset) {
                continue;
            }
            max_idx = max(bidx, max_idx);
            uint32_t ci = bidx - symoffset;
            while ((chains[ci] & 1) == 0) {
                ++ci;
            }
            const uint32_t last_in_chain = symoffset + ci;
            max_idx = max(last_in_chain, max_idx);
        }
        nchain = static_cast<size_t>(max_idx) + 1;
    }

    if (strtab != nullptr && symtab != nullptr && nchain > 0) {
        for (size_t i = 1; i < nchain; ++i) {
            const auto* sym = reinterpret_cast<const ::ElfW(Sym)*>(reinterpret_cast<const char*>(symtab) + i * syment);
            string_view sym_name = strtab + sym->st_name;
            if (sym_name[0] != '\0' && ELF32_ST_TYPE(sym->st_info) == STT_FUNC) {
                if (name_filter.empty() || sym_name.contains(name_filter.view())) {
                    symbols.push_back(sym_name);
                }
            }
        }
    }
#elif defined(NEFORCE_PLATFORM_MACOS)
    const uint32_t image_count = ::_dyld_image_count();
    for (uint32_t image_index = 0; image_index < image_count; ++image_index) {
        const bool main_image = image_index == 0;
        if (!main_image && path_.empty()) {
            continue;
        }
        const char* image_name = ::_dyld_get_image_name(image_index);
        if (image_name == nullptr) {
            continue;
        }
        if (!main_image && !path_.empty() && string_view(image_name).find(path_.view()) == string_view::npos) {
            continue;
        }

        const auto* header = reinterpret_cast<const ::mach_header_64*>(::_dyld_get_image_header(image_index));
        if (header == nullptr || header->magic != MH_MAGIC_64) {
            continue;
        }
        if ((header->flags & MH_DYLIB_IN_CACHE) != 0) {
            continue;
        }

        const auto* command = reinterpret_cast<const ::load_command*>(header + 1);
        const ::symtab_command* symtab = nullptr;
        const ::segment_command_64* linkedit = nullptr;
        for (uint32_t index = 0; index < header->ncmds; ++index) {
            if (command->cmd == LC_SYMTAB) {
                symtab = reinterpret_cast<const ::symtab_command*>(command);
            } else if (command->cmd == LC_SEGMENT_64) {
                const auto* segment = reinterpret_cast<const ::segment_command_64*>(command);
                if (string_view(segment->segname).starts_with("__LINKEDIT")) {
                    linkedit = segment;
                }
            }
            command =
                    reinterpret_cast<const ::load_command*>(reinterpret_cast<const char*>(command) + command->cmdsize);
        }
        if (symtab == nullptr || linkedit == nullptr || symtab->symoff < linkedit->fileoff ||
            symtab->stroff < linkedit->fileoff) {
            continue;
        }

        const uint64_t symbol_offset = symtab->symoff - linkedit->fileoff;
        const uint64_t string_offset = symtab->stroff - linkedit->fileoff;
        if (symbol_offset > linkedit->filesize || string_offset > linkedit->filesize ||
            symtab->strsize > linkedit->filesize - string_offset ||
            static_cast<uint64_t>(symtab->nsyms) * sizeof(::nlist_64) > linkedit->filesize - symbol_offset) {
            continue;
        }
        const auto linkedit_address = static_cast<uintptr_t>(linkedit->vmaddr) +
                                      static_cast<uintptr_t>(::_dyld_get_image_vmaddr_slide(image_index));
        const auto* linkedit_base = reinterpret_cast<const char*>(linkedit_address);
        const auto* symbols_table = reinterpret_cast<const ::nlist_64*>(linkedit_base + symbol_offset);
        const char* string_table = linkedit_base + string_offset;
        for (uint32_t index = 0; index < symtab->nsyms; ++index) {
            const ::nlist_64& entry = symbols_table[index];
            if (entry.n_un.n_strx == 0 || entry.n_un.n_strx >= symtab->strsize || (entry.n_type & N_STAB) != 0 ||
                (entry.n_type & N_EXT) == 0 || (entry.n_type & N_TYPE) != N_SECT) {
                continue;
            }
            const char* const symbol_start = string_table + entry.n_un.n_strx;
            const size_t symbol_limit = static_cast<size_t>(symtab->strsize - entry.n_un.n_strx);
            size_t symbol_length = 0;
            while (symbol_length < symbol_limit && symbol_start[symbol_length] != '\0') {
                ++symbol_length;
            }
            if (symbol_length == 0) {
                continue;
            }
            const string_view symbol_name{symbol_start, symbol_length};
            if (name_filter.empty() || symbol_name.find(name_filter.view()) != string_view::npos) {
                symbols.push_back(symbol_name);
            }
        }
    }
#elif defined(NEFORCE_PLATFORM_WINDOWS)
    if (handle_ == nullptr) {
        return symbols;
    }

    const auto* base = static_cast<const ::BYTE*>(static_cast<const void*>(handle_));
    const auto* dos = reinterpret_cast<const ::IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return symbols;
    }

    const auto* nt = reinterpret_cast<const ::IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return symbols;
    }

    const ::DWORD export_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    if (export_rva == 0) {
        return symbols;
    }

    const auto* exports = reinterpret_cast<const ::IMAGE_EXPORT_DIRECTORY*>(base + export_rva);
    const auto* names = reinterpret_cast<const ::DWORD*>(base + exports->AddressOfNames);
    const auto* ordinals = reinterpret_cast<const ::WORD*>(base + exports->AddressOfNameOrdinals);
    const auto* functions = reinterpret_cast<const ::DWORD*>(base + exports->AddressOfFunctions);

    for (::DWORD i = 0; i < exports->NumberOfNames; ++i) {
        string_view sym_name = reinterpret_cast<const char*>(base + names[i]);
        if (sym_name[0] == '\0') {
            continue;
        }
        const ::DWORD func_rva = functions[ordinals[i]];
        if (func_rva >= export_rva &&
            func_rva < export_rva + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size) {
            continue;
        }
        if (name_filter.empty() || sym_name.find(name_filter.view()) != string::npos) {
            symbols.push_back(sym_name);
        }
    }
#endif

    return symbols;
}

string dynamic_library::program_location() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    wchar_t buffer[MAX_PATH];
    const size_t len = ::GetModuleFileNameW(nullptr, buffer, sizeof(buffer));
    if (len == 0 || len >= sizeof(buffer)) {
        return "";
    }
    return wcharacter::to_string({buffer, len});
#elif defined(NEFORCE_PLATFORM_FREEBSD)
    constexpr int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    char buffer[PATH_MAX] = {};
    size_t len = sizeof(buffer) - 1;
    if (::sysctl(mib, 4, buffer, &len, nullptr, 0) != 0) {
        return "";
    }
    return {buffer};
#elif defined(NEFORCE_PLATFORM_MACOS)
    uint32_t size = 0;
    ::_NSGetExecutablePath(nullptr, &size);
    if (size == 0) {
        return "";
    }
    vector<char> buffer(static_cast<size_t>(size), 0);
    if (::_NSGetExecutablePath(buffer.data(), &size) != 0) {
        return "";
    }
    return {buffer.data()};
#else
    char buffer[PATH_MAX];
    const ssize_t len = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (len <= 0) {
        return "";
    }
    buffer[len] = '\0';
    return {buffer, static_cast<size_t>(len)};
#endif
}

string dynamic_library::symbol_location(const void* symbol_ptr) {
    if (symbol_ptr == nullptr) {
        return "";
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::HMODULE hModule = nullptr;
    if (::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             static_cast<const wchar_t*>(symbol_ptr), &hModule) == FALSE ||
        hModule == nullptr) {
        return "";
    }
    wchar_t buffer[MAX_PATH];
    const size_t len = ::GetModuleFileNameW(hModule, buffer, sizeof(buffer));
    if (len == 0 || len >= sizeof(buffer)) {
        return "";
    }
    return wcharacter::to_string({buffer, len});
#else
    ::Dl_info info;
    if (::dladdr(symbol_ptr, &info) == 0 || info.dli_fname == nullptr) {
        return "";
    }
    return {info.dli_fname};
#endif
}

NEFORCE_END_NAMESPACE__
