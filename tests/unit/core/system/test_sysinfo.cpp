#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/sysinfo.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <helper/emulation.hpp>
#include <helper/io_interposition.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <cerrno>
#    include <cstdio>
#    include <stdarg.h>
#    include <dirent.h>
#    include <dlfcn.h>
#    include <fcntl.h>
#    include <ifaddrs.h>
#    include <net/if.h>
#    include <netpacket/packet.h>
#    include <netinet/in.h>
#    include <stdlib.h>
#    include <sys/mman.h>
#    include <sys/utsname.h>
#    include <time.h>
#    include <unistd.h>
#endif
using namespace neforce;

#ifdef NEFORCE_PLATFORM_LINUX
static bool fake_sysconf_active = false;
static long fake_sysconf_online = 0;
static bool fake_clock_active = false;
static bool fake_getifaddrs_active = false;
static bool fake_getifaddrs_fail = false;
static bool fake_uname_active = false;
static bool fake_uname_fail = false;
static char fake_uname_release[128] = {};
static char fake_uname_machine[128] = {};
static bool fake_realpath_active = false;
static bool fake_realpath_fail = false;
static bool fake_getcwd_active = false;
static bool fake_getcwd_fail = false;
static bool fake_sysinfo_active = false;
static bool fake_sysinfo_fail = true;
static bool fake_access_active = false;
static bool fake_opendir_active = false;
static bool fake_opendir_fail = false;
static bool fake_gethostname_active = false;
static bool fake_gethostname_fail = false;
#endif

#if defined(NEFORCE_PLATFORM_LINUX) && (defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC))
extern "C" void neforce_test_sysinfo_construct(void* storage) asm("_ZN7neforce7sysinfoC1Ev");
extern "C" void neforce_test_sysinfo_destroy(void* storage) asm("_ZN7neforce7sysinfoD2Ev");
#endif

namespace {
    bool cpuinfo_has_loongarch_fields() {
        file cpuinfo(path("/proc/cpuinfo"), false, file_access::read, file_shared::share_read_write);
        if (!cpuinfo.is_opened()) {
            return false;
        }
        return cpuinfo.read().contains("CPU Family");
    }

#ifdef NEFORCE_PLATFORM_LINUX
    struct fake_file_entry {
        string path;
        string content;
        bool present;
    };

    const char* fake_pci_ids_content() {
        return "#\n"
               "#comment line long enough\n"
               "\n"
               "8086  Intel Corporation\n"
               "\t1234  Fake Host Bridge\n"
               "\t5678 Single Space Device\n"
               "\t\t9999  Nested Device\n"
               "\t12\n"
               "1022  Advanced Micro Devices\n"
               "1abc  Custom Vendor Incorporated\n"
               "\tabcd  Custom Device\n"
               "abcd onlyonewordvendor\n"
               "beef  SingleName\n"
               "ab\n"
               "\t12\n";
    }

    vector<fake_file_entry>& fake_sysinfo_files() {
        static vector<fake_file_entry> files = [] {
            vector<fake_file_entry> initial;
            initial.push_back(fake_file_entry{"/usr/share/misc/pci.ids", string{}, false});
            initial.push_back(fake_file_entry{"/usr/share/hwdata/pci.ids", string{}, false});
            initial.push_back(fake_file_entry{"/usr/share/pci.ids", fake_pci_ids_content(), true});
            return initial;
        }();
        return files;
    }

    void fake_sysinfo_file(const string& path, const string& content) {
        auto& files = fake_sysinfo_files();
        for (size_t index = 0; index < files.size(); ++index) {
            if (files[index].path == path) {
                files[index].content = content;
                files[index].present = true;
                return;
            }
        }
        files.push_back(fake_file_entry{path, content, true});
    }

    void fake_sysinfo_missing(const string& path) {
        auto& files = fake_sysinfo_files();
        for (size_t index = 0; index < files.size(); ++index) {
            if (files[index].path == path) {
                files[index].content.clear();
                files[index].present = false;
                return;
            }
        }
        files.push_back(fake_file_entry{path, string{}, false});
    }

    struct fake_access_entry {
        string path;
        bool allowed;
    };

    vector<fake_access_entry>& fake_access_entries() {
        static vector<fake_access_entry> entries;
        return entries;
    }

    void fake_access_path(const string& path, const bool allowed) {
        auto& entries = fake_access_entries();
        for (size_t index = 0; index < entries.size(); ++index) {
            if (entries[index].path == path) {
                entries[index].allowed = allowed;
                return;
            }
        }
        entries.push_back(fake_access_entry{path, allowed});
    }

    void clear_fake_access_entries() { fake_access_entries().clear(); }

    struct fake_dir_entry_def {
        string name;
        bool directory;
    };

    struct fake_dir_table_entry {
        string path;
        vector<fake_dir_entry_def> entries;
    };

    struct fake_dir_stream {
        vector<fake_dir_entry_def> entries;
        size_t index{0};
        ::dirent current{};
    };

    vector<fake_dir_table_entry>& fake_dir_tables() {
        static vector<fake_dir_table_entry> tables;
        return tables;
    }

    vector<fake_dir_stream*>& fake_dir_streams() {
        static vector<fake_dir_stream*> streams;
        return streams;
    }

    void fake_dir_set(const string& path, const vector<fake_dir_entry_def>& entries) {
        auto& tables = fake_dir_tables();
        for (size_t index = 0; index < tables.size(); ++index) {
            if (tables[index].path == path) {
                tables[index].entries = entries;
                return;
            }
        }
        tables.push_back(fake_dir_table_entry{path, entries});
    }

    void clear_fake_dirs() {
        auto& streams = fake_dir_streams();
        for (size_t index = 0; index < streams.size(); ++index) {
            delete streams[index];
        }
        streams.clear();
        fake_dir_tables().clear();
    }

    void clear_fake_sysinfo_files() {
        fake_sysinfo_files().clear();
        fake_sysinfo_files().push_back(fake_file_entry{"/usr/share/misc/pci.ids", string{}, false});
        fake_sysinfo_files().push_back(fake_file_entry{"/usr/share/hwdata/pci.ids", string{}, false});
        fake_sysinfo_files().push_back(fake_file_entry{"/usr/share/pci.ids", fake_pci_ids_content(), true});
        clear_fake_access_entries();
        clear_fake_dirs();
    }

#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC)
    class local_sysinfo_probe {
    public:
        local_sysinfo_probe() { neforce_test_sysinfo_construct(storage_); }
        ~local_sysinfo_probe() { neforce_test_sysinfo_destroy(storage_); }
        local_sysinfo_probe(const local_sysinfo_probe&) = delete;
        local_sysinfo_probe& operator=(const local_sysinfo_probe&) = delete;
        sysinfo* operator->() noexcept { return reinterpret_cast<sysinfo*>(storage_); }
        sysinfo& operator*() noexcept { return *reinterpret_cast<sysinfo*>(storage_); }

    private:
        alignas(sysinfo) unsigned char storage_[sizeof(sysinfo)];
    };
#    endif

    void fake_uname_values(const string& release, const string& machine) {
        const size_t release_count =
                release.size() < sizeof(fake_uname_release) - 1 ? release.size() : sizeof(fake_uname_release) - 1;
        for (size_t index = 0; index < release_count; ++index) {
            fake_uname_release[index] = release[index];
        }
        fake_uname_release[release_count] = '\0';
        const size_t machine_count =
                machine.size() < sizeof(fake_uname_machine) - 1 ? machine.size() : sizeof(fake_uname_machine) - 1;
        for (size_t index = 0; index < machine_count; ++index) {
            fake_uname_machine[index] = machine[index];
        }
        fake_uname_machine[machine_count] = '\0';
    }

    struct fake_field {
        string name;
        string value;
    };

    string find_battery_supply() {
        for (const auto& entry: path("/sys/class/power_supply").children()) {
            const string name(entry.filename());
            if (name.starts_with("BAT")) {
                return name;
            }
        }
        return {};
    }

    bool has_ac_supply() { return path("/sys/class/power_supply").children().size() > 1; }

    void install_power_supply(const string& battery, const bool battery_present, const vector<fake_field>& fields,
                              const bool on_ac) {
        static const char* alternates[] = {"Mains", "USB", "USB_C"};
        size_t alternate_index = 0;
        for (const auto& entry: path("/sys/class/power_supply").children()) {
            const string name(entry.filename());
            const string base = "/sys/class/power_supply/" + name + "/";
            string type;
            if (battery_present && name == battery) {
                type = "Battery";
            } else {
                type = alternates[alternate_index % 3];
                ++alternate_index;
            }
            fake_sysinfo_file(base + "type", type + "\n");
            fake_sysinfo_file(base + "online", on_ac ? "1\n" : "0\n");
            if (battery_present && name == battery) {
                for (size_t index = 0; index < fields.size(); ++index) {
                    fake_sysinfo_file(base + fields[index].name, fields[index].value);
                }
            }
        }
    }

    ::ifaddrs* fake_getifaddrs_list() {
        constexpr size_t entry_count = 12;
        static ::ifaddrs entries[entry_count];
        static ::sockaddr_in6 addresses6[4];
        static ::sockaddr_in addresses4[5];
        static ::sockaddr_ll packets[2];
        static ::sockaddr_in6 masks6[3];
        static ::sockaddr_in masks4[2];
        static char names[9][16] = {"nfake_link", "nfake6",  "nfake4",     "nfake4m",  "nfake4n",
                                    "nfake6n",    "nfake6f", "nfake_null", "nfake_mac"};
        static bool built = false;
        if (built) {
            return entries;
        }
        for (size_t index = 0; index < entry_count; ++index) {
            entries[index] = ::ifaddrs{};
        }
        for (size_t index = 0; index < 4; ++index) {
            addresses6[index] = ::sockaddr_in6{};
            addresses6[index].sin6_family = AF_INET6;
        }
        for (size_t index = 0; index < 5; ++index) {
            addresses4[index] = ::sockaddr_in{};
            addresses4[index].sin_family = AF_INET;
        }
        for (size_t index = 0; index < 2; ++index) {
            packets[index] = ::sockaddr_ll{};
            packets[index].sll_family = AF_PACKET;
            packets[index].sll_halen = 6;
            packets[index].sll_addr[0] = 0x02;
            packets[index].sll_addr[5] = 0x01;
        }
        for (size_t index = 0; index < 3; ++index) {
            masks6[index] = ::sockaddr_in6{};
            masks6[index].sin6_family = AF_INET6;
        }
        for (size_t index = 0; index < 2; ++index) {
            masks4[index] = ::sockaddr_in{};
            masks4[index].sin_family = AF_INET;
        }

        addresses6[0].sin6_addr.s6_addr[0] = 0xFE;
        addresses6[0].sin6_addr.s6_addr[1] = 0x80;
        addresses6[0].sin6_addr.s6_addr[15] = 0x02;
        addresses6[1].sin6_addr.s6_addr[0] = 0x20;
        addresses6[1].sin6_addr.s6_addr[1] = 0x01;
        addresses6[1].sin6_addr.s6_addr[2] = 0x0D;
        addresses6[1].sin6_addr.s6_addr[3] = 0xB8;
        addresses6[1].sin6_addr.s6_addr[15] = 0x01;
        addresses6[2].sin6_addr.s6_addr[0] = 0x20;
        addresses6[2].sin6_addr.s6_addr[1] = 0x01;
        addresses6[2].sin6_addr.s6_addr[2] = 0x0D;
        addresses6[2].sin6_addr.s6_addr[3] = 0xB8;
        addresses6[2].sin6_addr.s6_addr[15] = 0x02;
        addresses6[3].sin6_addr.s6_addr[0] = 0x20;
        addresses6[3].sin6_addr.s6_addr[1] = 0x01;
        addresses6[3].sin6_addr.s6_addr[2] = 0x0D;
        addresses6[3].sin6_addr.s6_addr[3] = 0xB8;
        addresses6[3].sin6_addr.s6_addr[15] = 0x03;

        unsigned char* address0 = reinterpret_cast<unsigned char*>(&addresses4[0].sin_addr);
        unsigned char* address1 = reinterpret_cast<unsigned char*>(&addresses4[1].sin_addr);
        unsigned char* address2 = reinterpret_cast<unsigned char*>(&addresses4[2].sin_addr);
        unsigned char* address3 = reinterpret_cast<unsigned char*>(&addresses4[3].sin_addr);
        unsigned char* address4 = reinterpret_cast<unsigned char*>(&addresses4[4].sin_addr);
        address0[0] = 192;
        address0[2] = 2;
        address0[3] = 1;
        address1[0] = 192;
        address1[2] = 2;
        address1[3] = 9;
        address2[0] = 192;
        address2[2] = 2;
        address2[3] = 2;
        address3[0] = 192;
        address3[2] = 2;
        address3[3] = 3;
        address4[0] = 192;
        address4[2] = 2;
        address4[3] = 4;

        for (size_t index = 0; index < 8; ++index) {
            masks6[0].sin6_addr.s6_addr[index] = 0xFF;
        }
        masks6[0].sin6_scope_id = 0xFF;
        for (size_t index = 0; index < 16; ++index) {
            masks6[1].sin6_addr.s6_addr[index] = 0xFF;
        }
        masks6[1].sin6_scope_id = 0xFF;
        unsigned char* mask0 = reinterpret_cast<unsigned char*>(&masks4[0].sin_addr);
        mask0[0] = 255;
        mask0[1] = 255;
        mask0[2] = 255;

        entries[0].ifa_name = names[0];
        entries[0].ifa_flags = 0;
        entries[0].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses6[0]);
        entries[0].ifa_netmask = reinterpret_cast<::sockaddr*>(&masks6[0]);
        entries[0].ifa_next = &entries[1];
        entries[1].ifa_name = names[1];
        entries[1].ifa_flags = IFF_UP;
        entries[1].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses6[1]);
        entries[1].ifa_netmask = reinterpret_cast<::sockaddr*>(&masks6[1]);
        entries[1].ifa_next = &entries[2];
        entries[2].ifa_name = names[2];
        entries[2].ifa_flags = IFF_UP;
        entries[2].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses4[0]);
        entries[2].ifa_next = &entries[3];
        entries[3].ifa_name = names[2];
        entries[3].ifa_flags = IFF_UP;
        entries[3].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses4[1]);
        entries[3].ifa_next = &entries[4];
        entries[4].ifa_name = names[3];
        entries[4].ifa_flags = IFF_UP;
        entries[4].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses4[2]);
        entries[4].ifa_netmask = reinterpret_cast<::sockaddr*>(&masks6[2]);
        entries[4].ifa_next = &entries[5];
        entries[5].ifa_name = names[4];
        entries[5].ifa_flags = IFF_UP;
        entries[5].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses4[3]);
        entries[5].ifa_netmask = reinterpret_cast<::sockaddr*>(&masks4[0]);
        entries[5].ifa_next = &entries[6];
        entries[6].ifa_name = names[5];
        entries[6].ifa_flags = IFF_UP;
        entries[6].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses6[2]);
        entries[6].ifa_next = &entries[7];
        entries[7].ifa_name = names[6];
        entries[7].ifa_flags = IFF_UP;
        entries[7].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses6[3]);
        entries[7].ifa_netmask = reinterpret_cast<::sockaddr*>(&masks4[1]);
        entries[7].ifa_next = &entries[8];
        entries[8].ifa_name = nullptr;
        entries[8].ifa_flags = IFF_UP;
        entries[8].ifa_addr = reinterpret_cast<::sockaddr*>(&addresses4[4]);
        entries[8].ifa_next = &entries[9];
        entries[9].ifa_name = names[7];
        entries[9].ifa_flags = IFF_UP;
        entries[9].ifa_next = &entries[10];
        entries[10].ifa_name = names[8];
        entries[10].ifa_flags = IFF_UP;
        entries[10].ifa_addr = reinterpret_cast<::sockaddr*>(&packets[0]);
        entries[10].ifa_next = &entries[11];
        entries[11].ifa_name = names[8];
        entries[11].ifa_flags = IFF_UP;
        entries[11].ifa_addr = reinterpret_cast<::sockaddr*>(&packets[1]);
        entries[11].ifa_next = nullptr;
        built = true;
        return entries;
    }
#else
    void clear_fake_sysinfo_files() {}

    void clear_fake_access_entries() {}
#endif

    class SysinfoFakeTest : public ::testing::Test {
    protected:
        void SetUp() override {
            if (emulation::running_under_emulation()) {
                GTEST_SKIP() << "fake /proc and /sys files are not reliable under user-mode emulation";
            }
        }

        void TearDown() override {
            clear_fake_sysinfo_files();
            clear_fake_access_entries();
        }
    };
} // namespace

#ifdef NEFORCE_PLATFORM_LINUX
extern "C" __attribute__((visibility("default"))) long sysconf(const int name) noexcept {
    static auto real_sysconf = reinterpret_cast<long (*)(int)>(::dlsym(RTLD_NEXT, "sysconf"));
    if (fake_sysconf_active && name == _SC_NPROCESSORS_ONLN) {
        return fake_sysconf_online;
    }
    if (real_sysconf == nullptr) {
        return -1;
    }
    return real_sysconf(name);
}

extern "C" __attribute__((visibility("default"))) int uname(struct utsname* value) noexcept {
    static auto real_uname = reinterpret_cast<int (*)(struct utsname*)>(::dlsym(RTLD_NEXT, "uname"));
    if (fake_uname_active) {
        if (fake_uname_fail) {
            return -1;
        }
        *value = ::utsname{};
        const char sysname[] = "Linux";
        for (size_t index = 0; index < sizeof(value->sysname) - 1 && sysname[index] != '\0'; ++index) {
            value->sysname[index] = sysname[index];
        }
        for (size_t index = 0; index < sizeof(value->release) - 1 && fake_uname_release[index] != '\0'; ++index) {
            value->release[index] = fake_uname_release[index];
        }
        for (size_t index = 0; index < sizeof(value->machine) - 1 && fake_uname_machine[index] != '\0'; ++index) {
            value->machine[index] = fake_uname_machine[index];
        }
        return 0;
    }
    if (real_uname == nullptr) {
        return -1;
    }
    return real_uname(value);
}

extern "C" __attribute__((visibility("default"))) char* __realpath_chk(const char* name, char* resolved,
                                                                       const size_t resolved_len) noexcept {
    if (fake_realpath_active && fake_realpath_fail) {
        return nullptr;
    }
    static auto real_chk =
            reinterpret_cast<char* (*) (const char*, char*, size_t)>(::dlsym(RTLD_NEXT, "__realpath_chk"));
    if (real_chk != nullptr) {
        return real_chk(name, resolved, resolved_len);
    }
    static auto real_realpath = reinterpret_cast<char* (*) (const char*, char*)>(::dlsym(RTLD_NEXT, "realpath"));
    if (real_realpath == nullptr) {
        return nullptr;
    }
    return real_realpath(name, resolved);
}

extern "C" __attribute__((visibility("default"))) char* realpath(const char* name, char* resolved) noexcept {
    static auto real_realpath = reinterpret_cast<char* (*) (const char*, char*)>(::dlsym(RTLD_NEXT, "realpath"));
    if (fake_realpath_active && fake_realpath_fail) {
        return nullptr;
    }
    if (real_realpath == nullptr) {
        return nullptr;
    }
    return real_realpath(name, resolved);
}

extern "C" __attribute__((visibility("default"))) char* getcwd(char* buffer, const size_t size) noexcept {
    static auto real_getcwd = reinterpret_cast<char* (*) (char*, size_t)>(::dlsym(RTLD_NEXT, "getcwd"));
    if (fake_getcwd_active && fake_getcwd_fail) {
        return nullptr;
    }
    if (real_getcwd == nullptr) {
        return nullptr;
    }
    return real_getcwd(buffer, size);
}

extern "C" __attribute__((visibility("default"))) int neforce_fake_sysinfo(void* value) noexcept __asm__("sysinfo");
extern "C" __attribute__((visibility("default"))) int neforce_fake_sysinfo(void* value) noexcept {
    static auto real_sysinfo = reinterpret_cast<int (*)(void*)>(::dlsym(RTLD_NEXT, "sysinfo"));
    if (fake_sysinfo_active) {
        if (fake_sysinfo_fail) {
            return -1;
        }
        (void) value;
        return 0;
    }
    if (real_sysinfo == nullptr) {
        return -1;
    }
    return real_sysinfo(value);
}

extern "C" __attribute__((visibility("default"))) int gethostname(char* name, const size_t length) noexcept {
    static auto real_gethostname = reinterpret_cast<int (*)(char*, size_t)>(::dlsym(RTLD_NEXT, "gethostname"));
    if (fake_gethostname_active && fake_gethostname_fail) {
        return -1;
    }
    if (real_gethostname == nullptr) {
        return -1;
    }
    return real_gethostname(name, length);
}

extern "C" __attribute__((visibility("default"))) DIR* opendir(const char* name) {
    static auto real_opendir = reinterpret_cast<DIR* (*) (const char*)>(::dlsym(RTLD_NEXT, "opendir"));
    if (fake_opendir_active && fake_opendir_fail) {
        return nullptr;
    }
    const string_view target(name);
    auto& tables = fake_dir_tables();
    for (size_t index = 0; index < tables.size(); ++index) {
        if (tables[index].path.view() == target) {
            auto* stream = new fake_dir_stream;
            stream->entries = tables[index].entries;
            fake_dir_streams().push_back(stream);
            return reinterpret_cast<DIR*>(stream);
        }
    }
    if (real_opendir == nullptr) {
        return nullptr;
    }
    return real_opendir(name);
}

extern "C" __attribute__((visibility("default"))) struct dirent* readdir(DIR* dirp) {
    static auto real_readdir = reinterpret_cast<struct dirent* (*) (DIR*)>(::dlsym(RTLD_NEXT, "readdir"));
    auto& streams = fake_dir_streams();
    for (size_t index = 0; index < streams.size(); ++index) {
        fake_dir_stream* stream = streams[index];
        if (reinterpret_cast<DIR*>(stream) != dirp) {
            continue;
        }
        if (stream->index >= stream->entries.size()) {
            return nullptr;
        }
        const fake_dir_entry_def& entry = stream->entries[stream->index];
        stream->current = ::dirent{};
        stream->current.d_ino = static_cast<ino_t>(stream->index + 1);
        stream->current.d_reclen = static_cast<unsigned short>(sizeof(::dirent));
        stream->current.d_type = entry.directory ? DT_DIR : DT_REG;
        size_t length = 0;
        while (length + 1 < sizeof(stream->current.d_name) && entry.name[length] != '\0') {
            stream->current.d_name[length] = entry.name[length];
            ++length;
        }
        stream->current.d_name[length] = '\0';
        ++stream->index;
        return &stream->current;
    }
    if (real_readdir == nullptr) {
        return nullptr;
    }
    return real_readdir(dirp);
}

extern "C" __attribute__((visibility("default"))) int closedir(DIR* dirp) {
    static auto real_closedir = reinterpret_cast<int (*)(DIR*)>(::dlsym(RTLD_NEXT, "closedir"));
    auto& streams = fake_dir_streams();
    for (size_t index = 0; index < streams.size(); ++index) {
        if (reinterpret_cast<DIR*>(streams[index]) == dirp) {
            fake_dir_stream* stream = streams[index];
            streams[index] = streams.back();
            streams.pop_back();
            delete stream;
            return 0;
        }
    }
    if (real_closedir == nullptr) {
        return -1;
    }
    return real_closedir(dirp);
}

int fake_open_readable(const char* pathname) {
    const string_view target(pathname);
    auto& files = fake_sysinfo_files();
    for (size_t index = 0; index < files.size(); ++index) {
        if (files[index].path.view() != target) {
            continue;
        }
        if (!files[index].present) {
            errno = ENOENT;
            return -1;
        }
        int fd = ::memfd_create("neforce-fake-file", MFD_CLOEXEC);
        if (fd < 0) {
            char temporary_name[] = "/tmp/neforce-fake-file-XXXXXX";
            fd = ::mkstemp(temporary_name);
            if (fd >= 0) {
                ::unlink(temporary_name);
            }
        }
        if (fd < 0) {
            return -1;
        }
        size_t offset = 0;
        while (offset < files[index].content.size()) {
            const ssize_t written =
                    ::write(fd, files[index].content.data() + offset, files[index].content.size() - offset);
            if (written <= 0) {
                ::close(fd);
                return -1;
            }
            offset += static_cast<size_t>(written);
        }
        if (::lseek(fd, 0, SEEK_SET) == -1) {
            ::close(fd);
            return -1;
        }
        return fd;
    }
    return -2;
}

extern "C" __attribute__((visibility("default"))) int __open_2(const char* pathname, const int flags) {
    if ((flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND)) == 0) {
        const int fd = fake_open_readable(pathname);
        if (fd != -2) {
            return fd;
        }
    }
    static auto real_open_2 = reinterpret_cast<int (*)(const char*, int)>(::dlsym(RTLD_NEXT, "__open_2"));
    if (real_open_2 == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    return real_open_2(pathname, flags);
}

extern "C" __attribute__((visibility("default"))) int __open64_2(const char* pathname, const int flags) {
    if ((flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND)) == 0) {
        const int fd = fake_open_readable(pathname);
        if (fd != -2) {
            return fd;
        }
    }
    static auto real_open64_2 = reinterpret_cast<int (*)(const char*, int)>(::dlsym(RTLD_NEXT, "__open64_2"));
    if (real_open64_2 != nullptr) {
        return real_open64_2(pathname, flags);
    }
    static auto real_open = reinterpret_cast<int (*)(const char*, int)>(::dlsym(RTLD_NEXT, "open"));
    if (real_open == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    return real_open(pathname, flags);
}

extern "C" __attribute__((visibility("default"))) int open(const char* pathname, int flags, ...) {
    static auto real_open = reinterpret_cast<int (*)(const char*, int, ...)>(::dlsym(RTLD_NEXT, "open"));
    const bool create = (flags & O_CREAT) != 0;
    mode_t mode = 0;
    if (create) {
        va_list args;
        va_start(args, flags);
        mode = static_cast<mode_t>(va_arg(args, unsigned int));
        va_end(args);
    }
    if (test::io_hooks().open_hook != nullptr) {
        int error = 0;
        const int hooked = test::io_hooks().open_hook(pathname, flags, static_cast<unsigned int>(mode), create, error);
        if (hooked != -2) {
            errno = error;
            return hooked;
        }
    }
    if ((flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC | O_APPEND)) == 0) {
        const int fd = fake_open_readable(pathname);
        if (fd != -2) {
            return fd;
        }
    }
    if (real_open == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    if (create) {
        return real_open(pathname, flags, mode);
    }
    return real_open(pathname, flags);
}

extern "C" __attribute__((visibility("default"))) int access(const char* path, const int mode) noexcept {
    static auto real_access = reinterpret_cast<int (*)(const char*, int)>(::dlsym(RTLD_NEXT, "access"));
    if (fake_access_active) {
        const string_view target(path);
        auto& entries = fake_access_entries();
        for (size_t index = 0; index < entries.size(); ++index) {
            if (entries[index].path.view() == target) {
                return entries[index].allowed ? 0 : -1;
            }
        }
    }
    if (real_access == nullptr) {
        return -1;
    }
    return real_access(path, mode);
}

extern "C" __attribute__((visibility("default"))) int clock_gettime(const clockid_t clock_id,
                                                                    struct timespec* result) noexcept {
    static auto real_clock_gettime =
            reinterpret_cast<int (*)(clockid_t, struct timespec*)>(::dlsym(RTLD_NEXT, "clock_gettime"));
    if (fake_clock_active && clock_id == CLOCK_MONOTONIC) {
        result->tv_sec = 1000;
        result->tv_nsec = 0;
        return 0;
    }
    if (real_clock_gettime == nullptr) {
        return -1;
    }
    return real_clock_gettime(clock_id, result);
}

extern "C" __attribute__((visibility("default"))) FILE* fopen(const char* filename, const char* mode) {
    static auto real_fopen = reinterpret_cast<FILE* (*) (const char*, const char*)>(::dlsym(RTLD_NEXT, "fopen"));
    if (filename != nullptr && mode != nullptr && mode[0] == 'r') {
        const string_view target(filename);
        auto& files = fake_sysinfo_files();
        for (size_t index = 0; index < files.size(); ++index) {
            if (files[index].path.view() == target) {
                if (!files[index].present) {
                    return nullptr;
                }
                char dummy = '\0';
                char* buffer = files[index].content.empty() ? &dummy : const_cast<char*>(files[index].content.data());
                return ::fmemopen(buffer, files[index].content.size(), "r");
            }
        }
    }
    if (real_fopen == nullptr) {
        return nullptr;
    }
    return real_fopen(filename, mode);
}

extern "C" __attribute__((visibility("default"))) int getifaddrs(struct ifaddrs** result) noexcept {
    static auto real_getifaddrs = reinterpret_cast<int (*)(struct ifaddrs**)>(::dlsym(RTLD_NEXT, "getifaddrs"));
    if (fake_getifaddrs_active) {
        if (fake_getifaddrs_fail) {
            return -1;
        }
        *result = fake_getifaddrs_list();
        return 0;
    }
    if (real_getifaddrs == nullptr) {
        return -1;
    }
    return real_getifaddrs(result);
}

extern "C" __attribute__((visibility("default"))) void freeifaddrs(struct ifaddrs* list) noexcept {
    static auto real_freeifaddrs = reinterpret_cast<void (*)(struct ifaddrs*)>(::dlsym(RTLD_NEXT, "freeifaddrs"));
    if (fake_getifaddrs_active) {
        (void) list;
        return;
    }
    if (real_freeifaddrs != nullptr) {
        real_freeifaddrs(list);
    }
}
#endif


class SysinfoTest : public ::testing::Test {
protected:
    void SetUp() override {}

    void TearDown() override {}
};

TEST_F(SysinfoTest, Instance_ReturnsSameInstance) {
    sysinfo& inst1 = sysinfo::instance();
    sysinfo& inst2 = sysinfo::instance();
    EXPECT_EQ(&inst1, &inst2);
}

TEST_F(SysinfoTest, Instance_IsInitialized) {
    sysinfo& inst = sysinfo::instance();
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, Refresh_DoesNotThrow) {
    sysinfo& inst = sysinfo::instance();
    EXPECT_NO_THROW(inst.refresh());
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, GetSystemInfo_ReturnsValidData) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GT(info.processor_numbers, 0);
    EXPECT_GT(info.page_size, 0);
    EXPECT_GT(info.allocation_granularity, 0);
}

TEST_F(SysinfoTest, GetSystemInfo_PageSize_IsPowerOfTwo) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GT(info.page_size, 0);
    EXPECT_EQ((info.page_size & (info.page_size - 1)), 0);
}

TEST_F(SysinfoTest, GetSystemInfo_AllocationGranularity_GreaterOrEqualPageSize) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GE(info.allocation_granularity, info.page_size);
}

TEST_F(SysinfoTest, GetSystemInfo_MinAppAddress_LessThanMaxAppAddress) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_LT(info.min_app_address, info.max_app_address);
}

TEST_F(SysinfoTest, GetSystemInfo_ActiveProcessorMask_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_NE(info.active_processor_mask, 0);
}

TEST_F(SysinfoTest, MemoryStatus_TotalPhysical_NonZero) {
    const auto mem = sysinfo::memory_status();

    EXPECT_GT(mem.total_physical, 0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailablePhysical_LessOrEqualTotal) {
    const auto mem = sysinfo::memory_status();

    EXPECT_LE(mem.available_physical, mem.total_physical);
}

TEST_F(SysinfoTest, MemoryStatus_TotalVirtual_NonZero) {
    const auto mem = sysinfo::memory_status();

    EXPECT_GT(mem.total_virtual, 0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailableVirtual_LessOrEqualTotal) {
    const auto mem = sysinfo::memory_status();

    EXPECT_LE(mem.available_virtual, mem.total_virtual);
}

TEST_F(SysinfoTest, MemoryStatus_TotalPageFile_NonZero) {
    const auto mem = sysinfo::memory_status();

#ifdef NEFORCE_PLATFORM_MACOS
    if (mem.total_page_file == 0) {
        GTEST_SKIP() << "macOS does not expose a fixed page file size";
    }
#endif
    EXPECT_GT(mem.total_page_file, 0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailablePageFile_LessOrEqualTotal) {
    const auto mem = sysinfo::memory_status();

    EXPECT_LE(mem.available_page_file, mem.total_page_file);
}

TEST_F(SysinfoTest, MemoryStatus_PhysicalMemoryUsage_BetweenZeroAndHundred) {
    const auto mem = sysinfo::memory_status();

    float64_t usage = mem.physical_memory_usage();
    EXPECT_GE(usage, 0.0);
    EXPECT_LE(usage, 100.0);
}

TEST_F(SysinfoTest, MemoryStatus_AvailableMemory_NonZero) {
    const auto mem = sysinfo::memory_status();

    size_t available = mem.available_memory();
#ifdef NEFORCE_PLATFORM_MACOS
    if (available == 0) {
        GTEST_SKIP() << "vm statistics are unavailable in this macOS environment";
    }
#endif
    EXPECT_GT(available, 0);
}

TEST_F(SysinfoTest, MemoryInfo_DefaultValues_AllZero) {
    sysinfo::memory_info mem{};
    EXPECT_EQ(mem.total_physical, 0);
    EXPECT_EQ(mem.available_physical, 0);
    EXPECT_EQ(mem.total_virtual, 0);
    EXPECT_EQ(mem.available_virtual, 0);
    EXPECT_EQ(mem.total_page_file, 0);
    EXPECT_EQ(mem.available_page_file, 0);
}

TEST_F(SysinfoTest, MemoryInfo_Default_PhysicalMemoryUsage_Zero) {
    sysinfo::memory_info mem{};
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 0.0);
}

TEST_F(SysinfoTest, GetCpuInfo_Cores_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    EXPECT_GT(cpu.cores, 0);
}

TEST_F(SysinfoTest, GetCpuInfo_LogicalProcessors_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    EXPECT_GT(cpu.logical_processors, 0);
}

TEST_F(SysinfoTest, GetCpuInfo_LogicalProcessors_GreaterOrEqualCores) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    EXPECT_GE(cpu.logical_processors, cpu.cores);
}

TEST_F(SysinfoTest, GetCpuInfo_MaxMHz_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    if (sysinfo::parse_brand_frequency(cpu.brand.view()) > 0) {
        EXPECT_GT(cpu.max_mhz, 0);
        return;
    }

    if (cpu.max_mhz == 0) {
        GTEST_SKIP() << "host exposes no maximum CPU frequency";
    }

    EXPECT_GE(cpu.max_mhz, 100);
    EXPECT_LE(cpu.max_mhz, 20000);
}

TEST_F(SysinfoTest, ParseBrandFrequency_ClockInBrand) {
    EXPECT_EQ(sysinfo::parse_brand_frequency("Intel(R) Xeon(R) Platinum 8370C CPU @ 2.80GHz"), 2800u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz"), 3700u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("Intel(R) Pentium(R) 4 CPU 2.40GHz"), 2400u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("AMD Athlon(tm) 64 Processor 800MHz"), 800u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("intel cpu @ 1.5ghz"), 1500u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("some cpu 900MHZ"), 900u);
}

TEST_F(SysinfoTest, ParseBrandFrequency_NoClockInBrand) {
    EXPECT_EQ(sysinfo::parse_brand_frequency("AMD EPYC 7763 64-Core Processor"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("13th Gen Intel(R) Core(TM) i9-13980HX"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("AMD Ryzen 9 7945HX with Radeon Graphics"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency(""), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("GHz"), 0u);
    EXPECT_EQ(sysinfo::parse_brand_frequency("MHz"), 0u);
}

TEST_F(SysinfoTest, GetCpuInfo_CurrentMHz_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

#ifdef NEFORCE_PLATFORM_BSD_LIKE
    if (cpu.current_mhz == 0) {
        GTEST_SKIP() << "platform firmware reports no CPU frequency";
    }
#endif
    EXPECT_GT(cpu.current_mhz, 0);
}

TEST_F(SysinfoTest, CpuInfo_Hyperthreading_ReturnsLogicalResult) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

    bool ht = cpu.hyperthreading();
    bool expected = (cpu.logical_processors > cpu.cores);
    EXPECT_EQ(ht, expected);
}

TEST_F(SysinfoTest, CpuInfo_DefaultValues_AllZero) {
    sysinfo::cpu_info cpu{};
    EXPECT_TRUE(cpu.vendor.empty());
    EXPECT_TRUE(cpu.brand.empty());
    EXPECT_EQ(cpu.max_mhz, 0);
    EXPECT_EQ(cpu.current_mhz, 0);
    EXPECT_EQ(cpu.cores, 0);
    EXPECT_EQ(cpu.logical_processors, 0);
    EXPECT_TRUE(cpu.features.empty());
    EXPECT_EQ(cpu.simd.features, 0U);
    EXPECT_FALSE(cpu.hyperthreading());
}

TEST_F(SysinfoTest, GetCpuInfo_SimdBaselineInstructionSet) {
    const auto& cpu = sysinfo::instance().get_cpu_info();
#if defined(NEFORCE_ARCH_X86_64)
    EXPECT_TRUE(cpu.simd.supports(sysinfo::simd_instruction::sse2));
#elif defined(NEFORCE_ARCH_AARCH64)
    EXPECT_TRUE(cpu.simd.supports(sysinfo::simd_instruction::neon));
#endif
}

TEST_F(SysinfoTest, Refresh_UpdatesSimd) {
    sysinfo& inst = sysinfo::instance();
    const auto features_before = inst.get_cpu_info().simd.features;
    inst.refresh();
    EXPECT_EQ(inst.get_cpu_info().simd.features, features_before);
}

TEST_F(SysinfoTest, GetOsVersionInfo_Major_NonZero) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_GT(os.major, 0);
}

TEST_F(SysinfoTest, GetOsVersionInfo_ProductName_NonEmpty) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_FALSE(os.product_name.empty());
}

TEST_F(SysinfoTest, OsVersionInfo_Version_NonEmpty) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    string ver = os.version();
    EXPECT_FALSE(ver.empty());
}

TEST_F(SysinfoTest, OsVersionInfo_Version_ContainsDots) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    string ver = os.version();
    EXPECT_NE(ver.find('.'), string::npos);
}

TEST_F(SysinfoTest, OsVersionInfo_DefaultValues_AllZero) {
    sysinfo::os_version_info os{};
    EXPECT_EQ(os.major, 0);
    EXPECT_EQ(os.minor, 0);
    EXPECT_EQ(os.build, 0);
    EXPECT_EQ(os.platform_id, 0);
    EXPECT_TRUE(os.csd_version.empty());
    EXPECT_TRUE(os.product_name.empty());
}

TEST_F(SysinfoTest, OsVersionInfo_Default_Version_ReturnsZeroVersion) {
    sysinfo::os_version_info os{};
    EXPECT_EQ(os.version(), "0.0.0");
}

TEST_F(SysinfoTest, GetArchitecture_ReturnsKnownArchitecture) {
    sysinfo& inst = sysinfo::instance();
    auto arch = inst.get_architecture();

    EXPECT_NE(arch, sysinfo::architecture::unknown);
}

TEST_F(SysinfoTest, GetArchitecture_MatchesPlatform) {
    sysinfo& inst = sysinfo::instance();
    auto arch = inst.get_architecture();

#ifdef NEFORCE_ARCH_X86
    EXPECT_TRUE(arch == sysinfo::architecture::x64 || arch == sysinfo::architecture::x86);
#endif
}

TEST_F(SysinfoTest, CpuUsage_ReturnsBetweenZeroAndHundred) {
    float64_t usage = sysinfo::cpu_usage();

    usage = sysinfo::cpu_usage();
    EXPECT_GE(usage, 0.0);
    EXPECT_LE(usage, 100.0);
}

TEST_F(SysinfoTest, ProcessCount_ReturnsPositive) {
    uint32_t count = sysinfo::process_count();
#ifdef NEFORCE_PLATFORM_MACOS
    if (count == 0) {
        GTEST_SKIP() << "process enumeration is unavailable in this macOS environment";
    }
#endif
    EXPECT_GT(count, 0);
}

TEST_F(SysinfoTest, ProcessCount_ConsistentWithCurrentProcess) {
    uint32_t count = sysinfo::process_count();
#ifdef NEFORCE_PLATFORM_MACOS
    if (count == 0) {
        GTEST_SKIP() << "process enumeration is unavailable in this macOS environment";
    }
#endif
    EXPECT_GE(count, 1);
}

TEST_F(SysinfoTest, Refresh_UpdatesInfo_DoesNotThrow) {
    sysinfo& inst = sysinfo::instance();
    const auto cores_before = inst.get_cpu_info().cores;

    inst.refresh();

    EXPECT_EQ(inst.get_cpu_info().cores, cores_before);
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, SystemInfo_DefaultValues_AllZero) {
    sysinfo::system_info info{};
    EXPECT_EQ(info.processor_numbers, 0);
    EXPECT_EQ(info.page_size, 0);
    EXPECT_EQ(info.allocation_granularity, 0);
    EXPECT_EQ(info.min_app_address, 0);
    EXPECT_EQ(info.max_app_address, 0);
    EXPECT_EQ(info.active_processor_mask, 0);
    EXPECT_EQ(info.processor_level, 0);
    EXPECT_EQ(info.processor_revision, 0);
}

TEST_F(SysinfoTest, Architecture_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(sysinfo::architecture::unknown), static_cast<int>(sysinfo::architecture::x86));
    EXPECT_NE(static_cast<int>(sysinfo::architecture::x86), static_cast<int>(sysinfo::architecture::x64));
    EXPECT_NE(static_cast<int>(sysinfo::architecture::x64), static_cast<int>(sysinfo::architecture::arm));
    EXPECT_NE(static_cast<int>(sysinfo::architecture::arm), static_cast<int>(sysinfo::architecture::arm64));
}

TEST_F(SysinfoTest, IsInitialized_ReturnsTrue) {
    sysinfo& inst = sysinfo::instance();
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, IsInitialized_AfterRefresh_ReturnsTrue) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoTest, GetSystemInfo_ProcessorLevel_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GE(info.processor_level, 0);
}

TEST_F(SysinfoTest, GetSystemInfo_ProcessorRevision_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& info = inst.get_system_info();

    EXPECT_GE(info.processor_revision, 0);
}

TEST_F(SysinfoTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<sysinfo>::value); }

TEST_F(SysinfoTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<sysinfo>::value); }

TEST_F(SysinfoTest, MoveConstructor_IsDeleted) { EXPECT_FALSE(is_move_constructible<sysinfo>::value); }

TEST_F(SysinfoTest, MoveAssignment_IsDeleted) { EXPECT_FALSE(is_move_assignable<sysinfo>::value); }

TEST_F(SysinfoTest, MemoryInfo_Default_AvailableMemory_Zero) {
    sysinfo::memory_info mem{};
    EXPECT_EQ(mem.available_memory(), 0);
}

TEST_F(SysinfoTest, GetCpuInfo_Features_NonEmpty) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();

#if defined(NEFORCE_PLATFORM_MACOS)
    if (cpu.features.empty()) {
        GTEST_SKIP() << "CPU feature reporting is unavailable";
    }
#endif
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(cpu.features.empty());
#endif
}

TEST_F(SysinfoTest, MachineProfile_ObtainableFieldsPopulated) {
    sysinfo& inst = sysinfo::instance();
#ifdef NEFORCE_PLATFORM_MACOS
    if (sysinfo::mount_points().empty()) {
        GTEST_SKIP() << "mount table is unavailable in this macOS environment";
    }
#endif
    const auto& system = inst.get_system_info();
    EXPECT_GT(system.processor_numbers, 0U);
    EXPECT_GT(system.page_size, 0U);
    EXPECT_GT(system.allocation_granularity, 0U);
    EXPECT_GT(system.min_app_address, 0U);
    EXPECT_GT(system.max_app_address, 0U);
    EXPECT_NE(system.active_processor_mask, 0U);

    const auto& cpu = inst.get_cpu_info();
    EXPECT_FALSE(cpu.brand.empty());
    EXPECT_GT(cpu.cores, 0U);
    EXPECT_GT(cpu.logical_processors, 0U);
    EXPECT_LE(cpu.cores, cpu.logical_processors);
#if defined(NEFORCE_PLATFORM_LINUX) && (defined(NEFORCE_ARCH_X86) || defined(NEFORCE_ARCH_ARM64))
    EXPECT_FALSE(cpu.features.empty());
    EXPECT_NE(cpu.simd.features, 0U);
#endif
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    EXPECT_FALSE(cpu.x86.family.empty());
    EXPECT_FALSE(cpu.x86.model.empty());
    EXPECT_FALSE(cpu.x86.stepping.empty());
    EXPECT_FALSE(cpu.x86.revision.empty());
    EXPECT_GT(cpu.x86.model_id, 0U);
#elif defined(NEFORCE_PLATFORM_LINUX) && (defined(NEFORCE_ARCH_ARM64) || defined(NEFORCE_ARCH_ARM))
    EXPECT_FALSE(cpu.arm.architecture.empty());
    EXPECT_FALSE(cpu.arm.part.empty());
    EXPECT_FALSE(cpu.arm.revision.empty());
#elif defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_RISCV)
    EXPECT_FALSE(cpu.riscv.isa.empty());
    EXPECT_FALSE(cpu.riscv.uarch.empty());
#elif defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_LOONGARCH)
    if (cpuinfo_has_loongarch_fields()) {
        EXPECT_FALSE(cpu.loongarch.family.empty());
        EXPECT_FALSE(cpu.loongarch.revision.empty());
        EXPECT_FALSE(cpu.loongarch.isa.empty());
    }
#endif

    const auto& os = inst.get_os_version_info();
    EXPECT_GT(os.major, 0U);
    EXPECT_FALSE(os.product_name.empty());
    EXPECT_FALSE(os.version().empty());
    EXPECT_NE(inst.get_architecture(), sysinfo::architecture::unknown);
    EXPECT_FALSE(inst.get_hostname().empty());

    const auto memory = sysinfo::memory_status();
    EXPECT_GT(memory.total_physical, 0U);
    const auto disk = sysinfo::disk_status("/");
    EXPECT_GT(disk.total_bytes, 0U);
    EXPECT_FALSE(disk.filesystem.empty());
    EXPECT_FALSE(sysinfo::network_interfaces().empty());
    EXPECT_FALSE(sysinfo::mount_points().empty());
}

TEST_F(SysinfoTest, CpuInfo_X86Fields_PopulatedOnX86Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.x86.family.empty());
    EXPECT_FALSE(cpu.x86.model.empty());
    EXPECT_FALSE(cpu.x86.stepping.empty());
    EXPECT_FALSE(cpu.x86.revision.empty());
    EXPECT_GT(cpu.x86.model_id, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_ArmFields_PopulatedOnArm64Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_ARM)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.arm.architecture.empty());
    EXPECT_FALSE(cpu.arm.part.empty());
    EXPECT_FALSE(cpu.arm.variant.empty());
    EXPECT_FALSE(cpu.arm.revision.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_RiscvFields_PopulatedOnRiscvLinux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_RISCV)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.riscv.isa.empty());
    EXPECT_FALSE(cpu.riscv.uarch.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_LoongarchFields_PopulatedOnLoongarchLinux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_LOONGARCH)
    if (!cpuinfo_has_loongarch_fields()) {
        GTEST_SKIP() << "host /proc/cpuinfo does not expose LoongArch fields (qemu-user or container)";
    }
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_FALSE(cpu.loongarch.family.empty());
    EXPECT_FALSE(cpu.loongarch.revision.empty());
    EXPECT_FALSE(cpu.loongarch.isa.empty());
    EXPECT_GT(cpu.loongarch.tlb_entries, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_RiscvFields_DefaultOnOtherArchitectures) {
#if defined(NEFORCE_PLATFORM_LINUX) && !defined(NEFORCE_ARCH_RISCV)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.riscv.isa.empty());
    EXPECT_TRUE(cpu.riscv.mvendorid.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_LoongarchFields_DefaultOnOtherArchitectures) {
#if defined(NEFORCE_PLATFORM_LINUX) && !defined(NEFORCE_ARCH_LOONGARCH)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.loongarch.family.empty());
    EXPECT_EQ(cpu.loongarch.tlb_entries, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_X86Fields_DefaultOnArm64Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_ARM64)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.x86.family.empty());
    EXPECT_TRUE(cpu.x86.model.empty());
    EXPECT_TRUE(cpu.x86.code_name.empty());
    EXPECT_EQ(cpu.x86.model_id, 0U);
#endif
}

TEST_F(SysinfoTest, CpuInfo_ArmFields_DefaultOnX86Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    const auto& cpu = sysinfo::instance().get_cpu_info();
    EXPECT_TRUE(cpu.arm.architecture.empty());
    EXPECT_TRUE(cpu.arm.part.empty());
    EXPECT_TRUE(cpu.arm.core_name.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_Features_NonEmptyOnArm64) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_ARM64)
    sysinfo& inst = sysinfo::instance();
    EXPECT_FALSE(inst.get_cpu_info().features.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_Vendor_NonEmptyOnX86Linux) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_X86)
    sysinfo& inst = sysinfo::instance();
    EXPECT_FALSE(inst.get_cpu_info().vendor.empty());
#endif
}

TEST_F(SysinfoTest, CpuInfo_CoreTypeCounts_ConsistentWithLogicalProcessors) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();
    if (cpu.pcore_count != 0 || cpu.ecore_count != 0) {
        EXPECT_LE(static_cast<uint64_t>(cpu.pcore_count) + cpu.ecore_count, cpu.logical_processors);
    }
}

TEST_F(SysinfoTest, HardwareInfo_LlcRingMatchesL3) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu = inst.get_cpu_info();
    const auto& hardware = inst.get_hardware_info();
    if (cpu.l3_kib != 0) {
        EXPECT_FALSE(hardware.memory.llc_ring.empty());
    }
}

TEST_F(SysinfoTest, HardwareInfo_DmiFields_AreConsistent) {
    sysinfo& inst = sysinfo::instance();
    const auto& hardware = inst.get_hardware_info();
    if (!hardware.bios.brand.empty()) {
        EXPECT_FALSE(hardware.bios.version.empty());
        EXPECT_FALSE(hardware.bios.date.empty());
    }
    if (!hardware.board.model.empty()) {
        EXPECT_FALSE(hardware.board.vendor.empty());
    }
}

TEST_F(SysinfoTest, HardwareInfo_MemoryModules_AreConsistentWhenReadable) {
    sysinfo& inst = sysinfo::instance();
    const auto& memory = inst.get_hardware_info().memory;
    if (memory.module_count != 0) {
        EXPECT_FALSE(memory.channel.empty());
        if (!memory.type.empty()) {
            EXPECT_GT(memory.rated_mts, 0U);
            EXPECT_GT(memory.configured_mts, 0U);
        }
    }
}

TEST_F(SysinfoTest, GetOsVersionInfo_Build_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_GE(os.build, 0);
}

TEST_F(SysinfoTest, GetOsVersionInfo_Minor_NonNegative) {
    sysinfo& inst = sysinfo::instance();
    const auto& os = inst.get_os_version_info();

    EXPECT_GE(os.minor, 0);
}

TEST_F(SysinfoTest, GetSystemInfo_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    const auto& info1 = inst.get_system_info();
    const auto& info2 = inst.get_system_info();

    EXPECT_EQ(info1.processor_numbers, info2.processor_numbers);
    EXPECT_EQ(info1.page_size, info2.page_size);
    EXPECT_EQ(info1.allocation_granularity, info2.allocation_granularity);
}

TEST_F(SysinfoTest, MemoryStatus_ConsistentAcrossCalls) {
    const auto mem1 = sysinfo::memory_status();
    const auto mem2 = sysinfo::memory_status();

    EXPECT_EQ(mem1.total_physical, mem2.total_physical);
}

TEST_F(SysinfoTest, GetCpuInfo_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu1 = inst.get_cpu_info();
    const auto& cpu2 = inst.get_cpu_info();

    EXPECT_EQ(cpu1.vendor, cpu2.vendor);
    EXPECT_EQ(cpu1.brand, cpu2.brand);
    EXPECT_EQ(cpu1.cores, cpu2.cores);
}

TEST_F(SysinfoTest, GetOsVersionInfo_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    const auto& os1 = inst.get_os_version_info();
    const auto& os2 = inst.get_os_version_info();

    EXPECT_EQ(os1.major, os2.major);
    EXPECT_EQ(os1.minor, os2.minor);
    EXPECT_EQ(os1.build, os2.build);
    EXPECT_EQ(os1.product_name, os2.product_name);
}

TEST_F(SysinfoTest, GetArchitecture_ConsistentAcrossCalls) {
    sysinfo& inst = sysinfo::instance();
    auto arch1 = inst.get_architecture();
    auto arch2 = inst.get_architecture();

    EXPECT_EQ(arch1, arch2);
}

TEST_F(SysinfoTest, MemoryInfo_PhysicalMemoryUsage_ZeroTotal_ReturnsZero) {
    sysinfo::memory_info mem{};
    mem.total_physical = 0;
    mem.available_physical = 100;
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 0.0);
}

TEST_F(SysinfoTest, MemoryInfo_PhysicalMemoryUsage_AllAvailable_ReturnsZero) {
    sysinfo::memory_info mem{};
    mem.total_physical = 1024;
    mem.available_physical = 1024;
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 0.0);
}

TEST_F(SysinfoTest, MemoryInfo_PhysicalMemoryUsage_NoneAvailable_ReturnsHundred) {
    sysinfo::memory_info mem{};
    mem.total_physical = 1024;
    mem.available_physical = 0;
    EXPECT_DOUBLE_EQ(mem.physical_memory_usage(), 100.0);
}

TEST_F(SysinfoTest, Refresh_MultipleTimes_NoThrow) {
    sysinfo& inst = sysinfo::instance();
    for (int i = 0; i < 3; ++i) {
        EXPECT_NO_THROW(inst.refresh());
        EXPECT_TRUE(inst.is_initialized());
    }
}

TEST_F(SysinfoTest, ProcessCount_AfterRefresh_StillReturnsPositive) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    uint32_t count = sysinfo::process_count();
#ifdef NEFORCE_PLATFORM_MACOS
    if (count == 0) {
        GTEST_SKIP() << "process enumeration is unavailable in this macOS environment";
    }
#endif
    EXPECT_GT(count, 0);
}

TEST_F(SysinfoTest, CpuUsage_AfterRefresh_StillReturnsValid) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    float64_t usage = sysinfo::cpu_usage();
    EXPECT_GE(usage, 0.0);
    EXPECT_LE(usage, 100.0);
}

TEST_F(SysinfoTest, GetNumaInfo_DoesNotCrash) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    SUCCEED();
}

TEST_F(SysinfoTest, NumaInfo_NodeIdsUnique) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            EXPECT_NE(nodes[i].node_id, nodes[j].node_id);
        }
    }
}

TEST_F(SysinfoTest, NumaInfo_CoreCountMatchesCoreList) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        EXPECT_EQ(node.core_count, static_cast<uint32_t>(node.core_list.size()));
    }
}

TEST_F(SysinfoTest, NumaInfo_CoreMaskConsistentWithCoreList) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        for (uint32_t core: node.core_list) {
            if (core < 64) {
                EXPECT_NE(node.core_mask & (uint64_t(1) << core), 0);
            }
        }
        for (uint32_t bit = 0; bit < 64; ++bit) {
            if ((node.core_mask >> bit) & 1) {
                bool found = false;
                for (uint32_t core: node.core_list) {
                    if (core == bit) {
                        found = true;
                        break;
                    }
                }
                EXPECT_TRUE(found) << "core_mask bit " << bit << " not in core_list";
            }
        }
    }
}

TEST_F(SysinfoTest, NumaInfo_CoresWithinValidRange) {
    sysinfo& inst = sysinfo::instance();
#ifdef NEFORCE_PLATFORM_LINUX
    uint32_t max_cpu_id = 0;
    bool has_possible = false;
    file possible(path("/sys/devices/system/cpu/possible"), false, file_access::read);
    if (possible.is_opened()) {
        const string content = possible.read().trim_right();
        size_t position = 0;
        string_view token;
        while (getline(content.view(), position, token, [](char c) { return c == ','; })) {
            if (token.empty()) {
                continue;
            }
            const auto dash = token.find('-');
            uint32_t end_cpu = 0;
            if (dash != string::npos) {
                static_cast<void>(to_uint32(token.substr(0, dash)));
                end_cpu = to_uint32(token.substr(dash + 1));
            } else {
                end_cpu = to_uint32(token);
            }
            if (!has_possible || end_cpu > max_cpu_id) {
                max_cpu_id = end_cpu;
            }
            has_possible = true;
        }
    }
    if (!has_possible) {
        const uint32_t max_cores = inst.get_cpu_info().logical_processors;
        for (const auto& node: inst.get_numa_info()) {
            for (uint32_t core: node.core_list) {
                EXPECT_LT(core, max_cores);
            }
        }
        return;
    }

    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        for (uint32_t core: node.core_list) {
            EXPECT_LE(core, max_cpu_id);
        }
    }
#else
    const auto& cpu_info = inst.get_cpu_info();
    const uint32_t max_cores = cpu_info.logical_processors;
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        for (uint32_t core: node.core_list) {
            EXPECT_LT(core, max_cores);
        }
    }
#endif
}

TEST_F(SysinfoTest, NumaInfo_TotalCoresLessOrEqualLogicalProcessors) {
    sysinfo& inst = sysinfo::instance();
    const auto& cpu_info = inst.get_cpu_info();
    const uint32_t total_logical = cpu_info.logical_processors;
    const auto& nodes = inst.get_numa_info();
    uint32_t total_cores = 0;
    for (const auto& node: nodes) {
        total_cores += node.core_count;
    }
    EXPECT_LE(total_cores, total_logical);
}

TEST_F(SysinfoTest, NumaInfo_CrossNodeCoresUnique) {
    sysinfo& inst = sysinfo::instance();
    const auto& nodes = inst.get_numa_info();
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            for (uint32_t core_i: nodes[i].core_list) {
                for (uint32_t core_j: nodes[j].core_list) {
                    EXPECT_NE(core_i, core_j) << "Core " << core_i << " appears in both node " << nodes[i].node_id
                                              << " and node " << nodes[j].node_id;
                }
            }
        }
    }
}

TEST_F(SysinfoTest, NumaInfo_AfterRefresh_Consistent) {
    sysinfo& inst = sysinfo::instance();
    inst.refresh();
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        EXPECT_EQ(node.core_count, static_cast<uint32_t>(node.core_list.size()));
        for (uint32_t core: node.core_list) {
            if (core < 64) {
                EXPECT_NE(node.core_mask & (uint64_t(1) << core), 0);
            }
        }
    }
}

TEST_F(SysinfoTest, GetDiskInfo_CurrentDirectory_ReturnsValidData) {
    const auto info = sysinfo::disk_status();
#ifdef NEFORCE_PLATFORM_MACOS
    if (info.filesystem.empty()) {
        GTEST_SKIP() << "filesystem name is unavailable in this macOS environment";
    }
#endif
    EXPECT_FALSE(info.path.empty());
    EXPECT_GT(info.total_bytes, 0U);
    EXPECT_LE(info.free_bytes, info.total_bytes);
    EXPECT_LE(info.available_bytes, info.free_bytes);
    EXPECT_EQ(info.used_bytes, info.total_bytes - info.free_bytes);
    EXPECT_FALSE(info.filesystem.empty());
}

TEST_F(SysinfoTest, GetDiskInfo_ExplicitPath_ReturnsRequestedPath) {
    const string path = environment::current_directory();
    const auto info = sysinfo::disk_status(path);
    EXPECT_EQ(info.path, path);
    EXPECT_GT(info.total_bytes, 0U);
}

TEST_F(SysinfoTest, GetDiskInfo_NonexistentPath_ReturnsZero) {
    const auto info = sysinfo::disk_status("/nonexistent_neforce_disk_path_12345");
    EXPECT_EQ(info.total_bytes, 0U);
    EXPECT_EQ(info.used_bytes, 0U);
    EXPECT_TRUE(info.filesystem.empty());
}

TEST_F(SysinfoTest, DiskInfo_UsagePercent_WithinRange) {
    const auto info = sysinfo::disk_status();
    EXPECT_GE(info.usage_percent(), 0.0);
    EXPECT_LE(info.usage_percent(), 100.0);
}

TEST_F(SysinfoTest, NetworkInterfaces_EntriesAreConsistent) {
    const auto interfaces = sysinfo::network_interfaces();
    ASSERT_FALSE(interfaces.empty());
    for (const auto& iface: interfaces) {
        EXPECT_FALSE(iface.name.empty());
        if (!iface.mac.empty()) {
            EXPECT_NE(iface.mac.find(':'), string::npos);
        }
        if (!iface.address.empty() && iface.address.find(':') == string::npos) {
            EXPECT_LE(iface.prefix_length, 32);
        }
        if (!iface.address.empty() && iface.address.find(':') != string::npos) {
            EXPECT_LE(iface.prefix_length, 128);
        }
    }
}

TEST_F(SysinfoTest, NetworkInterfaces_NamesUnique) {
    const auto interfaces = sysinfo::network_interfaces();
    for (size_t i = 0; i < interfaces.size(); ++i) {
        for (size_t j = i + 1; j < interfaces.size(); ++j) {
            EXPECT_NE(interfaces[i].name, interfaces[j].name);
        }
    }
}

TEST_F(SysinfoTest, NetworkInterfaces_HasLoopback) {
    bool found = false;
    for (const auto& iface: sysinfo::network_interfaces()) {
        if (iface.is_loopback) {
            found = true;
            EXPECT_TRUE(iface.address.empty() || iface.address == "127.0.0.1" || iface.address == "::1" ||
                        iface.address.starts_with("127.") || iface.address.starts_with("fe80:") ||
                        iface.address.starts_with("::"));
            break;
        }
    }
#ifdef NEFORCE_PLATFORM_MACOS
    if (!found) {
        GTEST_SKIP() << "loopback interfaces are unavailable in this macOS environment";
    }
#endif
    EXPECT_TRUE(found);
}

TEST_F(SysinfoTest, MountPoints_EntriesAreConsistent) {
    const auto mounts = sysinfo::mount_points();
#ifdef NEFORCE_PLATFORM_MACOS
    if (mounts.empty()) {
        GTEST_SKIP() << "mount table is unavailable in this macOS environment";
    }
#endif
    ASSERT_FALSE(mounts.empty());
    for (const auto& mount: mounts) {
        EXPECT_FALSE(mount.target.empty());
        EXPECT_FALSE(mount.filesystem.empty());
        EXPECT_LE(mount.available_bytes, mount.free_bytes);
        EXPECT_LE(mount.free_bytes, mount.total_bytes);
    }
}

TEST_F(SysinfoTest, Hostname_NonEmpty) { EXPECT_FALSE(sysinfo::instance().get_hostname().empty()); }

TEST_F(SysinfoTest, CpuUsage_TwoSamplesWithinRange) {
    const auto first = sysinfo::cpu_usage();
    EXPECT_GE(first, 0.0);
    this_thread::sleep_for(milliseconds(20));
    const auto second = sysinfo::cpu_usage();
    EXPECT_GE(second, 0.0);
    EXPECT_LE(second, 100.0);
}

TEST_F(SysinfoTest, NetworkInterfaces_HaveLinkStats) {
    const auto interfaces = sysinfo::network_interfaces();
    ASSERT_FALSE(interfaces.empty());
    bool has_mtu = false;
    for (const auto& iface: interfaces) {
        EXPECT_FALSE(iface.operstate.empty());
        if (iface.mtu > 0) {
            has_mtu = true;
        }
    }
#ifdef NEFORCE_PLATFORM_MACOS
    if (!has_mtu) {
        GTEST_SKIP() << "interface MTU statistics are unavailable in this macOS environment";
    }
#endif
    EXPECT_TRUE(has_mtu);
}

TEST_F(SysinfoTest, CpuUsagePerCore_ReturnsSamples) {
    const auto first = sysinfo::cpu_usage_per_core();
    EXPECT_LE(first.size(), static_cast<size_t>(sysinfo::instance().get_cpu_info().logical_processors));
    this_thread::sleep_for(milliseconds(20));
    const auto second = sysinfo::cpu_usage_per_core();
    EXPECT_FALSE(second.empty());
    for (const auto value: second) {
        EXPECT_GE(value, 0.0);
    }
}

TEST_F(SysinfoTest, CpuBreakdown_SumsToHundred) {
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    this_thread::sleep_for(milliseconds(20));
    const auto value = sysinfo::cpu_usage_breakdown();
    const double total = value.user + value.nice + value.system + value.idle + value.iowait + value.irq +
                         value.softirq + value.steal + value.guest + value.guest_nice;
#ifdef NEFORCE_PLATFORM_MACOS
    if (total == 0.0) {
        GTEST_SKIP() << "CPU tick counters are unavailable in this macOS environment";
    }
#endif
    EXPECT_GE(total, 95.0);
    EXPECT_LE(total, 105.0);
    EXPECT_GE(value.idle, 0.0);
    EXPECT_LE(value.idle, 100.0 + 1e-9);
}

TEST_F(SysinfoTest, PressureStatus_ReturnsSupportedResources) {
    const auto values = sysinfo::pressure_status();
#ifdef NEFORCE_PLATFORM_LINUX
    if (values.empty()) {
        GTEST_SKIP() << "PSI is not enabled in this kernel";
    }
    for (const auto& value: values) {
        EXPECT_FALSE(value.resource.empty());
        EXPECT_TRUE(value.available);
        EXPECT_GE(value.some_avg10, 0.0);
        EXPECT_GE(value.some_avg60, 0.0);
        EXPECT_GE(value.some_avg300, 0.0);
        EXPECT_GE(value.full_avg10, 0.0);
        EXPECT_GE(value.full_avg60, 0.0);
        EXPECT_GE(value.full_avg300, 0.0);
    }
#else
    EXPECT_TRUE(values.empty());
#endif
}

TEST_F(SysinfoTest, DiskIoRates_ReturnsDevices) {
    static_cast<void>(sysinfo::disk_io_rates());
    this_thread::sleep_for(milliseconds(20));
    const auto values = sysinfo::disk_io_rates();
#ifdef NEFORCE_PLATFORM_MACOS
    if (values.empty()) {
        GTEST_SKIP() << "disk I/O statistics are unavailable in this macOS environment";
    }
#endif
    EXPECT_FALSE(values.empty());
    for (const auto& value: values) {
        EXPECT_FALSE(value.name.empty());
        EXPECT_GE(value.read_bytes_per_second, 0.0);
        EXPECT_GE(value.write_bytes_per_second, 0.0);
        EXPECT_GE(value.busy_percent, 0.0);
        EXPECT_LE(value.busy_percent, 100.0);
    }
}

TEST_F(SysinfoTest, BatteryStatus_IsConsistent) {
    const auto info = sysinfo::battery_status();
    EXPECT_FALSE(info.status.empty());
    if (info.present) {
        EXPECT_GE(info.charge_percent, 0.0);
        EXPECT_LE(info.charge_percent, 100.0);
        if (info.full_capacity_mwh >= 0.0 && info.full_capacity_mwh > 0.0) {
            EXPECT_GE(info.capacity_mwh, 0.0);
            EXPECT_LE(info.capacity_mwh, info.full_capacity_mwh + 1.0);
        }
    } else {
        EXPECT_EQ(info.charge_percent, -1.0);
        EXPECT_EQ(info.status, "unknown");
    }
}

TEST_F(SysinfoTest, NetworkInterfacesReturnsList) {
    auto ifaces = sysinfo::network_interfaces();
    SUCCEED();
}

TEST_F(SysinfoTest, UptimeSecondsPositive) {
    uint64_t uptime = sysinfo::uptime_seconds();
    EXPECT_GT(uptime, 0u);
}

namespace {
    bool uppercase_hex_digit(const char value) {
        return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'F');
    }
} // namespace

TEST_F(SysinfoTest, NetworkInterfaces_MacAddressIsSixUppercaseOctets) {
    bool has_mac = false;
    for (const auto& iface: sysinfo::network_interfaces()) {
        if (iface.mac.empty()) {
            continue;
        }
        has_mac = true;
        EXPECT_EQ(iface.mac.size(), 17U);
        EXPECT_FALSE(iface.mac.starts_with(":"));
        for (size_t index = 0; index < iface.mac.size(); ++index) {
            if (index % 3 == 2) {
                EXPECT_EQ(iface.mac[index], ':');
            } else {
                EXPECT_TRUE(uppercase_hex_digit(iface.mac[index]));
            }
        }
    }
    if (!has_mac) {
        GTEST_SKIP() << "no interface exposes a MAC address";
    }
}

#ifdef NEFORCE_PLATFORM_LINUX

namespace {
    string single_core_stat(const int core, const int user, const int system, const int idle) {
        return "cpu" + to_string(core) + " " + to_string(user) + " 0 " + to_string(system) + " " + to_string(idle) +
               " 0 0 0 0 0 0\n";
    }

    string per_core_stat(const int user, const int system, const int idle, const bool with_short) {
        string text = "cpu  0 0 0 0 0 0 0 0 0 0\ncpu\ncpu:\n";
        for (int core = 0; core < 10; ++core) {
            text += single_core_stat(core, user, system, idle);
        }
        if (with_short) {
            text += "cpu0\n";
        }
        return text;
    }

    string diskstat_line(const uint64_t read_sectors, const uint64_t write_sectors, const uint64_t busy_ms) {
        return "   8 0 sdz 10 0 " + to_string(read_sectors) + " 0 20 0 " + to_string(write_sectors) + " 0 0 " +
               to_string(busy_ms) + " 0 0 0 0 0 0\n";
    }

    bool contains_mount_target(const vector<sysinfo::mount_point>& mounts, const string& target) {
        for (const auto& mount: mounts) {
            if (mount.target == target) {
                return true;
            }
        }
        return false;
    }
} // namespace

TEST_F(SysinfoTest, NetworkInterfaces_Ipv6PrefixMatchesProcNet) {
    file inet6(path("/proc/net/if_inet6"), false, file_access::read, file_shared::share_read_write);
    if (!inet6.is_opened()) {
        GTEST_SKIP() << "/proc/net/if_inet6 is unavailable";
    }
    struct expected_prefix {
        string name;
        uint32_t prefix;
    };
    vector<expected_prefix> expected;
    const string text = inet6.read();
    size_t position = 0;
    string line;
    while (getline(text.view(), position, line)) {
        const auto parts = line.split(" \t");
        if (parts.size() < 6) {
            continue;
        }
        expected.push_back(expected_prefix{parts[5], to_uint32(parts[2].view())});
    }
    bool checked = false;
    for (const auto& iface: sysinfo::network_interfaces()) {
        if (iface.address.empty() || iface.address.find(':') == string::npos) {
            continue;
        }
        bool has_expected = false;
        bool matched = false;
        for (size_t index = 0; index < expected.size(); ++index) {
            if (expected[index].name != iface.name) {
                continue;
            }
            has_expected = true;
            if (expected[index].prefix == iface.prefix_length) {
                matched = true;
                break;
            }
        }
        if (!has_expected) {
            continue;
        }
        checked = true;
        EXPECT_TRUE(matched) << "interface " << iface.name.data() << " prefix " << iface.prefix_length;
    }
    if (!checked) {
        GTEST_SKIP() << "no IPv6 interface address is available";
    }
}

TEST_F(SysinfoFakeTest, CpuInfoWithoutCoreCountUsesLogicalProcessors) {
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: Fake CPU @ 2.00GHz\n"
                                       "flags\t\t: fpu sse sse2\n"
                                       "cpu MHz\t\t: 2000.000\n");
    auto& inst = sysinfo::instance();
    inst.refresh();
    const auto& cpu = inst.get_cpu_info();
    EXPECT_GT(cpu.logical_processors, 0U);
    EXPECT_EQ(cpu.cores, cpu.logical_processors);
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuInfoParsesSecondProcessorWhenFirstFrequencyIsMissing) {
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: First Model\n"
                                       "flags\t\t: fpu sse2\n"
                                       "cpu MHz\t\t: 0.000\n"
                                       "cpu cores\t: 4\n"
                                       "\n"
                                       "processor\t: 1\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: Second Model\n"
                                       "flags\t\t: fpu sse2\n"
                                       "cpu MHz\t\t: 5000.000\n"
                                       "cpu cores\t: 6\n");
    auto& inst = sysinfo::instance();
    inst.refresh();
    EXPECT_EQ(inst.get_cpu_info().brand, "Second Model");
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuInfoParsesSecondProcessorWhenFirstCoreCountIsMissing) {
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: First Model\n"
                                       "flags\t\t: fpu sse2\n"
                                       "cpu MHz\t\t: 3000.000\n"
                                       "cpu cores\t: 0\n"
                                       "\n"
                                       "processor\t: 1\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: Second Model\n"
                                       "flags\t\t: fpu sse2\n"
                                       "cpu MHz\t\t: 4000.000\n"
                                       "cpu cores\t: 4\n");
    auto& inst = sysinfo::instance();
    inst.refresh();
    EXPECT_EQ(inst.get_cpu_info().brand, "Second Model");
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuInfoEmptyOrMissingFallsBackToSysconf) {
    auto& inst = sysinfo::instance();
    fake_sysinfo_file("/proc/cpuinfo", "");
    inst.refresh();
    EXPECT_GT(inst.get_cpu_info().cores, 0U);
    EXPECT_GT(inst.get_cpu_info().logical_processors, 0U);

    fake_sysinfo_missing("/proc/cpuinfo");
    inst.refresh();
    EXPECT_GT(inst.get_cpu_info().cores, 0U);
    EXPECT_GT(inst.get_cpu_info().logical_processors, 0U);
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuFrequencyFallsBackToSysfs) {
    auto& inst = sysinfo::instance();
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: No Clock CPU\n"
                                       "flags\t\t: fpu sse2\n"
                                       "cpu MHz\t\t: 0.000\n");

    fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq", "4000000\n");
    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "3500000\n");
    inst.refresh();
    EXPECT_EQ(inst.get_cpu_info().max_mhz, 4000U);
    EXPECT_EQ(inst.get_cpu_info().current_mhz, 3500U);

    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", "   \n");
    inst.refresh();
    EXPECT_EQ(inst.get_cpu_info().max_mhz, 4000U);

    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", "3000000\n");
    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "2500000\n");
    inst.refresh();
    EXPECT_EQ(inst.get_cpu_info().max_mhz, 3000U);
    EXPECT_EQ(inst.get_cpu_info().current_mhz, 2500U);
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, NumaCoreListParsesRangesAndSkipsMissingNodes) {
    fake_sysinfo_file("/sys/devices/system/node/node0/cpulist", ",64,0-1,3\n");
    fake_sysinfo_missing("/sys/devices/system/node/node1/cpulist");
    auto& inst = sysinfo::instance();
    inst.refresh();
    const auto& nodes = inst.get_numa_info();
    ASSERT_EQ(nodes.size(), 1U);
    EXPECT_EQ(nodes[0].node_id, 0U);
    ASSERT_EQ(nodes[0].core_list.size(), 4U);
    EXPECT_EQ(nodes[0].core_list[0], 64U);
    EXPECT_EQ(nodes[0].core_list[1], 0U);
    EXPECT_EQ(nodes[0].core_list[2], 1U);
    EXPECT_EQ(nodes[0].core_list[3], 3U);
    EXPECT_EQ(nodes[0].core_count, 4U);
    EXPECT_EQ(nodes[0].core_mask, (uint64_t{1} << 0) | (uint64_t{1} << 1) | (uint64_t{1} << 3));
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, MountPointsDecodeOctalEscapesAndKeepFourFieldEntries) {
    fake_sysinfo_file("/proc/mounts", "src1 /mnt/a\\040b ext4 rw 0 0\n"
                                      "src2 /mnt/c\\701d ext4 rw 0 0\n"
                                      "src3 /mnt/e\\100f ext4 rw 0 0\n"
                                      "src4 /mnt/g\\177h ext4 rw 0 0\n"
                                      "src5 /mnt/x\\/01y ext4 rw 0 0\n"
                                      "src6 /mnt/x\\800y ext4 rw 0 0\n"
                                      "src7 /mnt/x\\080y ext4 rw 0 0\n"
                                      "src8 /mnt/x\\008y ext4 rw 0 0\n"
                                      "src9 /mnt/x\\0/0y ext4 rw 0 0\n"
                                      "src10 /mnt/x\\00/y ext4 rw 0 0\n"
                                      "src11 /mnt/x\\12 ext4 rw 0 0\n"
                                      "four /mnt/four ext4 ro\n"
                                      "short /mnt short\n");
    const auto mounts = sysinfo::mount_points();
    string expected_701 = "/mnt/c";
    expected_701.push_back(static_cast<char>(0xC1));
    expected_701 += "d";
    string expected_177 = "/mnt/g";
    expected_177.push_back(static_cast<char>(0x7F));
    expected_177 += "h";
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/a b"));
    EXPECT_TRUE(contains_mount_target(mounts, expected_701));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/e@f"));
    EXPECT_TRUE(contains_mount_target(mounts, expected_177));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/x\\/01y"));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/x\\800y"));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/x\\080y"));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/x\\008y"));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/x\\0/0y"));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/x\\00/y"));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/x\\12"));
    EXPECT_TRUE(contains_mount_target(mounts, "/mnt/four"));
}

TEST_F(SysinfoFakeTest, DiskStatusUsesLastDuplicateMountEntry) {
    fake_sysinfo_file("/proc/mounts", "/dev/one / autofs rw 0 0\n"
                                      "/dev/two / ext4 rw 0 0\n"
                                      "/dev/three / xfs rw 0 0\n");
    const auto info = sysinfo::disk_status("/");
    EXPECT_EQ(info.filesystem, "xfs");
}

TEST_F(SysinfoFakeTest, MemoryStatusParsesMeminfoFields) {
    fake_sysinfo_file("/proc/meminfo", "MemTotal:       2048 kB\n"
                                       "MemAvailable:   1024 kB\n"
                                       "Cached:          100 kB\n"
                                       "SReclaimable:     50 kB\n");
    auto mem = sysinfo::memory_status();
    EXPECT_EQ(mem.total_physical, uint64_t{2048} * 1024);
    EXPECT_EQ(mem.available_physical, uint64_t{1024} * 1024);
    EXPECT_EQ(mem.cached_physical, uint64_t{150} * 1024);

    fake_sysinfo_file("/proc/meminfo", "MemTotal: 4096\n"
                                       "MemAvailable: 2048 kB\n");
    mem = sysinfo::memory_status();
    EXPECT_EQ(mem.total_physical, uint64_t{4096} * 1024);
    EXPECT_EQ(mem.available_physical, uint64_t{2048} * 1024);

    fake_sysinfo_file("/proc/meminfo", "MemTotal 123 kB\n"
                                       "MemAvailable:   \n"
                                       "Cached:\n"
                                       "SReclaimable: 7 kB\n");
    mem = sysinfo::memory_status();
    EXPECT_GT(mem.total_physical, 0U);
    EXPECT_EQ(mem.cached_physical, uint64_t{7} * 1024);

    fake_sysinfo_file("/proc/meminfo", "");
    mem = sysinfo::memory_status();
    EXPECT_GT(mem.total_physical, 0U);
}

TEST_F(SysinfoFakeTest, OsReleaseProductNameHandlesQuotedAndUnquotedValues) {
    auto& inst = sysinfo::instance();
    fake_sysinfo_file("/etc/os-release", "PRETTY_NAME=\"Fake Distribution 1.0\"\n");
    inst.refresh();
    EXPECT_NE(inst.get_os_version_info().product_name.find("Fake Distribution 1.0"), string::npos);

    fake_sysinfo_file("/etc/os-release", "PRETTY_NAME=FakeUnquoted\n");
    inst.refresh();
    EXPECT_NE(inst.get_os_version_info().product_name.find("FakeUnquoted"), string::npos);

    fake_sysinfo_file("/etc/os-release", "NAME=NoPrettyName\n");
    inst.refresh();
    EXPECT_FALSE(inst.get_os_version_info().product_name.empty());

    fake_sysinfo_file("/etc/os-release", "");
    inst.refresh();
    EXPECT_FALSE(inst.get_os_version_info().product_name.empty());
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, NetworkStatsReadSysfsBoundaries) {
    auto interfaces = sysinfo::network_interfaces();
    if (interfaces.empty()) {
        GTEST_SKIP() << "no network interfaces are available";
    }
    string name = interfaces[0].name;
    for (size_t index = 0; index < interfaces.size(); ++index) {
        if (!interfaces[index].is_loopback) {
            name = interfaces[index].name;
            break;
        }
    }
    const string base = "/sys/class/net/" + name + "/";
    fake_sysinfo_file(base + "mtu", "1500\n");
    fake_sysinfo_file(base + "speed", "1000000\n");
    fake_sysinfo_file(base + "operstate", "\n");
    fake_sysinfo_file(base + "statistics/rx_bytes", "12345\n");
    fake_sysinfo_file(base + "statistics/tx_bytes", "23456\n");
    fake_sysinfo_file(base + "statistics/rx_packets", "34567\n");
    fake_sysinfo_file(base + "statistics/tx_packets", "45678\n");
    fake_sysinfo_file(base + "statistics/rx_errors", "broken\n");
    fake_sysinfo_file(base + "statistics/tx_errors", "\n");
    fake_sysinfo_file(base + "statistics/rx_dropped", "7\n");
    fake_sysinfo_file(base + "statistics/tx_dropped", "8\n");
    interfaces = sysinfo::network_interfaces();
    bool found = false;
    for (const auto& iface: interfaces) {
        if (iface.name != name) {
            continue;
        }
        found = true;
        EXPECT_EQ(iface.mtu, 1500U);
        EXPECT_EQ(iface.speed_bps, 0U);
        EXPECT_EQ(iface.operstate, iface.is_up ? "up" : "down");
        EXPECT_EQ(iface.rx_bytes, 12345U);
        EXPECT_EQ(iface.tx_bytes, 23456U);
        EXPECT_EQ(iface.rx_packets, 34567U);
        EXPECT_EQ(iface.tx_packets, 45678U);
        EXPECT_EQ(iface.rx_errors, 0U);
        EXPECT_EQ(iface.tx_errors, 0U);
        EXPECT_EQ(iface.rx_dropped, 7U);
        EXPECT_EQ(iface.tx_dropped, 8U);
    }
    ASSERT_TRUE(found);
    fake_sysinfo_file(base + "speed", "1000\n");
    interfaces = sysinfo::network_interfaces();
    for (const auto& iface: interfaces) {
        if (iface.name == name) {
            EXPECT_EQ(iface.speed_bps, uint64_t{1000} * 1000000ULL);
        }
    }
}

TEST_F(SysinfoFakeTest, PressureStatusParsesResourcesAndValues) {
    fake_sysinfo_file("/proc/pressure/cpu", "some avg10=1.25 avg60=2.5 avg300=3.75 total=100\n"
                                            "full avg10=4.0 avg60=5.0 avg300=6.0 total=200\n"
                                            "garbage line\n");
    fake_sysinfo_file("/proc/pressure/memory", "some avg10=1.5\n");
    fake_sysinfo_file("/proc/pressure/io", "");
    const auto values = sysinfo::pressure_status();
    ASSERT_EQ(values.size(), 2U);
    for (const auto& value: values) {
        if (value.resource == "cpu") {
            EXPECT_TRUE(value.available);
            EXPECT_DOUBLE_EQ(value.some_avg10, 1.25);
            EXPECT_DOUBLE_EQ(value.some_avg60, 2.5);
            EXPECT_DOUBLE_EQ(value.some_avg300, 3.75);
            EXPECT_EQ(value.some_total_us, 100U);
            EXPECT_DOUBLE_EQ(value.full_avg10, 4.0);
            EXPECT_DOUBLE_EQ(value.full_avg60, 5.0);
            EXPECT_DOUBLE_EQ(value.full_avg300, 6.0);
            EXPECT_EQ(value.full_total_us, 200U);
        }
        if (value.resource == "memory") {
            EXPECT_TRUE(value.available);
            EXPECT_DOUBLE_EQ(value.some_avg10, 1.5);
            EXPECT_DOUBLE_EQ(value.some_avg60, 0.0);
            EXPECT_DOUBLE_EQ(value.some_avg300, 0.0);
            EXPECT_EQ(value.some_total_us, 0U);
        }
    }
}

TEST_F(SysinfoFakeTest, DiskIoRatesReadsBusyAndCounters) {
    string diskstats = "   7 0 loop0 1 0 2 0 3 0 4 0 5 0 0 0 0 0 0 0\n"
                       "   1 0 ram0 1 0 2 0 3 0 4 0 5 0 0 0 0 0 0 0\n"
                       "   8 0\n";
    diskstats += diskstat_line(100, 50, 1000);
    fake_sysinfo_file("/proc/diskstats", diskstats);
    static_cast<void>(sysinfo::disk_io_rates());
    this_thread::sleep_for(milliseconds(20));
    diskstats = "   7 0 loop0 1 0 2 0 3 0 4 0 5 0 0 0 0 0 0 0\n"
                "   1 0 ram0 1 0 2 0 3 0 4 0 5 0 0 0 0 0 0 0\n"
                "   8 0\n";
    diskstats += diskstat_line(200, 100, 2000);
    fake_sysinfo_file("/proc/diskstats", diskstats);
    const auto values = sysinfo::disk_io_rates();
    bool found = false;
    for (const auto& value: values) {
        EXPECT_NE(value.name, "loop0");
        EXPECT_NE(value.name, "ram0");
        if (value.name == "sdz") {
            found = true;
            EXPECT_GT(value.read_bytes_per_second, 0.0);
            EXPECT_GT(value.busy_percent, 0.0);
            EXPECT_LE(value.busy_percent, 100.0);
        }
    }
    ASSERT_TRUE(found);
    clear_fake_sysinfo_files();
}

TEST_F(SysinfoFakeTest, CpuUsageUsesStatDeltas) {
    fake_sysinfo_file("/proc/stat", "cpu 100 0 0 100 0 0 0 0 0 0\n");
    static_cast<void>(sysinfo::cpu_usage());
    fake_sysinfo_file("/proc/stat", "cpu 200 0 0 200 0 0 0 0 0 0\n");
    EXPECT_DOUBLE_EQ(sysinfo::cpu_usage(), 50.0);
    fake_sysinfo_file("/proc/stat", "cpu 300 0 0 200 0 0 0 0 0 0\n");
    EXPECT_DOUBLE_EQ(sysinfo::cpu_usage(), 100.0);
    fake_sysinfo_file("/proc/stat", "cpu 100 0 0 200 0 0 0 0 0 0\n");
    static_cast<void>(sysinfo::cpu_usage());
    fake_sysinfo_file("/proc/stat", "cpu 100 0 0 300 0 0 0 0 0 0\n");
    EXPECT_DOUBLE_EQ(sysinfo::cpu_usage(), 0.0);
    fake_sysinfo_file("/proc/stat", "cpu 1 2 3\n");
    static_cast<void>(sysinfo::cpu_usage());
    fake_sysinfo_file("/proc/stat", "");
    EXPECT_DOUBLE_EQ(sysinfo::cpu_usage(), 0.0);
    fake_sysinfo_file("/proc/stat", "notcpu 1 2 3\n");
    EXPECT_DOUBLE_EQ(sysinfo::cpu_usage(), 0.0);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage());
    static_cast<void>(sysinfo::cpu_usage());
}

TEST_F(SysinfoFakeTest, CpuUsagePerCoreParsesStatBoundaries) {
    fake_sysinfo_file("/proc/stat", per_core_stat(1000, 0, 0, true));
    const auto first = sysinfo::cpu_usage_per_core();
    EXPECT_EQ(first.size(), 11U);
    fake_sysinfo_file("/proc/stat", per_core_stat(2000, 1000, 1000, true));
    const auto second = sysinfo::cpu_usage_per_core();
    ASSERT_EQ(second.size(), 11U);
    for (int core = 0; core < 10; ++core) {
        EXPECT_NEAR(second[static_cast<size_t>(core)], 100.0 * 2000.0 / 3000.0, 0.01);
    }
    EXPECT_NEAR(second[10], 0.0, 0.0001);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_per_core());
    static_cast<void>(sysinfo::cpu_usage_per_core());
}

TEST_F(SysinfoFakeTest, CpuUsagePerCoreHandlesIdleBoundariesAndRollback) {
    fake_sysinfo_file("/proc/stat", single_core_stat(1, 0, 0, 10));
    static_cast<void>(sysinfo::cpu_usage_per_core());
    fake_sysinfo_file("/proc/stat", single_core_stat(1, 100, 0, 10));
    auto values = sysinfo::cpu_usage_per_core();
    ASSERT_EQ(values.size(), 1U);
    EXPECT_DOUBLE_EQ(values[0], 100.0);

    fake_sysinfo_file("/proc/stat", single_core_stat(1, 20, 0, 10));
    values = sysinfo::cpu_usage_per_core();
    ASSERT_EQ(values.size(), 1U);
    EXPECT_DOUBLE_EQ(values[0], 0.0);

    fake_sysinfo_file("/proc/stat", single_core_stat(1, 50, 0, 5));
    values = sysinfo::cpu_usage_per_core();
    ASSERT_EQ(values.size(), 1U);
    EXPECT_DOUBLE_EQ(values[0], 0.0);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_per_core());
    static_cast<void>(sysinfo::cpu_usage_per_core());
}

TEST_F(SysinfoFakeTest, CpuUsageBreakdownHandlesFourFields) {
    fake_sysinfo_file("/proc/stat", "cpu 100 0 0 100\n");
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    fake_sysinfo_file("/proc/stat", "cpu 200 0 0 200\n");
    const auto value = sysinfo::cpu_usage_breakdown();
    EXPECT_NEAR(value.user, 50.0, 0.001);
    EXPECT_NEAR(value.idle, 50.0, 0.001);
    EXPECT_NEAR(value.system, 0.0, 0.001);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    static_cast<void>(sysinfo::cpu_usage_breakdown());
}

TEST_F(SysinfoFakeTest, CpuUsageBreakdownSubtractsGuestTime) {
    fake_sysinfo_file("/proc/stat", "cpu 1000 0 0 0 0 0 0 0 100 0\n");
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    fake_sysinfo_file("/proc/stat", "cpu 2000 0 0 0 0 0 0 0 300 0\n");
    const auto value = sysinfo::cpu_usage_breakdown();
    EXPECT_NEAR(value.user, 80.0, 0.001);
    EXPECT_NEAR(value.guest, 20.0, 0.001);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    static_cast<void>(sysinfo::cpu_usage_breakdown());
}

TEST_F(SysinfoFakeTest, CpuUsageBreakdownRejectsInvalidInput) {
    fake_sysinfo_file("/proc/stat", "");
    auto value = sysinfo::cpu_usage_breakdown();
    EXPECT_DOUBLE_EQ(value.user, 0.0);
    fake_sysinfo_file("/proc/stat", "notcpu 1 2 3 4\n");
    value = sysinfo::cpu_usage_breakdown();
    EXPECT_DOUBLE_EQ(value.user, 0.0);
    fake_sysinfo_file("/proc/stat", "cpu 1 2 3\n");
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    value = sysinfo::cpu_usage_breakdown();
    EXPECT_DOUBLE_EQ(value.user, 0.0);
    fake_sysinfo_file("/proc/stat", "cpu 100 0 0 100\n");
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    value = sysinfo::cpu_usage_breakdown();
    EXPECT_DOUBLE_EQ(value.user, 0.0);
    fake_sysinfo_file("/proc/stat", "cpu 50 0 0 50\n");
    value = sysinfo::cpu_usage_breakdown();
    EXPECT_DOUBLE_EQ(value.user, 0.0);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    static_cast<void>(sysinfo::cpu_usage_breakdown());
}

TEST_F(SysinfoFakeTest, BatteryStatusUsesEnergyNowWhenFullIsZero) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    vector<fake_field> fields = {{"status", "Discharging\n"}, {"energy_now", "1000000\n"}, {"energy_full", "0\n"},
                                 {"power_now", "1000\n"},     {"voltage_now", "0\n"},      {"current_now", "0\n"},
                                 {"capacity", "50\n"}};
    install_power_supply(battery, true, fields, false);
    const auto info = sysinfo::battery_status();
    EXPECT_TRUE(info.present);
    EXPECT_DOUBLE_EQ(info.charge_percent, 50.0);
    EXPECT_EQ(info.remaining_seconds, static_cast<int64_t>(3600000));
    EXPECT_DOUBLE_EQ(info.rate_mw, 1.0);
    EXPECT_DOUBLE_EQ(info.capacity_mwh, 1000.0);
    EXPECT_DOUBLE_EQ(info.full_capacity_mwh, 1000.0);
    EXPECT_EQ(info.status, "discharging");
}

TEST_F(SysinfoFakeTest, BatteryStatusZeroEnergyKeepsUnknownEstimates) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    vector<fake_field> fields = {{"status", "Discharging\n"}, {"energy_now", "0\n"},  {"energy_full", "0\n"},
                                 {"power_now", "1000\n"},     {"voltage_now", "0\n"}, {"current_now", "0\n"},
                                 {"capacity", "50\n"}};
    install_power_supply(battery, true, fields, false);
    const auto info = sysinfo::battery_status();
    EXPECT_TRUE(info.present);
    EXPECT_DOUBLE_EQ(info.charge_percent, 50.0);
    EXPECT_EQ(info.remaining_seconds, static_cast<int64_t>(-1));
    EXPECT_DOUBLE_EQ(info.capacity_mwh, -1.0);
    EXPECT_DOUBLE_EQ(info.full_capacity_mwh, -1.0);
    EXPECT_DOUBLE_EQ(info.rate_mw, 1.0);
    EXPECT_EQ(info.status, "discharging");
}

TEST_F(SysinfoFakeTest, BatteryStatusChargingWithEqualCapacitiesUsesRemainingEnergy) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    vector<fake_field> fields = {{"status", "Charging\n"}, {"energy_now", "1000000\n"}, {"energy_full", "1000000\n"},
                                 {"power_now", "1000\n"},  {"voltage_now", "0\n"},      {"current_now", "0\n"},
                                 {"capacity", "99\n"}};
    install_power_supply(battery, true, fields, true);
    const auto info = sysinfo::battery_status();
    EXPECT_EQ(info.remaining_seconds, static_cast<int64_t>(3600000));
    EXPECT_EQ(info.status, "charging");
    EXPECT_DOUBLE_EQ(info.charge_percent, 99.0);
}

TEST_F(SysinfoFakeTest, BatteryStatusOnAcAtNinetyNinePercentIsFull) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    if (!has_ac_supply()) {
        GTEST_SKIP() << "no AC supply is present";
    }
    vector<fake_field> fields = {{"status", "Full\n"},    {"energy_now", "1000000\n"}, {"energy_full", "1000000\n"},
                                 {"power_now", "1000\n"}, {"voltage_now", "0\n"},      {"current_now", "0\n"},
                                 {"capacity", "99\n"}};
    install_power_supply(battery, true, fields, true);
    const auto info = sysinfo::battery_status();
    EXPECT_EQ(info.status, "full");
    EXPECT_DOUBLE_EQ(info.charge_percent, 99.0);
}

TEST_F(SysinfoFakeTest, BatteryStatusUnknownCapacitySkipsChargePercentage) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    if (!has_ac_supply()) {
        GTEST_SKIP() << "no AC supply is present";
    }
    vector<fake_field> fields = {{"status", "Full\n"},    {"energy_now", "1000000\n"}, {"energy_full", "1000000\n"},
                                 {"power_now", "1000\n"}, {"voltage_now", "0\n"},      {"current_now", "0\n"},
                                 {"capacity", "255\n"}};
    install_power_supply(battery, true, fields, true);
    const auto info = sysinfo::battery_status();
    EXPECT_DOUBLE_EQ(info.charge_percent, -1.0);
    EXPECT_EQ(info.status, "idle");
}

TEST_F(SysinfoFakeTest, BatteryStatusFallsBackToVoltageAndCurrent) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    vector<fake_field> fields = {{"status", "Charging\n"}, {"energy_now", "1000000\n"},  {"energy_full", "3000000\n"},
                                 {"power_now", "0\n"},     {"voltage_now", "1000000\n"}, {"current_now", "1000\n"},
                                 {"capacity", "100\n"}};
    install_power_supply(battery, true, fields, true);
    const auto info = sysinfo::battery_status();
    EXPECT_DOUBLE_EQ(info.rate_mw, 1.0);
    EXPECT_EQ(info.remaining_seconds, static_cast<int64_t>(7200000));
    EXPECT_EQ(info.status, "charging");
    EXPECT_DOUBLE_EQ(info.full_capacity_mwh, 3000.0);
    EXPECT_DOUBLE_EQ(info.charge_percent, 100.0);
}

TEST_F(SysinfoFakeTest, BatteryStatusWithoutBatteryReportsUnknown) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    install_power_supply(battery, false, {}, false);
    const auto info = sysinfo::battery_status();
    EXPECT_FALSE(info.present);
    EXPECT_EQ(info.status, "unknown");
    EXPECT_DOUBLE_EQ(info.charge_percent, -1.0);
    EXPECT_EQ(info.remaining_seconds, static_cast<int64_t>(-1));
    EXPECT_DOUBLE_EQ(info.rate_mw, -1.0);
    EXPECT_DOUBLE_EQ(info.capacity_mwh, -1.0);
    EXPECT_DOUBLE_EQ(info.full_capacity_mwh, -1.0);
}

#endif

#ifdef NEFORCE_PLATFORM_LINUX

namespace {
    class fake_sysconf_scope {
    private:
        bool previous_active_;
        long previous_online_;

    public:
        explicit fake_sysconf_scope(const long online = 0) :
        previous_active_(fake_sysconf_active),
        previous_online_(fake_sysconf_online) {
            fake_sysconf_active = true;
            fake_sysconf_online = online;
        }

        ~fake_sysconf_scope() {
            fake_sysconf_active = previous_active_;
            fake_sysconf_online = previous_online_;
        }

        fake_sysconf_scope(const fake_sysconf_scope&) = delete;
        fake_sysconf_scope& operator=(const fake_sysconf_scope&) = delete;
    };

    class fake_uname_scope {
    private:
        bool previous_active_;
        bool previous_fail_;
        char previous_release_[sizeof(fake_uname_release)];
        char previous_machine_[sizeof(fake_uname_machine)];

    public:
        fake_uname_scope(const string& release, const string& machine, const bool fail = false) :
        previous_active_(fake_uname_active),
        previous_fail_(fake_uname_fail) {
            for (size_t index = 0; index < sizeof(fake_uname_release); ++index) {
                previous_release_[index] = fake_uname_release[index];
                previous_machine_[index] = fake_uname_machine[index];
            }
            fake_uname_active = true;
            fake_uname_fail = fail;
            fake_uname_values(release, machine);
        }

        ~fake_uname_scope() {
            fake_uname_active = previous_active_;
            fake_uname_fail = previous_fail_;
            for (size_t index = 0; index < sizeof(fake_uname_release); ++index) {
                fake_uname_release[index] = previous_release_[index];
                fake_uname_machine[index] = previous_machine_[index];
            }
        }

        fake_uname_scope(const fake_uname_scope&) = delete;
        fake_uname_scope& operator=(const fake_uname_scope&) = delete;
    };

    class fake_realpath_scope {
    private:
        bool previous_active_;
        bool previous_fail_;

    public:
        explicit fake_realpath_scope(const bool fail = true) :
        previous_active_(fake_realpath_active),
        previous_fail_(fake_realpath_fail) {
            fake_realpath_active = true;
            fake_realpath_fail = fail;
        }

        ~fake_realpath_scope() {
            fake_realpath_active = previous_active_;
            fake_realpath_fail = previous_fail_;
        }

        fake_realpath_scope(const fake_realpath_scope&) = delete;
        fake_realpath_scope& operator=(const fake_realpath_scope&) = delete;
    };

    class fake_getcwd_scope {
    private:
        bool previous_active_;
        bool previous_fail_;

    public:
        explicit fake_getcwd_scope(const bool fail = true) :
        previous_active_(fake_getcwd_active),
        previous_fail_(fake_getcwd_fail) {
            fake_getcwd_active = true;
            fake_getcwd_fail = fail;
        }

        ~fake_getcwd_scope() {
            fake_getcwd_active = previous_active_;
            fake_getcwd_fail = previous_fail_;
        }

        fake_getcwd_scope(const fake_getcwd_scope&) = delete;
        fake_getcwd_scope& operator=(const fake_getcwd_scope&) = delete;
    };

    class fake_sysinfo_scope {
    private:
        bool previous_active_;
        bool previous_fail_;

    public:
        explicit fake_sysinfo_scope(const bool fail = true) :
        previous_active_(fake_sysinfo_active),
        previous_fail_(fake_sysinfo_fail) {
            fake_sysinfo_active = true;
            fake_sysinfo_fail = fail;
        }

        ~fake_sysinfo_scope() {
            fake_sysinfo_active = previous_active_;
            fake_sysinfo_fail = previous_fail_;
        }

        fake_sysinfo_scope(const fake_sysinfo_scope&) = delete;
        fake_sysinfo_scope& operator=(const fake_sysinfo_scope&) = delete;
    };

    class fake_access_scope {
    private:
        bool previous_;

    public:
        fake_access_scope() :
        previous_(fake_access_active) {
            fake_access_active = true;
        }

        ~fake_access_scope() { fake_access_active = previous_; }

        fake_access_scope(const fake_access_scope&) = delete;
        fake_access_scope& operator=(const fake_access_scope&) = delete;
    };

    class fake_opendir_scope {
    private:
        bool previous_active_;
        bool previous_fail_;

    public:
        explicit fake_opendir_scope(const bool fail = true) :
        previous_active_(fake_opendir_active),
        previous_fail_(fake_opendir_fail) {
            fake_opendir_active = true;
            fake_opendir_fail = fail;
        }

        ~fake_opendir_scope() {
            fake_opendir_active = previous_active_;
            fake_opendir_fail = previous_fail_;
        }

        fake_opendir_scope(const fake_opendir_scope&) = delete;
        fake_opendir_scope& operator=(const fake_opendir_scope&) = delete;
    };

    class fake_gethostname_scope {
    private:
        bool previous_active_;
        bool previous_fail_;

    public:
        explicit fake_gethostname_scope(const bool fail = true) :
        previous_active_(fake_gethostname_active),
        previous_fail_(fake_gethostname_fail) {
            fake_gethostname_active = true;
            fake_gethostname_fail = fail;
        }

        ~fake_gethostname_scope() {
            fake_gethostname_active = previous_active_;
            fake_gethostname_fail = previous_fail_;
        }

        fake_gethostname_scope(const fake_gethostname_scope&) = delete;
        fake_gethostname_scope& operator=(const fake_gethostname_scope&) = delete;
    };

    class fake_clock_scope {
    private:
        bool previous_;

    public:
        fake_clock_scope() :
        previous_(fake_clock_active) {
            fake_clock_active = true;
        }

        ~fake_clock_scope() { fake_clock_active = previous_; }

        fake_clock_scope(const fake_clock_scope&) = delete;
        fake_clock_scope& operator=(const fake_clock_scope&) = delete;
    };
} // namespace

TEST_F(SysinfoFakeTest, SysconfZeroProcessorsKeepsActiveMaskNonZero) {
    auto& inst = sysinfo::instance();
    uintptr_t mask = 0;
    {
        fake_sysconf_scope scope;
        inst.refresh();
        mask = inst.get_system_info().active_processor_mask;
    }
    inst.refresh();
    EXPECT_NE(mask, 0U);
    EXPECT_EQ(inst.get_system_info().processor_numbers, static_cast<uint32_t>(::sysconf(_SC_NPROCESSORS_ONLN)));
}

TEST_F(SysinfoFakeTest, ZeroElapsedDiskIoKeepsFiniteRates) {
    fake_sysinfo_file("/proc/diskstats", diskstat_line(100, 50, 1000));
    vector<sysinfo::disk_io_info> values;
    {
        fake_clock_scope scope;
        static_cast<void>(sysinfo::disk_io_rates());
        values = sysinfo::disk_io_rates();
    }
    clear_fake_sysinfo_files();
    ASSERT_FALSE(values.empty());
    for (const auto& value: values) {
        EXPECT_GE(value.read_bytes_per_second, 0.0);
        EXPECT_GE(value.write_bytes_per_second, 0.0);
        EXPECT_GE(value.busy_percent, 0.0);
        EXPECT_LE(value.busy_percent, 100.0);
    }
}

#endif

#ifdef NEFORCE_PLATFORM_LINUX

namespace {
    class fake_getifaddrs_scope {
    private:
        bool previous_active_;
        bool previous_fail_;

    public:
        explicit fake_getifaddrs_scope(const bool fail = false) :
        previous_active_(fake_getifaddrs_active),
        previous_fail_(fake_getifaddrs_fail) {
            fake_getifaddrs_active = true;
            fake_getifaddrs_fail = fail;
        }

        ~fake_getifaddrs_scope() {
            fake_getifaddrs_active = previous_active_;
            fake_getifaddrs_fail = previous_fail_;
        }

        fake_getifaddrs_scope(const fake_getifaddrs_scope&) = delete;
        fake_getifaddrs_scope& operator=(const fake_getifaddrs_scope&) = delete;
    };
} // namespace

TEST_F(SysinfoFakeTest, NetworkInterfacesParsesIpv6PrefixAndScopeBoundary) {
    fake_getifaddrs_scope scope;
    const auto interfaces = sysinfo::network_interfaces();
    bool found_link = false;
    bool found_global = false;
    for (const auto& iface: interfaces) {
        if (iface.name == "nfake_link") {
            found_link = true;
            EXPECT_EQ(iface.address, "fe80::2");
            EXPECT_EQ(iface.prefix_length, 64U);
        }
        if (iface.name == "nfake6") {
            found_global = true;
            EXPECT_EQ(iface.address, "2001:db8::1");
            EXPECT_EQ(iface.prefix_length, 128U);
        }
    }
    EXPECT_TRUE(found_link);
    EXPECT_TRUE(found_global);
}

#endif

TEST_F(SysinfoTest, HostNameAndOsVersionGettersMatchState) {
    auto& inst = sysinfo::instance();
    EXPECT_EQ(inst.host_name(), inst.get_hostname());
    const auto version = inst.os_version();
    const auto& info = inst.get_os_version_info();
    EXPECT_EQ(version.major, info.major);
    EXPECT_EQ(version.minor, info.minor);
    EXPECT_EQ(version.build, info.build);
    EXPECT_EQ(version.product_name, info.product_name);
}

#ifdef NEFORCE_PLATFORM_LINUX

namespace {
    string diskstat_named_line(const string& name, const uint64_t read_sectors, const uint64_t write_sectors,
                               const uint64_t busy_ms) {
        return "   8 0 " + name + " 10 0 " + to_string(read_sectors) + " 0 20 0 " + to_string(write_sectors) + " 0 0 " +
               to_string(busy_ms) + " 0 0 0 0 0 0\n";
    }

    class stderr_silencer {
    private:
        int saved_ = -1;
        int null_fd_ = -1;

    public:
        stderr_silencer() {
            saved_ = ::dup(STDERR_FILENO);
            null_fd_ = ::open("/dev/null", O_WRONLY);
            if (saved_ >= 0 && null_fd_ >= 0) {
                (void) ::dup2(null_fd_, STDERR_FILENO);
            }
        }

        ~stderr_silencer() {
            if (saved_ >= 0) {
                (void) ::dup2(saved_, STDERR_FILENO);
                ::close(saved_);
            }
            if (null_fd_ >= 0) {
                ::close(null_fd_);
            }
        }

        stderr_silencer(const stderr_silencer&) = delete;
        stderr_silencer& operator=(const stderr_silencer&) = delete;
    };
} // namespace

TEST_F(SysinfoFakeTest, CpuInfoIgnoresFieldsWithoutColon) {
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\n"
                                       "model name\n"
                                       "flags\n"
                                       "cpu MHz\n"
                                       "cpu cores\n"
                                       "Features\n");
    auto& inst = sysinfo::instance();
    inst.refresh();
    EXPECT_TRUE(inst.is_initialized());
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuInfoParsesFeaturesKeyFallback) {
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: Features CPU\n"
                                       "Features\t: sse2 ssse3\n"
                                       "cpu MHz\t\t: 1000.000\n"
                                       "cpu cores\t: 2\n");
    auto& inst = sysinfo::instance();
    inst.refresh();
    EXPECT_NE(inst.get_cpu_info().features.find("sse2"), string::npos);
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuInfoRiscvParsesFieldsAndHartCount) {
    auto& inst = sysinfo::instance();
    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", "2000000\n");
    fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    {
        fake_uname_scope uname("6.8.0", "x86_64");
        fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\ncpu MHz\t\t: 0.000\n");
        inst.refresh();
        EXPECT_EQ(inst.get_cpu_info().current_mhz, 0U);
        EXPECT_EQ(inst.get_cpu_info().max_mhz, 2000U);
    }
    {
        fake_uname_scope uname("6.8.0", "riscv64");
        fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                           "isa\t\t: rv64imafdc\n"
                                           "uarch\t\t: sifive-u74\n"
                                           "mvendorid\t: 0x489\n"
                                           "cpu MHz\t\t: 123.000\n"
                                           "\n"
                                           "processor\t: 1\n");
        inst.refresh();
        const auto& cpu = inst.get_cpu_info();
        EXPECT_EQ(cpu.logical_processors, 2U);
        EXPECT_EQ(cpu.cores, 2U);
#    if defined(NEFORCE_ARCH_RISCV)
        EXPECT_EQ(cpu.riscv.isa, "rv64imafdc");
        EXPECT_EQ(cpu.riscv.uarch, "sifive-u74");
        EXPECT_EQ(cpu.riscv.mvendorid, "0x489");
#    endif
        EXPECT_EQ(cpu.current_mhz, 123U);
        fake_sysinfo_file("/proc/cpuinfo", "isa\t\t: rv64imafdc\n");
        inst.refresh();
        const auto& no_hart_cpu = inst.get_cpu_info();
        EXPECT_GT(no_hart_cpu.logical_processors, 0U);
        EXPECT_EQ(no_hart_cpu.cores, no_hart_cpu.logical_processors);
    }
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuInfoLoongarchParsesFields) {
    auto& inst = sysinfo::instance();
    {
        fake_uname_scope uname("6.8.0", "loongarch64");
        fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                           "CPU Family\t: Loongson-3A5000\n"
                                           "Model Name\t: Loongson-3A5000\n"
                                           "flags\t\t: fpu sse\n"
                                           "CPU MHz\t\t: 2000.000\n"
                                           "CPU Cores\t: 4\n");
        inst.refresh();
        const auto& cpu = inst.get_cpu_info();
        EXPECT_EQ(cpu.vendor, "Loongson-3A5000");
        EXPECT_EQ(cpu.brand, "Loongson-3A5000");
        EXPECT_EQ(cpu.features, "fpu sse");
        EXPECT_EQ(cpu.current_mhz, 2000U);
        EXPECT_EQ(cpu.cores, 4U);
    }
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, ArchitectureMapsUnameMachineVariants) {
    struct variant {
        const char* machine;
        sysinfo::architecture expected;
    };
    static const variant variants[] = {{"x86_64", sysinfo::architecture::x64},
                                       {"amd64", sysinfo::architecture::x64},
                                       {"i686", sysinfo::architecture::x86},
                                       {"i386", sysinfo::architecture::x86},
                                       {"arm", sysinfo::architecture::arm},
                                       {"armv7l", sysinfo::architecture::arm},
                                       {"aarch64", sysinfo::architecture::arm64},
                                       {"arm64", sysinfo::architecture::arm64},
                                       {"riscv32", sysinfo::architecture::riscv32},
                                       {"riscv64", sysinfo::architecture::riscv64},
                                       {"loongarch32", sysinfo::architecture::loongarch32},
                                       {"loongarch64", sysinfo::architecture::loongarch64},
                                       {"mips64", sysinfo::architecture::unknown}};
    auto& inst = sysinfo::instance();
    fake_sysinfo_file("/proc/cpuinfo", "");
    for (size_t index = 0; index < sizeof(variants) / sizeof(variants[0]); ++index) {
        fake_uname_scope uname("6.8.0", variants[index].machine);
        inst.refresh();
        EXPECT_EQ(inst.get_architecture(), variants[index].expected) << variants[index].machine;
    }
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, UnameFailureKeepsArchitecture) {
    auto& inst = sysinfo::instance();
    const auto before = inst.get_architecture();
    {
        fake_uname_scope uname(string{}, string{}, true);
        inst.refresh();
        EXPECT_TRUE(inst.is_initialized());
    }
    EXPECT_EQ(inst.get_architecture(), before);
}

TEST_F(SysinfoFakeTest, OsVersionParsesUnameReleaseVariants) {
    struct variant {
        const char* release;
        uint32_t major;
        uint32_t minor;
        uint32_t build;
    };
    static const variant variants[] = {
            {"6.8.0", 6, 8, 0}, {"6.8-45-generic", 6, 8, 0}, {"6.8+1", 6, 8, 0}, {"6.8 9", 6, 8, 0}, {"6.8_9", 6, 8, 9},
            {"1..2", 1, 2, 0},  {"1.2.3.4", 1, 2, 3},        {"0", 0, 0, 0},     {"", 0, 0, 0}};
    auto& inst = sysinfo::instance();
    for (size_t index = 0; index < sizeof(variants) / sizeof(variants[0]); ++index) {
        fake_uname_scope uname(variants[index].release, "x86_64");
        inst.refresh();
        const auto os = inst.get_os_version_info();
        EXPECT_EQ(os.major, variants[index].major) << variants[index].release;
        EXPECT_EQ(os.minor, variants[index].minor) << variants[index].release;
        EXPECT_EQ(os.build, variants[index].build) << variants[index].release;
    }
    inst.refresh();
}

TEST_F(SysinfoFakeTest, CpuFrequencyFallsBackToCpuidLeaf16) {
    auto& inst = sysinfo::instance();
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "model name\t: Fallback CPU\n"
                                       "flags\t\t: fpu sse2\n"
                                       "cpu MHz\t\t: 0.000\n");
    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", "1\n");
    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq", "1\n");
    fake_sysinfo_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", "1\n");
    inst.refresh();
    const auto& cpu = inst.get_cpu_info();
    EXPECT_TRUE(cpu.current_mhz == 0U || cpu.max_mhz > 0U);
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, FilesystemTypeHandlesRealpathFailure) {
    fake_realpath_scope scope;
    const auto info = sysinfo::disk_status("/");
    EXPECT_GT(info.total_bytes, 0U);
    EXPECT_TRUE(info.filesystem.empty());
}

TEST_F(SysinfoFakeTest, DiskStatusHandlesGetcwdFailure) {
    fake_getcwd_scope scope;
    const auto info = sysinfo::disk_status();
    EXPECT_TRUE(info.path.empty());
    EXPECT_EQ(info.total_bytes, 0U);
}

TEST_F(SysinfoFakeTest, DiskStatusMatchesNestedMountPrefix) {
    fake_sysinfo_file("/proc/mounts", "/dev/root / ext4 rw 0 0\n"
                                      "/dev/proc /proc proc rw 0 0\n"
                                      "/dev/other /etc ext4 rw 0 0\n");
    const auto info = sysinfo::disk_status("/proc/self");
    EXPECT_EQ(info.filesystem, "proc");
}

TEST_F(SysinfoFakeTest, NetworkInterfacesHandlesGetifaddrsFailure) {
    fake_getifaddrs_scope scope(true);
    EXPECT_TRUE(sysinfo::network_interfaces().empty());
}

TEST_F(SysinfoFakeTest, NetworkInterfacesParsesIpv4AndDuplicateEntries) {
    fake_getifaddrs_scope scope;
    const auto interfaces = sysinfo::network_interfaces();
    bool found4 = false;
    bool found4m = false;
    bool found4n = false;
    bool found6n = false;
    bool found6f = false;
    bool found_mac = false;
    bool found_null = false;
    for (const auto& iface: interfaces) {
        if (iface.name == "nfake4") {
            found4 = true;
            EXPECT_EQ(iface.address, "192.0.2.1");
            EXPECT_TRUE(iface.netmask.empty());
            EXPECT_EQ(iface.prefix_length, 0U);
        }
        if (iface.name == "nfake4m") {
            found4m = true;
            EXPECT_EQ(iface.address, "192.0.2.2");
            EXPECT_TRUE(iface.netmask.empty());
            EXPECT_EQ(iface.prefix_length, 0U);
        }
        if (iface.name == "nfake4n") {
            found4n = true;
            EXPECT_EQ(iface.address, "192.0.2.3");
            EXPECT_EQ(iface.netmask, "255.255.255.0");
            EXPECT_EQ(iface.prefix_length, 24U);
        }
        if (iface.name == "nfake6n") {
            found6n = true;
            EXPECT_EQ(iface.address, "2001:db8::2");
            EXPECT_EQ(iface.prefix_length, 0U);
        }
        if (iface.name == "nfake6f") {
            found6f = true;
            EXPECT_EQ(iface.address, "2001:db8::3");
            EXPECT_EQ(iface.prefix_length, 0U);
        }
        if (iface.name == "nfake_null") {
            found_null = true;
        }
        if (iface.name == "nfake_mac") {
            found_mac = true;
            EXPECT_EQ(iface.mac, "02:00:00:00:00:01");
        }
        if (iface.name == "nfake_link") {
            EXPECT_EQ(iface.is_up, false);
            EXPECT_EQ(iface.operstate, "down");
        }
        if (iface.name == "nfake6") {
            EXPECT_EQ(iface.is_up, true);
            EXPECT_EQ(iface.operstate, "up");
        }
    }
    EXPECT_TRUE(found4);
    EXPECT_TRUE(found4m);
    EXPECT_TRUE(found4n);
    EXPECT_TRUE(found6n);
    EXPECT_TRUE(found6f);
    EXPECT_TRUE(found_mac);
    EXPECT_FALSE(found_null);
}

TEST_F(SysinfoFakeTest, MemoryStatusHandlesSysinfoSyscallFailure) {
    fake_sysinfo_file("/proc/meminfo", "");
    fake_sysinfo_scope scope;
    const auto mem = sysinfo::memory_status();
    EXPECT_EQ(mem.total_physical, 0U);
    EXPECT_EQ(mem.available_physical, 0U);
    EXPECT_EQ(mem.total_virtual, 0U);
    EXPECT_EQ(mem.total_page_file, 0U);
}

TEST_F(SysinfoFakeTest, UptimeHandlesSysinfoSyscallFailure) {
    fake_sysinfo_scope scope;
    EXPECT_EQ(sysinfo::uptime_seconds(), 0U);
}

TEST_F(SysinfoFakeTest, ProcessCountHandlesOpendirFailure) {
    fake_opendir_scope scope;
    EXPECT_EQ(sysinfo::process_count(), 0U);
}

TEST_F(SysinfoFakeTest, HostnameFailureLeavesEmptyHostname) {
    auto& inst = sysinfo::instance();
    {
        fake_gethostname_scope scope;
        inst.refresh();
        EXPECT_TRUE(inst.get_hostname().empty());
    }
    inst.refresh();
    EXPECT_FALSE(inst.get_hostname().empty());
}

TEST_F(SysinfoFakeTest, SysconfAboveWordWidthUsesAllBitsMask) {
    auto& inst = sysinfo::instance();
    uintptr_t mask = 0;
    uint32_t processors = 0;
    {
        fake_sysconf_scope scope(65);
        inst.refresh();
        mask = inst.get_system_info().active_processor_mask;
        processors = inst.get_system_info().processor_numbers;
    }
    inst.refresh();
    EXPECT_EQ(processors, 65U);
    EXPECT_EQ(mask, static_cast<uintptr_t>(~static_cast<uintptr_t>(0)));
}

TEST_F(SysinfoFakeTest, CpuUsagePerCoreHandlesEmptyStat) {
    fake_sysinfo_file("/proc/stat", "");
    EXPECT_TRUE(sysinfo::cpu_usage_per_core().empty());
    fake_sysinfo_file("/proc/stat", "notcpu 1 2 3\n");
    EXPECT_TRUE(sysinfo::cpu_usage_per_core().empty());
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_per_core());
    static_cast<void>(sysinfo::cpu_usage_per_core());
}

TEST_F(SysinfoFakeTest, CpuUsageBreakdownHandlesGuestGreaterThanUser) {
    fake_sysinfo_file("/proc/stat", "cpu 1000 0 0 0 0 0 0 0 100 0\n");
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    fake_sysinfo_file("/proc/stat", "cpu 1100 0 0 0 0 0 0 0 300 5\n");
    const auto value = sysinfo::cpu_usage_breakdown();
    EXPECT_NEAR(value.user, 0.0, 0.001);
    EXPECT_NEAR(value.guest, 200.0, 0.001);
    EXPECT_NEAR(value.guest_nice, 5.0, 0.001);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    static_cast<void>(sysinfo::cpu_usage_breakdown());
}

TEST_F(SysinfoFakeTest, DiskIoRatesHandlesEmptyStatistics) {
    fake_sysinfo_file("/proc/diskstats", "");
    EXPECT_TRUE(sysinfo::disk_io_rates().empty());
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::disk_io_rates());
}

TEST_F(SysinfoFakeTest, DiskIoRatesDetectsAggregateDevices) {
    const string diskstats = diskstat_named_line("agg0", 0, 0, 0) + diskstat_named_line("part0", 0, 0, 0) +
                             diskstat_named_line("none0", 0, 0, 0);
    fake_sysinfo_file("/proc/diskstats", diskstats);
    fake_access_path("/sys/class/block/agg0/device", true);
    fake_access_path("/sys/class/block/agg0/partition", false);
    fake_access_path("/sys/class/block/part0/device", true);
    fake_access_path("/sys/class/block/part0/partition", true);
    fake_access_path("/sys/class/block/none0/device", false);
    bool found_agg = false;
    bool found_part = false;
    bool found_none = false;
    {
        fake_access_scope scope;
        const auto values = sysinfo::disk_io_rates();
        for (const auto& value: values) {
            if (value.name == "agg0") {
                found_agg = true;
                EXPECT_TRUE(value.aggregate);
            }
            if (value.name == "part0") {
                found_part = true;
                EXPECT_FALSE(value.aggregate);
            }
            if (value.name == "none0") {
                found_none = true;
                EXPECT_FALSE(value.aggregate);
            }
        }
    }
    EXPECT_TRUE(found_agg);
    EXPECT_TRUE(found_part);
    EXPECT_TRUE(found_none);
}

TEST_F(SysinfoFakeTest, PressureStatusHandlesInvalidValues) {
    fake_sysinfo_file("/proc/pressure/cpu", "some avg10= avg60=abc avg300=1.5 total=abc\nfull total= \nabc");
    fake_sysinfo_file("/proc/pressure/memory", "");
    fake_sysinfo_file("/proc/pressure/io", "");
    const auto values = sysinfo::pressure_status();
    ASSERT_EQ(values.size(), 1U);
    EXPECT_EQ(values[0].resource, "cpu");
    EXPECT_TRUE(values[0].available);
    EXPECT_DOUBLE_EQ(values[0].some_avg10, 0.0);
    EXPECT_DOUBLE_EQ(values[0].some_avg60, 0.0);
    EXPECT_DOUBLE_EQ(values[0].some_avg300, 1.5);
    EXPECT_EQ(values[0].some_total_us, 0U);
    EXPECT_EQ(values[0].full_total_us, 0U);
}

TEST_F(SysinfoFakeTest, RefreshCatchesInvalidNumaEntry) {
    auto& inst = sysinfo::instance();
    fake_sysinfo_file("/sys/devices/system/node/node0/cpulist", "abc\n");
    {
        stderr_silencer silence;
        inst.refresh();
    }
    EXPECT_FALSE(inst.is_initialized());
    clear_fake_sysinfo_files();
    inst.refresh();
    EXPECT_TRUE(inst.is_initialized());
}

TEST_F(SysinfoFakeTest, BatteryStatusIgnoresUnknownSupplyTypes) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    vector<fake_field> fields = {{"status", "Discharging\n"}};
    install_power_supply(battery, true, fields, false);
    for (const auto& entry: path("/sys/class/power_supply").children()) {
        const string name(entry.filename());
        if (name == battery) {
            continue;
        }
        const string base = "/sys/class/power_supply/" + name + "/";
        fake_sysinfo_file(base + "type", "Other\n");
        fake_sysinfo_file(base + "online", "1\n");
    }
    const auto info = sysinfo::battery_status();
    EXPECT_TRUE(info.present);
    EXPECT_FALSE(info.on_ac);
    EXPECT_EQ(info.status, "discharging");
}

TEST_F(SysinfoFakeTest, BatteryStatusPresentWithUnknownStatusReportsUnknown) {
    const string battery = find_battery_supply();
    if (battery.empty()) {
        GTEST_SKIP() << "no battery supply is present";
    }
    vector<fake_field> fields = {{"status", "Idle\n"},    {"energy_now", "1000000\n"}, {"energy_full", "1000000\n"},
                                 {"power_now", "1000\n"}, {"voltage_now", "0\n"},      {"current_now", "0\n"},
                                 {"capacity", "50\n"}};
    install_power_supply(battery, true, fields, false);
    const auto info = sysinfo::battery_status();
    EXPECT_TRUE(info.present);
    EXPECT_FALSE(info.on_ac);
    EXPECT_FALSE(info.charging);
    EXPECT_EQ(info.status, "unknown");
}

#endif

#ifdef NEFORCE_PLATFORM_LINUX

TEST_F(SysinfoFakeTest, NumaNodeEnumerationStopsAtTwoHundredFiftySixNodes) {
    for (int node = 0; node < 257; ++node) {
        fake_sysinfo_file("/sys/devices/system/node/node" + to_string(node) + "/cpulist", "0\n");
    }
    auto& inst = sysinfo::instance();
    inst.refresh();
    EXPECT_EQ(inst.get_numa_info().size(), 256U);
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, NumaCoreAboveMaskWidthDoesNotSetMaskBit) {
    fake_sysinfo_file("/sys/devices/system/node/node0/cpulist", "64\n");
    fake_sysinfo_missing("/sys/devices/system/node/node1/cpulist");
    auto& inst = sysinfo::instance();
    inst.refresh();
    const auto& nodes = inst.get_numa_info();
    ASSERT_EQ(nodes.size(), 1U);
    ASSERT_EQ(nodes[0].core_list.size(), 1U);
    EXPECT_EQ(nodes[0].core_list[0], 64U);
    EXPECT_EQ(nodes[0].core_count, 1U);
    EXPECT_EQ(nodes[0].core_mask, uint64_t{0});
    clear_fake_sysinfo_files();
    inst.refresh();
}

TEST_F(SysinfoFakeTest, PressureEmptyPrefixLinesResetValues) {
    fake_sysinfo_file("/proc/pressure/cpu", "some avg10=5 avg60=6 avg300=7 total=8\n"
                                            "some \n"
                                            "full avg10=4 avg60=5 avg300=6 total=9\n"
                                            "full \n");
    fake_sysinfo_file("/proc/pressure/memory", "");
    fake_sysinfo_file("/proc/pressure/io", "");
    const auto values = sysinfo::pressure_status();
    ASSERT_EQ(values.size(), 1U);
    EXPECT_EQ(values[0].resource, "cpu");
    EXPECT_DOUBLE_EQ(values[0].some_avg10, 0.0);
    EXPECT_DOUBLE_EQ(values[0].some_avg60, 0.0);
    EXPECT_DOUBLE_EQ(values[0].some_avg300, 0.0);
    EXPECT_EQ(values[0].some_total_us, 0U);
    EXPECT_DOUBLE_EQ(values[0].full_avg10, 0.0);
    EXPECT_DOUBLE_EQ(values[0].full_avg60, 0.0);
    EXPECT_DOUBLE_EQ(values[0].full_avg300, 0.0);
    EXPECT_EQ(values[0].full_total_us, 0U);
}

#endif

#ifdef NEFORCE_PLATFORM_LINUX
#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC)
namespace {
    string hardware_cpuinfo_text(const char* flags, const char* family = "6", const char* brand = "Fake CPU HX") {
        string text("no_colon_line\n"
                    "cpu familx\t: 15\n"
                    "modelx\t\t: 7\n"
                    "processor\t: 0\n"
                    "vendor_id\t: GenuineIntel\n"
                    "cpu family\t: ");
        text.append(family);
        text.append("\n"
                    "model\t\t: 183\n"
                    "model name\t: ");
        text.append(brand);
        text.append("\n"
                    "stepping\t: 1\n"
                    "microcode\t: 0x2b\n"
                    "cpu MHz\t\t: 3200.000\n"
                    "cpu cores\t: 8\n"
                    "flags\t\t: ");
        text.append(flags);
        text.append("\n");
        return text;
    }

    void hardware_base_fakes(const char* flags, const char* family = "6", const char* brand = "Fake CPU HX") {
        clear_fake_sysinfo_files();
        fake_sysinfo_file("/proc/cpuinfo", hardware_cpuinfo_text(flags, family, brand));
        fake_sysinfo_file("/sys/devices/cpu_core/cpus", "0\n");
        fake_sysinfo_file("/sys/devices/system/cpu/cpu0/topology/core_id", "0\n");
        fake_sysinfo_missing("/sys/devices/cpu_atom/cpus");
        fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/cache/index0/level");
        fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
        fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq");
        fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
        fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/topology/physical_package_id");
        fake_sysinfo_missing("/sys/class/powercap/intel-rapl:0/constraint_0_max_power_uw");
        fake_sysinfo_missing("/sys/firmware/dmi/tables/DMI");
    }

    void fake_cache_entry(const uint32_t index, const char* level, const char* type, const char* size) {
        const string base = "/sys/devices/system/cpu/cpu0/cache/index" + to_string(index) + "/";
        fake_sysinfo_file(base + "level", level);
        fake_sysinfo_file(base + "type", type);
        fake_sysinfo_file(base + "size", size);
    }

    void fake_core_topology(const uint32_t cpu, const char* core_id) {
        fake_sysinfo_file("/sys/devices/system/cpu/cpu" + to_string(cpu) + "/topology/core_id", core_id);
    }

    void install_capacities(const vector<string>& values) {
        for (uint32_t cpu = 0; cpu < 64; ++cpu) {
            const string path = "/sys/devices/system/cpu/cpu" + to_string(cpu) + "/cpu_capacity";
            if (cpu < values.size()) {
                fake_sysinfo_file(path, values[cpu]);
            } else {
                fake_sysinfo_missing(path);
            }
        }
    }

    void dmi_put16(string& record, const size_t offset, const uint16_t value) {
        record[offset] = static_cast<char>(value & 0xFFU);
        record[offset + 1] = static_cast<char>((value >> 8U) & 0xFFU);
    }

    void dmi_append_simple(string& table, const uint8_t type, const uint8_t length) {
        string record;
        record.resize(length, '\0');
        record[0] = static_cast<char>(type);
        record[1] = static_cast<char>(length);
        table.append(record);
        table.append("\0\0", 2);
    }

    void dmi_append_type17(string& table, const uint8_t length, const uint16_t size_code, const uint8_t memory_type,
                           const uint16_t speed, const uint16_t configured, const uint32_t extended,
                           const string& strings = string{}) {
        string record;
        record.resize(length, '\0');
        record[0] = static_cast<char>(17);
        record[1] = static_cast<char>(length);
        dmi_put16(record, 0x0C, size_code);
        if (length >= 0x17) {
            record[0x12] = static_cast<char>(memory_type);
            dmi_put16(record, 0x15, speed);
        }
        if (length >= 0x20) {
            record[0x1C] = static_cast<char>(extended & 0xFFU);
            record[0x1D] = static_cast<char>((extended >> 8U) & 0xFFU);
            record[0x1E] = static_cast<char>((extended >> 16U) & 0xFFU);
            record[0x1F] = static_cast<char>((extended >> 24U) & 0xFFU);
        }
        if (length >= 0x22) {
            dmi_put16(record, 0x20, configured);
        }
        table.append(record);
        table.append(strings);
        table.append("\0\0", 2);
    }

    void install_edac_empty() {
        for (uint32_t controller = 0; controller < 16; ++controller) {
            for (uint32_t slot = 0; slot < 16; ++slot) {
                const string dimm =
                        "/sys/devices/system/edac/mc/mc" + to_string(controller) + "/dimm" + to_string(slot);
                fake_sysinfo_missing(dimm + "/dimm_mem_type");
                fake_sysinfo_missing(dimm + "/size");
            }
        }
    }

    void fake_pci_device(const char* name, const char* device_class, const char* vendor, const char* device) {
        const string base = string("/sys/bus/pci/devices/") + name + "/";
        fake_sysinfo_file(base + "class", device_class);
        fake_sysinfo_file(base + "vendor", vendor);
        fake_sysinfo_file(base + "device", device);
    }

    void fake_pci_directory(const vector<string>& names) {
        vector<fake_dir_entry_def> entries;
        for (size_t index = 0; index < names.size(); ++index) {
            entries.push_back(fake_dir_entry_def{names[index], true});
        }
        fake_dir_set("/sys/bus/pci/devices", entries);
    }

    vector<string> pci_names(const char* first, const char* second = nullptr, const char* third = nullptr) {
        vector<string> names;
        names.push_back(first);
        if (second != nullptr) {
            names.push_back(second);
        }
        if (third != nullptr) {
            names.push_back(third);
        }
        return names;
    }
} // namespace

TEST_F(SysinfoFakeTest, HardwareCpuInfoFieldsAndLinuxInstructions) {
    hardware_base_fakes("sse sse2 ssse3 sse4_1 sse4_2 avx avx2 avx512f fma aes pclmulqdq bmi1 bmi2 sha_ni "
                        "rdrand sse2x xsse2 avx512fx sse2_ sse_ xfma");
    local_sysinfo_probe probe;
    const auto& cpu = probe->get_cpu_info();
    EXPECT_EQ(cpu.vendor, "GenuineIntel");
    EXPECT_EQ(cpu.brand, "Fake CPU HX");
    EXPECT_EQ(cpu.features,
              "SSE, SSE2, SSSE3, SSE4.1, SSE4.2, AVX, AVX2, AVX-512F, FMA3, AES, PCLMULQDQ, BMI1, BMI2, SHA, "
              "RDRAND");
    EXPECT_EQ(cpu.x86.family, "6");
    EXPECT_EQ(cpu.x86.model, "183");
    EXPECT_EQ(cpu.x86.stepping, "1");
    EXPECT_EQ(probe->get_hardware_info().bios.microcode, "0x2b");
}

TEST_F(SysinfoFakeTest, HardwareCacheDirectoryParsesSixteenIndices) {
    hardware_base_fakes("sse");
    fake_cache_entry(0, "1\n", "Data\n", "32K\n");
    fake_cache_entry(1, "1\n", "Instruction\n", "64K\n");
    fake_cache_entry(2, "1\n", "Data\n", "16K\n");
    fake_cache_entry(3, "1\n", "Unified\n", "32k\n");
    fake_cache_entry(4, "2\n", "Unified\n", "512K\n");
    fake_cache_entry(5, "2\n", "Unified\n", "256K\n");
    fake_cache_entry(6, "3\n", "Unified\n", "16M\n");
    fake_cache_entry(7, "3\n", "Unified\n", "8m\n");
    fake_cache_entry(8, "3\n", "Unified\n", "1G\n");
    fake_cache_entry(9, "3\n", "Unified\n", "2g\n");
    fake_cache_entry(10, "3\n", "Unified\n", "1024K\n");
    fake_cache_entry(11, "3\n", "Unified\n", "1024\n");
    fake_cache_entry(12, "3\n", "Unified\n", "\n");
    fake_cache_entry(13, "1\n", "Instruction\n", "16K\n");
    fake_cache_entry(14, "4\n", "Unified\n", "32K\n");
    fake_cache_entry(15, "2\n", "Unified\n", "256K\n");
    local_sysinfo_probe probe;
    const auto& cpu = probe->get_cpu_info();
    EXPECT_EQ(cpu.l1_kib, 64U);
    EXPECT_EQ(cpu.l1_instances, 5U);
    EXPECT_EQ(cpu.l1_data_kib, 32U);
    EXPECT_EQ(cpu.l1_data_instances, 2U);
    EXPECT_EQ(cpu.l1_instruction_kib, 64U);
    EXPECT_EQ(cpu.l1_instruction_instances, 2U);
    EXPECT_EQ(cpu.l2_kib, 512U);
    EXPECT_EQ(cpu.l2_instances, 3U);
    EXPECT_EQ(cpu.l3_kib, 2097152U);
    EXPECT_EQ(cpu.l3_instances, 7U);
    EXPECT_EQ(probe->get_hardware_info().memory.llc_ring, "2048 MiB L3");
}

TEST_F(SysinfoFakeTest, HardwareCoreTypeListsUsePerCpuTopology) {
    hardware_base_fakes("sse");
    fake_sysinfo_file("/sys/devices/cpu_core/cpus", "0-1,,3,4096,4097,\n");
    fake_sysinfo_file("/sys/devices/cpu_atom/cpus", "2\n");
    fake_core_topology(0, "0\n");
    fake_core_topology(1, "0\n");
    fake_core_topology(2, "2\n");
    fake_core_topology(3, "3\n");
    fake_core_topology(4096, "4096\n");
    fake_core_topology(4097, "4097\n");
    local_sysinfo_probe probe;
    const auto& cpu = probe->get_cpu_info();
    EXPECT_EQ(cpu.pcore_count, 3U);
    EXPECT_EQ(cpu.ecore_count, 1U);
}

TEST_F(SysinfoFakeTest, HardwareCoreTypesFromCapacityBoundaries) {
    hardware_base_fakes("sse");
    {
        fake_sysinfo_file("/sys/devices/cpu_core/cpus", "");
        fake_sysinfo_missing("/sys/devices/cpu_core/cpus");
        fake_sysinfo_missing("/sys/devices/cpu_atom/cpus");
        install_capacities(vector<string>{"768\n", "1024\n", "512\n", "768\n"});
        fake_sysconf_scope sysconf(4);
        local_sysinfo_probe probe;
        const auto& cpu = probe->get_cpu_info();
        EXPECT_EQ(cpu.pcore_count, 1U);
        EXPECT_EQ(cpu.ecore_count, 1U);
    }
    {
        clear_fake_sysinfo_files();
        hardware_base_fakes("sse");
        fake_sysinfo_missing("/sys/devices/cpu_core/cpus");
        fake_sysinfo_missing("/sys/devices/cpu_atom/cpus");
        install_capacities(vector<string>{"1024\n"});
        fake_sysconf_scope sysconf(4);
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().pcore_count, 0U);
        EXPECT_EQ(probe->get_cpu_info().ecore_count, 0U);
    }
    {
        clear_fake_sysinfo_files();
        hardware_base_fakes("sse");
        fake_sysinfo_missing("/sys/devices/cpu_core/cpus");
        fake_sysinfo_missing("/sys/devices/cpu_atom/cpus");
        install_capacities(vector<string>{"512\n", "512\n", "512\n", "512\n"});
        fake_sysconf_scope sysconf(4);
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().pcore_count, 0U);
        EXPECT_EQ(probe->get_cpu_info().ecore_count, 0U);
    }
    {
        clear_fake_sysinfo_files();
        hardware_base_fakes("sse");
        fake_sysinfo_missing("/sys/devices/cpu_core/cpus");
        fake_sysinfo_missing("/sys/devices/cpu_atom/cpus");
        install_capacities(vector<string>{});
        fake_sysconf_scope sysconf(0);
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().pcore_count, 0U);
        EXPECT_EQ(probe->get_cpu_info().ecore_count, 0U);
    }
    {
        clear_fake_sysinfo_files();
        hardware_base_fakes("sse");
        fake_sysinfo_missing("/sys/devices/cpu_core/cpus");
        fake_sysinfo_missing("/sys/devices/cpu_atom/cpus");
        install_capacities(vector<string>{"not-a-number\n", "1024\n"});
        fake_sysconf_scope sysconf(2);
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().pcore_count, 0U);
        EXPECT_EQ(probe->get_cpu_info().ecore_count, 0U);
    }
}
#    endif
#endif

#ifdef NEFORCE_PLATFORM_LINUX
#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC)
namespace {
    void hardware_smbios_fakes(const string& table, const bool empty_edac) {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", table);
        if (empty_edac) {
            install_edac_empty();
        }
    }
} // namespace

TEST_F(SysinfoFakeTest, HardwareSmbiosMemoryParsesType17Records) {
    string table;
    dmi_append_type17(table, 0x20, 0xFFFF, 24, 3200, 0, 0);
    string strings("dimm0", 5);
    strings.push_back('\0');
    strings.append("dimm1", 5);
    dmi_append_type17(table, 0x22, 0x2000, 24, 3200, 2933, 0, strings);
    dmi_append_type17(table, 0x20, 0x7FFF, 22, 2666, 0, 0x1000);
    dmi_append_type17(table, 0x17, 0x7FFF, 25, 4800, 0, 0);
    dmi_append_type17(table, 0x20, 0x8400, 28, 1600, 0, 0);
    dmi_append_type17(table, 0x22, 0x1000, 32, 6000, 6000, 0);
    dmi_append_type17(table, 0x22, 0x1000, 34, 5600, 5200, 0);
    dmi_append_type17(table, 0x17, 0x1000, 99, 2000, 0, 0);
    dmi_append_type17(table, 0x16, 0x1000, 24, 3200, 0, 0);
    dmi_append_type17(table, 0x17, 0x1000, 26, 2400, 0, 0);
    const uint8_t extra_types[] = {18, 19, 20, 27, 30, 31, 33, 35};
    for (const uint8_t memory_type: extra_types) {
        dmi_append_type17(table, 0x17, 0x1000, memory_type, 1000, 0, 0);
    }
    dmi_append_simple(table, 127, 4);
    dmi_append_type17(table, 0x17, 0x1000, 24, 9999, 0, 0);
    hardware_smbios_fakes(table, false);
    local_sysinfo_probe probe;
    const auto& memory = probe->get_hardware_info().memory;
    EXPECT_EQ(memory.module_count, 16U);
    EXPECT_EQ(memory.rated_mts, 6000U);
    EXPECT_EQ(memory.configured_mts, 6000U);
    EXPECT_EQ(memory.channel, "16 modules");
    EXPECT_TRUE(memory.type.contains("DDR4"));
    EXPECT_TRUE(memory.type.contains("DDR3"));
    EXPECT_TRUE(memory.type.contains("LPDDR5"));
    EXPECT_TRUE(memory.type.contains("DDR2 FB-DIMM"));
}

TEST_F(SysinfoFakeTest, HardwareSmbiosMemorySingleModuleFallsBackToRatedSpeed) {
    string table;
    dmi_append_type17(table, 0x17, 0x1000, 24, 3200, 0, 0);
    hardware_smbios_fakes(table, false);
    local_sysinfo_probe probe;
    const auto& memory = probe->get_hardware_info().memory;
    EXPECT_EQ(memory.module_count, 1U);
    EXPECT_EQ(memory.channel, "Single channel");
    EXPECT_EQ(memory.rated_mts, 3200U);
    EXPECT_EQ(memory.configured_mts, 3200U);
}

TEST_F(SysinfoFakeTest, HardwareSmbiosMemoryZeroCapacityAndMalformedTables) {
    {
        string table;
        dmi_append_type17(table, 0x17, 0xFFFF, 24, 3200, 0, 0);
        hardware_smbios_fakes(table, true);
        local_sysinfo_probe probe;
        EXPECT_TRUE(probe->get_hardware_info().memory.type.empty());
        EXPECT_TRUE(probe->get_hardware_info().memory.channel.empty());
        EXPECT_EQ(probe->get_hardware_info().memory.module_count, 0U);
    }
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", "abc");
        install_edac_empty();
        local_sysinfo_probe probe;
        EXPECT_TRUE(probe->get_hardware_info().memory.type.empty());
    }
    {
        hardware_base_fakes("sse");
        string table("xx");
        table[0] = static_cast<char>(17);
        table[1] = static_cast<char>(3);
        table.append("xxxxxx", 6);
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", table);
        install_edac_empty();
        local_sysinfo_probe probe;
        EXPECT_TRUE(probe->get_hardware_info().memory.type.empty());
    }
    {
        hardware_base_fakes("sse");
        string table("xxxxxxxx");
        table[0] = static_cast<char>(17);
        table[1] = static_cast<char>(0x20);
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", table);
        install_edac_empty();
        local_sysinfo_probe probe;
        EXPECT_TRUE(probe->get_hardware_info().memory.type.empty());
    }
    {
        hardware_base_fakes("sse");
        string table;
        dmi_append_simple(table, 127, 4);
        dmi_append_type17(table, 0x17, 0x1000, 24, 3200, 0, 0);
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", table);
        install_edac_empty();
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_hardware_info().memory.module_count, 0U);
    }
}

TEST_F(SysinfoFakeTest, HardwareEdacFallbackCountsDimmsAndTypes) {
    hardware_base_fakes("sse");
    install_edac_empty();
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm0/dimm_mem_type", "DDR4\n");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm0/size", "8192\n");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm1/dimm_mem_type", "DDR4\n");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm2/dimm_mem_type", "");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm2/size", "4096\n");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc1/dimm0/dimm_mem_type", "DDR5\n");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc1/dimm0/size", "16384\n");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc15/dimm15/dimm_mem_type", "DDR3\n");
    fake_sysinfo_file("/sys/devices/system/edac/mc/mc15/dimm15/size", "32768\n");
    local_sysinfo_probe probe;
    const auto& memory = probe->get_hardware_info().memory;
    EXPECT_EQ(memory.module_count, 5U);
    EXPECT_EQ(memory.channel, "5 modules");
    EXPECT_EQ(memory.type, "DDR4 / DDR5 / DDR3");
}

TEST_F(SysinfoFakeTest, HardwareEdacSingleModuleAndSmbiosTypeFallback) {
    {
        hardware_base_fakes("sse");
        install_edac_empty();
        fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm0/dimm_mem_type", "DDR4\n");
        fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm0/size", "8192\n");
        local_sysinfo_probe probe;
        const auto& memory = probe->get_hardware_info().memory;
        EXPECT_EQ(memory.module_count, 1U);
        EXPECT_EQ(memory.channel, "Single channel · 1 module");
        EXPECT_EQ(memory.type, "DDR4");
    }
    {
        hardware_base_fakes("sse");
        install_edac_empty();
        string table;
        dmi_append_type17(table, 0x17, 0x1000, 99, 3200, 0, 0);
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", table);
        fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm0/dimm_mem_type", "DDR4\n");
        fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm0/size", "8192\n");
        fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm1/dimm_mem_type", "DDR5\n");
        fake_sysinfo_file("/sys/devices/system/edac/mc/mc0/dimm1/size", "8192\n");
        local_sysinfo_probe probe;
        const auto& memory = probe->get_hardware_info().memory;
        EXPECT_EQ(memory.type, "DDR4 / DDR5");
        EXPECT_EQ(memory.module_count, 1U);
        EXPECT_EQ(memory.channel, "Single channel");
    }
}

TEST_F(SysinfoFakeTest, HardwareChipsetUsesPciSysfsAndPciIds) {
    {
        hardware_base_fakes("sse");
        fake_pci_directory(pci_names("0000:00:00.0", "0000:00:01.0", "0000:00:02.0"));
        fake_pci_device("0000:00:00.0", "0x020000\n", "0x1000\n", "0x0001\n");
        fake_pci_device("0000:00:01.0", " 0x060000\n", "  0x1abc  \n", "0xabcd\n");
        fake_pci_device("0000:00:02.0", "0x060100\n", "0x8086\n", "0x1234\n");
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_EQ(board.chipset, "Custom Custom Device");
        EXPECT_EQ(board.southbridge, "Intel Fake Host Bridge");
        EXPECT_EQ(board.bus, "PCI Express");
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:04.0", "0000:00:05.0"));
        fake_pci_device("0000:00:04.0", "0x060000\n", "0Xabcd\n", "0xABCD\n");
        fake_pci_device("0000:00:05.0", "0x060100\n", " 0x12345 \n", "0x0002\n");
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_EQ(board.chipset, "abcd PCI host bridge (abcd:abcd)");
        EXPECT_EQ(board.southbridge, "12345 PCI LPC/ISA bridge (12345:0002)");
        EXPECT_EQ(board.bus, "PCI Express");
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:06.0", "0000:00:07.0"));
        fake_pci_device("0000:00:06.0", "0x020000\n", "0x1000\n", "0x0001\n");
        fake_pci_device("0000:00:07.0", "0x078000\n", "0x1000\n", "0x0002\n");
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_TRUE(board.chipset.empty());
        EXPECT_TRUE(board.southbridge.empty());
        EXPECT_TRUE(board.bus.empty());
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:08.0"));
        fake_pci_device("0000:00:08.0", "0x060100\n", "0x8086\n", "0x8888\n");
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_EQ(board.chipset, "Intel PCI LPC/ISA bridge (8086:8888)");
        EXPECT_EQ(board.southbridge, "Intel PCI LPC/ISA bridge (8086:8888)");
        EXPECT_EQ(board.bus, "PCI Express");
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:09.0"));
        fake_pci_device("0000:00:09.0", "0x060100\n", "0x1022\n", "0x5678\n");
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_EQ(board.chipset, "AMD PCI LPC/ISA bridge (1022:5678)");
        EXPECT_EQ(board.bus, "PCI Express");
    }
}
#    endif
#endif

#ifdef NEFORCE_PLATFORM_LINUX
#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC)
TEST_F(SysinfoFakeTest, HardwareCpuMetadataPackageAndDmiValues) {
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/sys/devices/system/cpu/cpu0/topology/physical_package_id", "0\n");
        fake_sysinfo_file("/sys/class/dmi/id/bios_vendor", "Vendor Inc\n");
        fake_sysinfo_file("/sys/class/dmi/id/bios_version", "1.2.3\n");
        fake_sysinfo_file("/sys/class/dmi/id/bios_date", "2024-01-02\n");
        fake_sysinfo_file("/sys/class/dmi/id/board_vendor", "Board Vendor\n");
        fake_sysinfo_file("/sys/class/dmi/id/board_name", "Board Model\n");
        fake_sysinfo_file("/sys/class/powercap/intel-rapl:0/constraint_0_max_power_uw", "65000000\n");
        local_sysinfo_probe probe;
        const auto& cpu = probe->get_cpu_info();
        const auto& hardware = probe->get_hardware_info();
        EXPECT_EQ(cpu.x86.socket, "Socket 0");
        EXPECT_EQ(cpu.x86.max_tdp_watts, 65U);
        EXPECT_EQ(hardware.bios.brand, "Vendor Inc");
        EXPECT_EQ(hardware.bios.version, "1.2.3");
        EXPECT_EQ(hardware.bios.date, "2024-01-02");
        EXPECT_EQ(hardware.board.vendor, "Board Vendor");
        EXPECT_EQ(hardware.board.model, "Board Model");
    }
    {
        hardware_base_fakes("sse", "6", "Fake CPU HX");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 55U);
    }
    {
        hardware_base_fakes("sse", "6", "Fake CPU H");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 45U);
    }
    {
        hardware_base_fakes("sse", "6", "Fake CPU P");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 28U);
    }
    {
        hardware_base_fakes("sse", "6", "Fake CPU U");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 15U);
    }
    {
        hardware_base_fakes("sse", "6", "Fake CPU K");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 125U);
    }
    {
        hardware_base_fakes("sse", "6", "Fake CPU Z");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 0U);
    }
    {
        hardware_base_fakes("sse", "15", "Fake CPU HX");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 0U);
    }
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/sys/class/powercap/intel-rapl:0/constraint_0_max_power_uw", "not-a-number\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().x86.max_tdp_watts, 55U);
    }
}

TEST_F(SysinfoFakeTest, HardwareCacheDirectoryStopsOnEmptyLevel) {
    {
        hardware_base_fakes("sse");
        local_sysinfo_probe probe;
        const auto& cpu = probe->get_cpu_info();
        EXPECT_EQ(cpu.l1_kib, 0U);
        EXPECT_EQ(cpu.l1_instances, 0U);
        EXPECT_EQ(cpu.l2_kib, 0U);
        EXPECT_EQ(cpu.l3_kib, 0U);
        EXPECT_TRUE(probe->get_hardware_info().memory.llc_ring.empty());
    }
    {
        hardware_base_fakes("sse");
        fake_cache_entry(0, "3\n", "Unified\n", "512K\n");
        fake_sysinfo_missing("/sys/devices/system/cpu/cpu0/cache/index1/level");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().l3_kib, 512U);
        EXPECT_EQ(probe->get_hardware_info().memory.llc_ring, "512 KiB L3");
    }
}

TEST_F(SysinfoFakeTest, HardwareCoreTypesHandleEcoreOnlyAndMissingCoreIds) {
    {
        hardware_base_fakes("sse");
        fake_sysinfo_missing("/sys/devices/cpu_core/cpus");
        fake_sysinfo_file("/sys/devices/cpu_atom/cpus", "2\n");
        fake_core_topology(2, "2\n");
        local_sysinfo_probe probe;
        const auto& cpu = probe->get_cpu_info();
        EXPECT_EQ(cpu.pcore_count, 0U);
        EXPECT_EQ(cpu.ecore_count, 1U);
    }
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/sys/devices/cpu_core/cpus", "0,1\n");
        fake_sysinfo_missing("/sys/devices/cpu_atom/cpus");
        fake_core_topology(0, "0\n");
        fake_sysinfo_missing("/sys/devices/system/cpu/cpu1/topology/core_id");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().pcore_count, 1U);
    }
}
#    endif
#endif

#ifdef NEFORCE_PLATFORM_LINUX
#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC)
TEST_F(SysinfoFakeTest, HardwareCpuInfoNoTrailingNewlineAndMissingKeys) {
    hardware_base_fakes("sse");
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "vendor_id\t: GenuineIntel\n"
                                       "cpu family\t: 6\n"
                                       "model\t\t: 183");
    local_sysinfo_probe probe;
    EXPECT_TRUE(probe->get_cpu_info().brand.empty());
    EXPECT_TRUE(probe->get_cpu_info().features.empty());
    EXPECT_TRUE(probe->get_hardware_info().bios.microcode.empty());
}

TEST_F(SysinfoFakeTest, HardwareLinuxInstructionsEndAndSubstringBoundaries) {
    {
        hardware_base_fakes("sse2");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().features, "SSE2");
    }
    {
        hardware_base_fakes("sse2x xsse2 sse2_ ssse3x avx2x avx512fx xfma");
        local_sysinfo_probe probe;
        EXPECT_TRUE(probe->get_cpu_info().features.empty());
    }
    {
        hardware_base_fakes("");
        local_sysinfo_probe probe;
        EXPECT_TRUE(probe->get_cpu_info().features.empty());
    }
}

TEST_F(SysinfoFakeTest, HardwarePciIdsUnknownAndEmptyVendorFallbacks) {
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:20.0"));
        fake_pci_device("0000:00:20.0", "0x060000\n", "dead\n", "beef\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_hardware_info().board.chipset, "dead PCI host bridge (dead:beef)");
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:21.0"));
        fake_pci_device("0000:00:21.0", "0x060000\n", "0x1abc\n", "0x123\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_hardware_info().board.chipset, "Custom PCI host bridge (1abc:123)");
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:22.0"));
        fake_pci_device("0000:00:22.0", "0x060000\n", "0x8086\n", "0x5678\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_hardware_info().board.chipset, "Intel PCI host bridge (8086:5678)");
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:23.0"));
        fake_pci_device("0000:00:23.0", "0x060000\n", "0xbeef\n", "0x1234\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_hardware_info().board.chipset, "SingleName PCI host bridge (beef:1234)");
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:24.0", "0000:00:25.0"));
        fake_pci_device("0000:00:24.0", "0x060000\n", "0x8086\n", "0x1234\n");
        fake_pci_device("0000:00:25.0", "0x060100\n", "0x8086\n", "0x5678\n");
        fake_sysinfo_missing("/sys/bus/pci/devices/0000:00:24.0/vendor");
        fake_sysinfo_missing("/sys/bus/pci/devices/0000:00:25.0/vendor");
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_TRUE(board.chipset.empty());
        EXPECT_TRUE(board.southbridge.empty());
        EXPECT_TRUE(board.bus.empty());
    }
}

TEST_F(SysinfoFakeTest, HardwareSmbiosStringTableAndTailBranches) {
    {
        hardware_base_fakes("sse");
        string table;
        string strings("dimm0", 5);
        strings.push_back('\0');
        strings.append("dimm1", 5);
        dmi_append_type17(table, 0x17, 0x1000, 24, 3200, 0, 0, strings);
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", table);
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_hardware_info().memory.module_count, 1U);
    }
    {
        hardware_base_fakes("sse");
        string table("xxxxxxxx");
        table[0] = static_cast<char>(17);
        table[1] = static_cast<char>(7);
        fake_sysinfo_file("/sys/firmware/dmi/tables/DMI", table);
        install_edac_empty();
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_hardware_info().memory.module_count, 0U);
    }
}

TEST_F(SysinfoFakeTest, HardwarePciDirectoryEmptyAndVendorMissing) {
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(vector<string>{});
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_TRUE(board.chipset.empty());
        EXPECT_TRUE(board.southbridge.empty());
        EXPECT_TRUE(board.bus.empty());
    }
    {
        hardware_base_fakes("sse", "15");
        fake_pci_directory(pci_names("0000:00:26.0", "0000:00:27.0"));
        fake_pci_device("0000:00:26.0", "0x060000\n", "0x8086\n", "0x1234\n");
        fake_pci_device("0000:00:27.0", "0x060100\n", "0x8086\n", "0x5678\n");
        fake_sysinfo_missing("/sys/bus/pci/devices/0000:00:26.0/vendor");
        fake_sysinfo_missing("/sys/bus/pci/devices/0000:00:27.0/vendor");
        local_sysinfo_probe probe;
        const auto& board = probe->get_hardware_info().board;
        EXPECT_TRUE(board.chipset.empty());
        EXPECT_TRUE(board.southbridge.empty());
        EXPECT_TRUE(board.bus.empty());
    }
}
#    endif
#endif

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(SysinfoFakeTest, ParseBrandFrequencyRejectsMalformedNumbers) {
    EXPECT_EQ(sysinfo::parse_brand_frequency("ab"), 0U);
    EXPECT_EQ(sysinfo::parse_brand_frequency("..ghz"), 0U);
    EXPECT_EQ(sysinfo::parse_brand_frequency("abc..mhz"), 0U);
}
#endif

#ifdef NEFORCE_PLATFORM_LINUX

TEST_F(SysinfoFakeTest, DiskStatusMatchesMountTargetBoundary) {
    fake_sysinfo_file("/proc/mounts", "/dev/proc /proc proc rw 0 0\n"
                                      "/dev/root / ext4 rw 0 0\n"
                                      "/dev/pro /pro fake rw 0 0\n");
    const auto info = sysinfo::disk_status("/proc/self");
    EXPECT_EQ(info.filesystem, "proc");
}

TEST_F(SysinfoFakeTest, DiskIoRatesHandlesRollbackAndNormalPercent) {
    string stats = diskstat_named_line("roll0", 100, 50, 1000) + diskstat_named_line("roll1", 100, 50, 0);
    fake_sysinfo_file("/proc/diskstats", stats);
    static_cast<void>(sysinfo::disk_io_rates());
    this_thread::sleep_for(milliseconds(50));
    stats = diskstat_named_line("roll0", 50, 25, 500) + diskstat_named_line("roll1", 100, 50, 10);
    fake_sysinfo_file("/proc/diskstats", stats);
    const auto values = sysinfo::disk_io_rates();
    bool found_roll0 = false;
    bool found_roll1 = false;
    for (const auto& value: values) {
        if (value.name == "roll0") {
            found_roll0 = true;
            EXPECT_DOUBLE_EQ(value.read_bytes_per_second, 0.0);
            EXPECT_DOUBLE_EQ(value.write_bytes_per_second, 0.0);
            EXPECT_DOUBLE_EQ(value.busy_percent, 0.0);
        }
        if (value.name == "roll1") {
            found_roll1 = true;
            EXPECT_GT(value.busy_percent, 0.0);
            EXPECT_LT(value.busy_percent, 100.0);
        }
    }
    EXPECT_TRUE(found_roll0);
    EXPECT_TRUE(found_roll1);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::disk_io_rates());
}

TEST_F(SysinfoFakeTest, CpuUsageBreakdownSubtractsGuestNice) {
    fake_sysinfo_file("/proc/stat", "cpu 0 0 0 0 0 0 0 0 0 0\n");
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    fake_sysinfo_file("/proc/stat", "cpu 0 100 0 0 0 0 0 0 0 10\n");
    const auto value = sysinfo::cpu_usage_breakdown();
    EXPECT_NEAR(value.nice, 90.0, 0.001);
    EXPECT_NEAR(value.guest_nice, 10.0, 0.001);
    clear_fake_sysinfo_files();
    static_cast<void>(sysinfo::cpu_usage_breakdown());
    static_cast<void>(sysinfo::cpu_usage_breakdown());
}

#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC)
TEST_F(SysinfoFakeTest, SysinfoConstructorCatchesInvalidNumaEntry) {
    hardware_base_fakes("sse");
    fake_sysinfo_file("/sys/devices/system/node/node0/cpulist", "abc\n");
    {
        stderr_silencer silence;
        local_sysinfo_probe probe;
        EXPECT_FALSE(probe->is_initialized());
    }
    clear_fake_sysinfo_files();
}

TEST_F(SysinfoFakeTest, OsReleasePrettyNameMissingEqualsAndShortValue) {
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/etc/os-release", "PRETTY_NAME\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_os_version_info().product_name, "Linux");
    }
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/etc/os-release", "PRETTY_NAME=X\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_os_version_info().product_name, "Linux X");
    }
}
#    endif
#endif

#ifdef NEFORCE_PLATFORM_LINUX

TEST_F(SysinfoFakeTest, CpuInfoRiscv32UsesHartCount) {
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "processor\t: 1\n"
                                       "mvendorid\t: 0x1\n"
                                       "isa\t\t: rv32imac\n");
    {
        fake_uname_scope uname("6.8.0", "riscv32");
        auto& inst = sysinfo::instance();
        inst.refresh();
        EXPECT_EQ(inst.get_architecture(), sysinfo::architecture::riscv32);
        EXPECT_EQ(inst.get_cpu_info().logical_processors, 2U);
        EXPECT_EQ(inst.get_cpu_info().vendor, "0x1");
        EXPECT_EQ(inst.get_cpu_info().features, "rv32imac");
    }
    clear_fake_sysinfo_files();
    sysinfo::instance().refresh();
}

TEST_F(SysinfoFakeTest, CpuInfoLoongarch32ParsesFields) {
    fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                       "CPU Family\t: Loongson-3A5000\n"
                                       "Model Name\t: Loongson-3A5000\n"
                                       "flags\t\t: fpu sse sse2\n"
                                       "CPU MHz\t\t: 2000.000\n"
                                       "CPU Cores\t: 4\n");
    {
        fake_uname_scope uname("6.8.0", "loongarch32");
        auto& inst = sysinfo::instance();
        inst.refresh();
        const auto& cpu = inst.get_cpu_info();
        EXPECT_EQ(inst.get_architecture(), sysinfo::architecture::loongarch32);
        EXPECT_EQ(cpu.vendor, "Loongson-3A5000");
        EXPECT_EQ(cpu.brand, "Loongson-3A5000");
        EXPECT_EQ(cpu.features, "fpu sse sse2");
        EXPECT_EQ(cpu.current_mhz, 2000U);
        EXPECT_EQ(cpu.cores, 4U);
    }
    clear_fake_sysinfo_files();
    sysinfo::instance().refresh();
}

#    if defined(NEFORCE_COMPILER_CLANG) || defined(NEFORCE_COMPILER_GNUC)
TEST_F(SysinfoFakeTest, CpuInfoIncompleteFirstProcessorKeepsScanning) {
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                           "vendor_id\t: GenuineIntel\n"
                                           "flags\t\t: fpu sse sse2\n"
                                           "cpu MHz\t\t: 3000.000\n"
                                           "cpu cores\t: 4\n"
                                           "\n"
                                           "processor\t: 1\n"
                                           "model name\t: Second Model\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().brand, "Second Model");
    }
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                           "model name\t: First Model\n"
                                           "flags\t\t: fpu sse sse2\n"
                                           "cpu MHz\t\t: 3000.000\n"
                                           "cpu cores\t: 4\n"
                                           "\n"
                                           "processor\t: 1\n"
                                           "vendor_id\t: GenuineIntel\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().vendor, "GenuineIntel");
        EXPECT_EQ(probe->get_cpu_info().brand, "First Model");
    }
    {
        hardware_base_fakes("sse");
        fake_sysinfo_file("/proc/cpuinfo", "processor\t: 0\n"
                                           "bogus\t\t: ignored\n"
                                           "\n"
                                           "processor\t: 1\n"
                                           "vendor_id\t: GenuineIntel\n"
                                           "model name\t: Second Model\n"
                                           "flags\t\t: fpu sse sse2\n"
                                           "cpu MHz\t\t: 3000.000\n"
                                           "cpu cores\t: 4\n");
        local_sysinfo_probe probe;
        EXPECT_EQ(probe->get_cpu_info().vendor, "GenuineIntel");
        EXPECT_EQ(probe->get_cpu_info().brand, "Second Model");
    }
}
#    endif
#endif
