#include <NeForce/core/exception/crash_dump.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <helper/emulation.hpp>
#include <gtest/gtest.h>
#include <csignal>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <fcntl.h>
#    include <sys/mman.h>
#    include <sys/resource.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
#ifdef NEFORCE_PLATFORM_LINUX
#    include <cstdio>
#    include <cstdlib>
#    include <ctime>
#    include <sys/prctl.h>
#    include <sys/types.h>
#endif
#if NEFORCE_SUPPORT_NATIVE_DUMP_LINUX
#    include <elf.h>
#endif
#if NEFORCE_SUPPORT_NATIVE_DUMP_FREEBSD
#    include <sys/types.h>
#    include <sys/elf_common.h>
#    include <sys/elf64.h>
#    include <sys/procfs.h>
#endif
using namespace neforce;

namespace {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_COMPILER_GNUC) && !defined(NEFORCE_COMPILER_MSVC)
    extern "C" void __gcov_dump(void) __attribute__((weak));
#endif

    void flush_coverage() noexcept {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_COMPILER_GNUC) && !defined(NEFORCE_COMPILER_MSVC)
        if (__gcov_dump != nullptr) {
            __gcov_dump();
        }
#endif
    }

    bool native_writer_available() {
#if NEFORCE_SUPPORT_NATIVE_DUMP
        return true;
#else
        return false;
#endif
    }

    string read_all(const path& target) {
        if (!target.exists()) {
            return string{};
        }
        file input(target, false, file_access::read, file_shared::share_read_write);
        if (!input.is_opened()) {
            return string{};
        }
        return input.read_binary();
    }

    struct captured_report {
        bool called{false};
        crash_dump::reason reason{crash_dump::reason::manual};
        bool written{false};
        string message;
        string file;
    };

    captured_report g_capture;

    void capture_report(const crash_dump::report& report, void*) noexcept {
        g_capture.called = true;
        g_capture.reason = report.reason;
        g_capture.written = report.written;
        g_capture.message = report.message;
        g_capture.file = report.file;
    }

    path g_death_directory;
    path g_death_marker;

    void record_crash(const crash_dump::report& report, void*) noexcept {
        string content{report.file};
        content.append("\n");
        content.append(report.message);
        static_cast<void>(filesystem::create_and_write(g_death_marker, content, false));
        flush_coverage();
    }

    void record_crash_deferred(const crash_dump::report& report, void*) noexcept {
        string content{report.file};
        content.append("\n");
        content.append(report.message);
        static_cast<void>(filesystem::create_and_write(g_death_marker, content, false));
    }

    path g_nested_directory;
    crash_dump::result g_nested_result;
    int g_nested_calls = 0;

    void reentrant_crash_callback(const crash_dump::report&, void*) noexcept {
        ++g_nested_calls;
        crash_dump::options nested;
        nested.directory = g_nested_directory;
        nested.file_prefix = "nested";
        nested.include_memory = false;
        g_nested_result = crash_dump::write(nested);
    }

    void terminate_during_write(const crash_dump::report&, void*) noexcept { std::terminate(); }

    void segfault_during_write(const crash_dump::report&, void*) noexcept { ::raise(SIGSEGV); }

#if defined(NEFORCE_SUPPORT_NATIVE_DUMP_LINUX)
    bool find_map_range(const char* name, uint64_t& start, uint64_t& end) {
        file maps(path{"/proc/self/maps"}, false, file_access::read);
        if (!maps.is_opened()) {
            return false;
        }
        const string text = maps.read();
        const string_view needle(name);
        size_t position = 0;
        string line;
        while (getline(text, position, line)) {
            const size_t name_at = line.find(needle);
            if (name_at == string::npos || name_at + needle.size() != line.size()) {
                continue;
            }
            const size_t dash = line.find('-');
            const size_t space = line.find(' ');
            if (dash == string::npos || space == string::npos || space <= dash) {
                continue;
            }
            start = to_uint64(line.view(0, dash), nullptr, 16);
            end = to_uint64(line.view(dash + 1, space - dash - 1), nullptr, 16);
            return true;
        }
        return false;
    }

    bool dump_loads_overlap(const path& target, const uint64_t start, const uint64_t end) {
        file input(target, false, file_access::read, file_shared::share_read_write);
        if (!input.is_opened()) {
            return true;
        }
        Elf64_Ehdr header{};
        if (input.read_binary(&header, sizeof(header)) != sizeof(header)) {
            return true;
        }
        if (!input.seek(static_cast<int64_t>(header.e_phoff), file_pointer::begin)) {
            return true;
        }
        for (uint16_t index = 0; index < header.e_phnum; ++index) {
            Elf64_Phdr segment{};
            if (input.read_binary(&segment, sizeof(segment)) != sizeof(segment)) {
                return true;
            }
            if (segment.p_type != PT_LOAD) {
                continue;
            }
            const uint64_t segment_start = segment.p_vaddr;
            const uint64_t segment_end = segment.p_vaddr + segment.p_memsz;
            if (segment_start < end && start < segment_end) {
                return true;
            }
        }
        return false;
    }
#endif
} // namespace


class CrashDumpTest : public ::testing::Test {
protected:
    void SetUp() override {
        directory_ = path::temp_directory_path() / path("neforce_crash_dump_test");
        static_cast<void>(filesystem::remove_all(directory_));
        static_cast<void>(filesystem::create_directories(directory_));
    }

    void TearDown() override { static_cast<void>(filesystem::remove_all(directory_)); }

    path directory_;
};

TEST_F(CrashDumpTest, FormatAndReasonNames) {
    EXPECT_EQ(to_string(crash_dump::format::automatic), "automatic");
    EXPECT_EQ(to_string(crash_dump::format::minidump), "minidump");
    EXPECT_EQ(to_string(crash_dump::format::elf_core), "elf-core");
    EXPECT_EQ(to_string(crash_dump::reason::manual), "manual");
    EXPECT_EQ(to_string(crash_dump::reason::fatal_signal), "fatal-signal");
    EXPECT_EQ(to_string(crash_dump::reason::unhandled_exception), "unhandled-exception");
    EXPECT_EQ(to_string(crash_dump::reason::structured_exception), "structured-exception");
}

TEST_F(CrashDumpTest, NativeFormatMatchesPlatform) {
#if NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(crash_dump::native_format(), crash_dump::format::minidump);
#else
    EXPECT_EQ(crash_dump::native_format(), crash_dump::format::elf_core);
#endif
    EXPECT_EQ(crash_dump::native_supported(), native_writer_available());
}

TEST_F(CrashDumpTest, ManualDumpWritesNativeFile) {
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "manual";
    options.include_memory = false;

    const auto result = crash_dump::write(options);
    ASSERT_EQ(result.written, native_writer_available());
    EXPECT_EQ(result.format, crash_dump::native_format());
    if (!native_writer_available()) {
        return;
    }
    ASSERT_TRUE(result.file.exists());
    EXPECT_EQ(result.error, 0);
    EXPECT_EQ(result.bytes, static_cast<uint64_t>(filesystem::size(result.file).bytes()));
    EXPECT_TRUE(result.file.filename().contains("manual-"));
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(result.file.extension(), "dmp");
#else
    EXPECT_EQ(result.file.extension(), "core");
#endif
}

TEST_F(CrashDumpTest, ManualDumpProducesValidElfCore) {
#ifdef NEFORCE_SUPPORT_NATIVE_DUMP_POSIX
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "elf";
    options.include_memory = false;

    const auto result = crash_dump::write(options);
    ASSERT_TRUE(result.written);

    file input(result.file, false, file_access::read, file_shared::share_read_write);
    ASSERT_TRUE(input.is_opened());
    Elf64_Ehdr header{};
    ASSERT_EQ(input.read_binary(&header, sizeof(header)), sizeof(header));
    EXPECT_EQ(memory_compare(header.e_ident, ELFMAG, SELFMAG), 0);
    EXPECT_EQ(static_cast<int>(header.e_ident[EI_CLASS]), ELFCLASS64);
    EXPECT_EQ(static_cast<int>(header.e_ident[EI_DATA]), ELFDATA2LSB);
    EXPECT_EQ(static_cast<int>(header.e_type), ET_CORE);
#    ifdef NEFORCE_SUPPORT_NATIVE_DUMP_FREEBSD
    EXPECT_EQ(static_cast<int>(header.e_ident[EI_OSABI]), ELFOSABI_FREEBSD);
#    else
    EXPECT_EQ(static_cast<int>(header.e_ident[EI_OSABI]), ELFOSABI_NONE);
#    endif
#    if defined(NEFORCE_ARCH_X86_64)
    EXPECT_EQ(static_cast<int>(header.e_machine), EM_X86_64);
#    else
    EXPECT_EQ(static_cast<int>(header.e_machine), EM_AARCH64);
#    endif
    EXPECT_GE(static_cast<int>(header.e_phnum), 1);
    EXPECT_EQ(header.e_phoff, sizeof(Elf64_Ehdr));
    EXPECT_EQ(header.e_phentsize, sizeof(Elf64_Phdr));

    Elf64_Phdr note{};
    ASSERT_EQ(header.e_phnum >= 1, true);
    ASSERT_EQ(input.read_binary(&note, sizeof(note)), sizeof(note));
    EXPECT_EQ(static_cast<int>(note.p_type), PT_NOTE);
    EXPECT_GT(note.p_filesz, 0U);
    EXPECT_LE(note.p_offset + note.p_filesz, result.bytes);
#else
    GTEST_SKIP() << "skip in platform without native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpUsesFreebsdNotes) {
#if NEFORCE_SUPPORT_NATIVE_DUMP_FREEBSD
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "freebsd";
    options.include_memory = false;

    const auto result = crash_dump::write(options);
    ASSERT_TRUE(result.written);

    file input(result.file, false, file_access::read, file_shared::share_read_write);
    ASSERT_TRUE(input.is_opened());
    Elf64_Ehdr header{};
    ASSERT_EQ(input.read_binary(&header, sizeof(header)), sizeof(header));

    Elf64_Phdr note{};
    ASSERT_EQ(input.read_binary(&note, sizeof(note)), sizeof(note));
    ASSERT_EQ(static_cast<int>(note.p_type), PT_NOTE);
    ASSERT_TRUE(input.seek(static_cast<int64_t>(note.p_offset), file_pointer::begin));

    Elf64_Nhdr note_header{};
    ASSERT_EQ(input.read_binary(&note_header, sizeof(note_header)), sizeof(note_header));
    EXPECT_EQ(static_cast<int>(note_header.n_type), NT_PRPSINFO);
    EXPECT_EQ(note_header.n_namesz, sizeof("FreeBSD"));
    char name[sizeof("FreeBSD")]{};
    ASSERT_EQ(input.read_binary(name, sizeof(name)), sizeof(name));
    EXPECT_EQ(memory_compare(name, "FreeBSD", sizeof(name)), 0);

    prpsinfo_t info{};
    ASSERT_EQ(input.read_binary(&info, sizeof(info)), sizeof(info));
    EXPECT_EQ(info.pr_version, PRPSINFO_VERSION);
    EXPECT_EQ(info.pr_psinfosz, sizeof(prpsinfo_t));
    EXPECT_EQ(info.pr_pid, process::current_id());
    EXPECT_GT(string_length(info.pr_fname), 0U);

    const auto note_prefix = static_cast<int64_t>(sizeof(Elf64_Nhdr) + sizeof("FreeBSD"));
    const auto prpsinfo_end = static_cast<int64_t>(note.p_offset) + note_prefix +
                              static_cast<int64_t>((sizeof(prpsinfo_t) + 3U) & ~size_t(3U));
    ASSERT_TRUE(input.seek(prpsinfo_end, file_pointer::begin));

    Elf64_Nhdr status_header{};
    ASSERT_EQ(input.read_binary(&status_header, sizeof(status_header)), sizeof(status_header));
    EXPECT_EQ(static_cast<int>(status_header.n_type), NT_PRSTATUS);
    EXPECT_EQ(status_header.n_namesz, sizeof("FreeBSD"));
    char status_name[sizeof("FreeBSD")]{};
    ASSERT_EQ(input.read_binary(status_name, sizeof(status_name)), sizeof(status_name));
    prstatus_t status{};
    ASSERT_EQ(input.read_binary(&status, sizeof(status)), sizeof(status));
    EXPECT_EQ(status.pr_version, PRSTATUS_VERSION);
    EXPECT_EQ(status.pr_statussz, sizeof(prstatus_t));
    EXPECT_EQ(status.pr_gregsetsz, sizeof(gregset_t));
    EXPECT_GT(status.pr_pid, 0);

    const auto status_end = prpsinfo_end + note_prefix + static_cast<int64_t>((sizeof(prstatus_t) + 3U) & ~size_t(3U));
    if (input.seek(status_end, file_pointer::begin)) {
        Elf64_Nhdr fpregs_header{};
        if (input.read_binary(&fpregs_header, sizeof(fpregs_header)) == sizeof(fpregs_header) &&
            fpregs_header.n_type == NT_FPREGSET) {
            EXPECT_EQ(fpregs_header.n_descsz, sizeof(fpregset_t));
        }
    }
#else
    GTEST_SKIP() << "skip in non-FreeBSD platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpProducesMinidumpHeader) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "mdmp";
    options.include_memory = false;

    const auto result = crash_dump::write(options);
    ASSERT_TRUE(result.written);

    file input(result.file, false, file_access::read, file_shared::share_read_write);
    ASSERT_TRUE(input.is_opened());
    char signature[4]{};
    ASSERT_EQ(input.read_binary(signature, sizeof(signature)), sizeof(signature));
    EXPECT_EQ(memory_compare(signature, "MDMP", 4), 0);
#else
    GTEST_SKIP() << "skip in non-Windows platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpIncludesMemoryWithinLimits) {
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "memory";
    options.include_memory = true;
    options.max_segments = 2;
    options.max_file_bytes = 4ULL * 1024ULL * 1024ULL;

    const auto result = crash_dump::write(options);
    if (!native_writer_available()) {
        EXPECT_FALSE(result.written);
        return;
    }
    ASSERT_TRUE(result.written);
    EXPECT_LE(result.segments, 2U);
    EXPECT_LE(static_cast<uint64_t>(filesystem::size(result.file).bytes()), 8ULL * 1024ULL * 1024ULL);
    EXPECT_TRUE(result.truncated);
}

TEST_F(CrashDumpTest, ManualDumpHonorsSegmentByteLimit) {
#if !defined(NEFORCE_SUPPORT_NATIVE_DUMP_LINUX) && !defined(NEFORCE_SUPPORT_NATIVE_DUMP_FREEBSD)
    GTEST_SKIP() << "the segment byte limit only applies to ELF core writers";
#else
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "segment-limit";
    options.include_memory = true;
    options.max_segments = 4096;
    options.max_segment_bytes = 4096;
    options.max_file_bytes = 4ULL * 1024ULL * 1024ULL;

    const auto result = crash_dump::write(options);
    if (!native_writer_available()) {
        EXPECT_FALSE(result.written);
        return;
    }
    ASSERT_TRUE(result.written);
    EXPECT_TRUE(result.truncated);
    EXPECT_LE(static_cast<uint64_t>(filesystem::size(result.file).bytes()), 8ULL * 1024ULL * 1024ULL);
#endif
}

TEST_F(CrashDumpTest, ManualDumpFailsForMissingDirectory) {
    crash_dump::options options;
    options.directory = directory_ / path("missing") / path("nested");
    options.file_prefix = "missing";

    const auto result = crash_dump::write(options);
    if (!native_writer_available()) {
        return;
    }
    EXPECT_FALSE(result.written);
    EXPECT_NE(result.error, 0);
    EXPECT_TRUE(result.file.empty());
}

TEST_F(CrashDumpTest, ManualDumpSanitizesPrefix) {
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "bad/prefix name";
    options.include_memory = false;

    const auto result = crash_dump::write(options);
    ASSERT_EQ(result.written, native_writer_available());
    if (!native_writer_available()) {
        return;
    }
    EXPECT_TRUE(result.file.filename().contains("bad_prefix_name-"));
}

TEST_F(CrashDumpTest, ManualDumpUsesUniqueNames) {
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "unique";
    options.include_memory = false;

    const auto first = crash_dump::write(options);
    const auto second = crash_dump::write(options);
    ASSERT_EQ(first.written, native_writer_available());
    ASSERT_EQ(second.written, native_writer_available());
    if (!native_writer_available()) {
        return;
    }
    EXPECT_NE(first.file.str(), second.file.str());
    EXPECT_TRUE(first.file.exists());
    EXPECT_TRUE(second.file.exists());
}

TEST_F(CrashDumpTest, ManualDumpInvokesCallback) {
    g_capture = captured_report{};

    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "callback";
    options.include_memory = false;
    options.callback = capture_report;

    const auto result = crash_dump::write(options);
    ASSERT_TRUE(g_capture.called);
    EXPECT_EQ(g_capture.reason, crash_dump::reason::manual);
    EXPECT_EQ(g_capture.written, result.written);
    EXPECT_TRUE(g_capture.message.contains("manual dump"));
    if (result.written) {
        EXPECT_EQ(g_capture.file, result.file.str());
        EXPECT_TRUE(g_capture.message.contains(result.file.filename()));
    }
}

TEST_F(CrashDumpTest, InstallAndUninstallHandlers) {
    ASSERT_FALSE(crash_dump::handlers_installed());

    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "installed";
    options.include_memory = false;

    EXPECT_TRUE(crash_dump::install_handlers(options));
    EXPECT_TRUE(crash_dump::handlers_installed());
    EXPECT_TRUE(crash_dump::install_handlers(options));
    EXPECT_TRUE(crash_dump::handlers_installed());

    crash_dump::uninstall_handlers();
    EXPECT_FALSE(crash_dump::handlers_installed());
    crash_dump::uninstall_handlers();
    EXPECT_FALSE(crash_dump::handlers_installed());
}

TEST_F(CrashDumpTest, UninstallRestoresDefaultSignalAction) {
#ifdef NEFORCE_PLATFORM_POSIX
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "restored";
    options.include_memory = false;
    ASSERT_TRUE(crash_dump::install_handlers(options));
    ASSERT_TRUE(crash_dump::install_handlers(options));
    crash_dump::uninstall_handlers();
    ASSERT_FALSE(crash_dump::handlers_installed());

    const string target = directory_.str();
    EXPECT_EXIT(
            {
                static_cast<void>(::chdir(target.data()));
                ::raise(SIGSEGV);
            },
            ::testing::KilledBySignal(SIGSEGV), "");
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, FatalSignalWritesCore) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    static_cast<void>(filesystem::remove(g_death_marker));
    g_death_directory = directory_;
    g_death_marker = directory_ / path("signal-report.txt");

    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "fatal";
                options.include_memory = false;
                options.callback = record_crash;
                crash_dump::install_handlers(options);
                ::raise(SIGSEGV);
            },
            ::testing::ExitedWithCode(128 + SIGSEGV), "");

    ASSERT_TRUE(g_death_marker.exists());
    const string recorded = read_all(g_death_marker);
    EXPECT_TRUE(recorded.contains("fatal-"));
    EXPECT_TRUE(recorded.contains("fatal signal"));
    const path core(recorded.substr(0, recorded.find('\n')));
    EXPECT_TRUE(core.exists());
    EXPECT_GT(static_cast<uint64_t>(filesystem::size(core).bytes()), 0U);
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, FatalSignalFallsBackWithoutWriter) {
#if defined(NEFORCE_PLATFORM_POSIX) && !defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    static_cast<void>(filesystem::remove(g_death_marker));
    g_death_directory = directory_;
    g_death_marker = directory_ / path("fallback-report.txt");

    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "fallback";
                options.include_memory = false;
                options.callback = record_crash;
                crash_dump::install_handlers(options);
                ::rlimit limit{};
                limit.rlim_cur = 0;
                limit.rlim_max = 0;
                static_cast<void>(::setrlimit(RLIMIT_CORE, &limit));
                ::raise(SIGSEGV);
            },
            ::testing::KilledBySignal(SIGSEGV), "");

    ASSERT_TRUE(g_death_marker.exists());
    const string recorded = read_all(g_death_marker);
    EXPECT_TRUE(recorded.contains("fatal signal"));
    EXPECT_TRUE(recorded.contains("dump-failed"));
#else
    GTEST_SKIP() << "skip in platform with a native dump writer";
#endif
}

TEST_F(CrashDumpTest, TerminateWritesCore) {
#ifdef NEFORCE_PLATFORM_POSIX
    static_cast<void>(filesystem::remove(g_death_marker));
    g_death_directory = directory_;
    g_death_marker = directory_ / path("terminate-report.txt");

    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "terminate";
                options.include_memory = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                try {
                    throw std::runtime_error("crash dump test");
                } catch (...) {
                    std::terminate();
                }
            },
            ::testing::ExitedWithCode(128 + SIGABRT), "");

    ASSERT_TRUE(g_death_marker.exists());
    const string recorded = read_all(g_death_marker);
    EXPECT_TRUE(recorded.contains("terminate: crash dump test"));
#    if defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    EXPECT_TRUE(recorded.contains("terminate-"));
    const path core(recorded.substr(0, recorded.find('\n')));
    EXPECT_TRUE(core.exists());
#    endif
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpEmptyAndOversizedPrefixes) {
    crash_dump::options empty_prefix;
    empty_prefix.directory = directory_;
    empty_prefix.file_prefix = "";
    empty_prefix.include_memory = false;
    const auto empty_result = crash_dump::write(empty_prefix);
    ASSERT_EQ(empty_result.written, native_writer_available());
    if (empty_result.written) {
        EXPECT_TRUE(empty_result.file.filename().contains("nexusforce-"));
    }

    crash_dump::options long_prefix;
    long_prefix.directory = directory_;
    long_prefix.file_prefix = string(130, 'a');
    long_prefix.include_memory = false;
    const auto long_result = crash_dump::write(long_prefix);
    ASSERT_EQ(long_result.written, native_writer_available());
    if (long_result.written) {
        const string filename = long_result.file.filename();
        EXPECT_EQ(filename.find(string(95, 'a')), 0u);
        EXPECT_EQ(filename.find(string(96, 'a')), string::npos);
    }
}

TEST_F(CrashDumpTest, ReentrantWriteFromCallbackReturnsBusy) {
    g_nested_directory = directory_;
    g_nested_result = crash_dump::result{};
    g_nested_calls = 0;
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "outer";
    options.include_memory = false;
    options.callback = reentrant_crash_callback;
    const auto outer_result = crash_dump::write(options);
    EXPECT_EQ(g_nested_calls, 1);
    EXPECT_FALSE(g_nested_result.written);
    EXPECT_NE(g_nested_result.error, 0);
    EXPECT_EQ(g_nested_result.file.empty(), true);
    EXPECT_EQ(outer_result.written, native_writer_available());
    if (outer_result.written) {
        EXPECT_TRUE(outer_result.file.exists());
    }
}

TEST_F(CrashDumpTest, InstallHandlersRejectsOversizedDirectory) {
    crash_dump::options options;
    options.directory = path(string(2100, 'd'));
    options.install_terminate_handler = false;
    options.install_signal_handlers = false;
    options.install_exception_filter = false;
    EXPECT_FALSE(crash_dump::install_handlers(options));
    EXPECT_FALSE(crash_dump::handlers_installed());
    crash_dump::uninstall_handlers();
    EXPECT_FALSE(crash_dump::handlers_installed());
}

TEST_F(CrashDumpTest, ManualDumpFilenameAndMessageFields) {
    g_capture = captured_report{};
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "fields";
    options.include_memory = false;
    options.max_file_bytes = 0;
    options.callback = capture_report;

    const auto result = crash_dump::write(options);
    ASSERT_EQ(result.written, native_writer_available());
    ASSERT_TRUE(g_capture.called);
    EXPECT_TRUE(g_capture.message.contains("manual dump"));
    EXPECT_TRUE(g_capture.message.contains(" thread="));
    if (!result.written) {
        EXPECT_TRUE(g_capture.message.contains("dump-failed"));
        return;
    }
    EXPECT_TRUE(g_capture.message.contains("segments=0"));
    EXPECT_TRUE(g_capture.message.contains(" bytes="));
    EXPECT_FALSE(g_capture.message.contains("segments=00"));
    EXPECT_TRUE(g_capture.message.ends_with("segments=0"));

    const string name = result.file.filename();
    const string expected_prefix = "fields-";
    EXPECT_EQ(name.find(expected_prefix), 0u);
    const size_t stamp_at = expected_prefix.size();
    ASSERT_GE(name.size(), stamp_at + 8u + 1u + 6u + 1u + 5u);
    for (size_t index = 0; index < 8; ++index) {
        const char digit = name[stamp_at + index];
        EXPECT_TRUE(digit >= '0' && digit <= '9');
    }
    EXPECT_EQ(name[stamp_at + 8u], '-');
    for (size_t index = 0; index < 6; ++index) {
        const char digit = name[stamp_at + 9u + index];
        EXPECT_TRUE(digit >= '0' && digit <= '9');
    }
    EXPECT_EQ(name[stamp_at + 15u], '-');
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(name.contains(".dmp"));
#else
    EXPECT_TRUE(name.contains(".core"));
#endif
    EXPECT_FALSE(name.contains("-0.core"));
}

TEST_F(CrashDumpTest, ManualDumpSanitizesPrefixBoundaryCharacters) {
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "azAZ09-_`{@[/:";
    options.include_memory = false;
    const auto result = crash_dump::write(options);
    ASSERT_EQ(result.written, native_writer_available());
    if (!result.written) {
        return;
    }
    EXPECT_TRUE(result.file.filename().starts_with("azAZ09-_______"));
    EXPECT_FALSE(result.file.filename().contains("`"));
    EXPECT_FALSE(result.file.filename().contains("/"));
}

TEST_F(CrashDumpTest, ManualDumpEmptyDirectoryUsesWorkingDirectory) {
#ifdef NEFORCE_PLATFORM_POSIX
    const path original = path::current_path();
    ASSERT_EQ(::chdir(directory_.str().data()), 0);
    crash_dump::options options;
    options.include_memory = false;
    options.file_prefix = "cwd";
    const auto result = crash_dump::write(options);
    const bool existed = result.file.exists();
    const string name = result.file.filename();
    ASSERT_EQ(::chdir(original.str().data()), 0);
    ASSERT_EQ(result.written, native_writer_available());
    if (result.written) {
        EXPECT_TRUE(existed);
        EXPECT_TRUE(name.starts_with("cwd-"));
    }
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpExactSegmentAndByteLimitsKeepAllSegments) {
#ifdef NEFORCE_SUPPORT_NATIVE_DUMP_POSIX
    crash_dump::options unlimited;
    unlimited.directory = directory_;
    unlimited.file_prefix = "unlimited";
    unlimited.include_memory = true;
    unlimited.max_segments = 0;
    unlimited.max_segment_bytes = 0;
    unlimited.max_file_bytes = 0;
    const auto baseline = crash_dump::write(unlimited);
    ASSERT_TRUE(baseline.written);
    EXPECT_GT(baseline.segments, 0U);

    crash_dump::options bounded = unlimited;
    bounded.file_prefix = "bounded-segments";
    bounded.max_segments = 2;
    const auto bounded_result = crash_dump::write(bounded);
    ASSERT_TRUE(bounded_result.written);
    EXPECT_LE(bounded_result.segments, 2U);
    EXPECT_EQ(bounded_result.segments, 2U);
    EXPECT_TRUE(bounded_result.truncated);

    crash_dump::options exact = unlimited;
    exact.file_prefix = "exact-file-budget";
    exact.max_file_bytes = baseline.bytes;
    const auto exact_result = crash_dump::write(exact);
    ASSERT_TRUE(exact_result.written);
    EXPECT_EQ(exact_result.segments, baseline.segments);
    EXPECT_EQ(exact_result.bytes, baseline.bytes);

    crash_dump::options tiny = unlimited;
    tiny.file_prefix = "tiny-file-budget";
    tiny.max_file_bytes = 1;
    const auto tiny_result = crash_dump::write(tiny);
    ASSERT_TRUE(tiny_result.written);
    EXPECT_EQ(tiny_result.segments, 0U);
    EXPECT_TRUE(tiny_result.truncated);
#else
    GTEST_SKIP() << "skip in platform without native dump writer";
#endif
}

TEST_F(CrashDumpTest, InstallHandlersOptionToggles) {
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "toggles";
    options.include_memory = false;

    options.install_terminate_handler = true;
    options.install_signal_handlers = false;
    options.install_exception_filter = false;
    EXPECT_TRUE(crash_dump::install_handlers(options));
    crash_dump::uninstall_handlers();

    options.install_terminate_handler = false;
    options.install_signal_handlers = true;
    options.install_exception_filter = true;
    options.kernel_core_fallback = false;
    EXPECT_TRUE(crash_dump::install_handlers(options));
    crash_dump::uninstall_handlers();

    options.install_terminate_handler = false;
    options.install_signal_handlers = false;
    options.install_exception_filter = false;
    EXPECT_FALSE(crash_dump::install_handlers(options));
    crash_dump::uninstall_handlers();
    EXPECT_FALSE(crash_dump::handlers_installed());

    options.directory = path{};
    options.install_terminate_handler = true;
    EXPECT_TRUE(crash_dump::install_handlers(options));
    crash_dump::uninstall_handlers();
}

TEST_F(CrashDumpTest, ManualDumpTruncatesSummaryAtCapacity) {
#ifdef NEFORCE_PLATFORM_FREEBSD
    GTEST_SKIP() << "FreeBSD PATH_MAX cannot hold a dump path long enough to truncate the summary";
#else
    path long_directory = directory_;
#    if defined(NEFORCE_PLATFORM_WINDOWS)
    long_directory = path{R"(\\?\)"} / long_directory;
#    endif
#    if defined(NEFORCE_PLATFORM_MACOS)
    for (int depth = 0; depth < 4; ++depth) {
        long_directory = long_directory / path(string(180, 'd'));
    }
#    else
    for (int depth = 0; depth < 7; ++depth) {
        long_directory = long_directory / path(string(180, 'd'));
    }
#    endif
    ASSERT_TRUE(filesystem::create_directories(long_directory));

    g_capture = captured_report{};
    crash_dump::options options;
    options.directory = long_directory;
    options.file_prefix = "summary";
    options.include_memory = false;
    options.callback = capture_report;
    const auto result = crash_dump::write(options);
    ASSERT_EQ(result.written, native_writer_available());
    ASSERT_TRUE(g_capture.called);
    if (!result.written) {
        return;
    }
    EXPECT_GT(g_capture.file.size(), 1024U);
    EXPECT_EQ(g_capture.message.size(), 1023U);
    EXPECT_TRUE(g_capture.message.starts_with("manual dump"));
#endif
}

TEST_F(CrashDumpTest, FatalSignalsWriteCoresForAllHandledSignals) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    const int signals[] = {SIGABRT, SIGILL, SIGFPE, SIGBUS};
    for (const int signal_number: signals) {
        static_cast<void>(filesystem::remove(g_death_marker));
        g_death_directory = directory_;
        g_death_marker = directory_ / path("signal-report.txt");
        EXPECT_EXIT(
                {
                    crash_dump::options options;
                    options.directory = g_death_directory;
                    options.file_prefix = "fatal";
                    options.include_memory = false;
                    options.callback = record_crash;
                    crash_dump::install_handlers(options);
                    ::raise(signal_number);
                },
                ::testing::ExitedWithCode(128 + signal_number), "");
        ASSERT_TRUE(g_death_marker.exists());
        const string recorded = read_all(g_death_marker);
        EXPECT_TRUE(recorded.contains("fatal-"));
        EXPECT_TRUE(recorded.contains("fatal signal"));
    }
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, TerminateExceptionKindsAreReportedAndFlushed) {
#ifdef NEFORCE_PLATFORM_POSIX
    g_death_directory = directory_;

    g_death_marker = directory_ / path("terminate-neforce.txt");
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "terminate";
                options.include_memory = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                try {
                    throw value_exception("neforce terminate");
                } catch (...) {
                    std::terminate();
                }
            },
            ::testing::ExitedWithCode(128 + SIGABRT), "");
    ASSERT_TRUE(g_death_marker.exists());
    EXPECT_TRUE(read_all(g_death_marker).contains("terminate: neforce terminate"));

    g_death_marker = directory_ / path("terminate-unknown.txt");
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "terminate";
                options.include_memory = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                try {
                    throw 7;
                } catch (...) {
                    std::terminate();
                }
            },
            ::testing::ExitedWithCode(128 + SIGABRT), "");
    ASSERT_TRUE(g_death_marker.exists());
    EXPECT_TRUE(read_all(g_death_marker).contains("terminate: Unknown exception"));

    g_death_marker = directory_ / path("terminate-empty.txt");
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "terminate";
                options.include_memory = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                try {
                    throw exception();
                } catch (...) {
                    std::terminate();
                }
            },
            ::testing::ExitedWithCode(128 + SIGABRT), "");
    ASSERT_TRUE(g_death_marker.exists());
    EXPECT_TRUE(read_all(g_death_marker).contains("terminate"));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpWritesCoreWithClosedStandardInput) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    const int saved = ::dup(STDIN_FILENO);
    ASSERT_GE(saved, 0);
    ASSERT_EQ(::close(STDIN_FILENO), 0);
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "closed-stdin";
    options.include_memory = true;
    options.max_segments = 4096;
    options.max_segment_bytes = 0;
    options.max_file_bytes = 0;
    const auto result = crash_dump::write(options);
    ASSERT_EQ(::dup2(saved, STDIN_FILENO), STDIN_FILENO);
    static_cast<void>(::close(saved));
    ASSERT_TRUE(result.written);
    EXPECT_GT(result.segments, 0U);
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpFailsForOversizedDirectoryPath) {
    crash_dump::options options;
    options.directory = path(string(2030, 'd'));
    options.file_prefix = "oversized-path";
    options.include_memory = false;
    const auto result = crash_dump::write(options);
    EXPECT_FALSE(result.written);
    EXPECT_TRUE(result.file.empty());
}

TEST_F(CrashDumpTest, ManualDumpUsesNegativeTimezoneOffset) {
#ifdef NEFORCE_PLATFORM_LINUX
    const char* previous = ::getenv("TZ");
    const bool had_timezone = previous != nullptr;
    const string saved = had_timezone ? string(previous) : string();
    ASSERT_EQ(::setenv("TZ", "XXX+05", 1), 0);
    ::tzset();
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "negative-tz";
    options.include_memory = false;
    const auto result = crash_dump::write(options);
    if (had_timezone) {
        ASSERT_EQ(::setenv("TZ", saved.data(), 1), 0);
    } else {
        ASSERT_EQ(::unsetenv("TZ"), 0);
    }
    ::tzset();
    ASSERT_EQ(result.written, native_writer_available());
    if (result.written) {
        EXPECT_TRUE(result.file.filename().starts_with("negative-tz-"));
    }
#else
    GTEST_SKIP() << "skip in non-Linux platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpSkipsVvarAndDeviceMappings) {
#if defined(NEFORCE_SUPPORT_NATIVE_DUMP_LINUX)
    uint64_t vvar_start = 0;
    uint64_t vvar_end = 0;
    const bool has_vvar = find_map_range("[vvar]", vvar_start, vvar_end);

    string mapping_path = "/dev/shm/neforce_crash_dump_mapping_";
    mapping_path.append(to_string(::getpid()));
    const int fd = ::open(mapping_path.data(), O_RDWR | O_CREAT | O_TRUNC, 0600);
    ASSERT_GE(fd, 0);
    ASSERT_EQ(::ftruncate(fd, 4096), 0);
    void* mapped = ::mmap(nullptr, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
    ASSERT_NE(mapped, MAP_FAILED);
    static_cast<void>(::unlink(mapping_path.data()));
    static_cast<void>(::close(fd));

    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "special-mappings";
    options.include_memory = true;
    options.max_segments = 4096;
    options.max_segment_bytes = 0;
    options.max_file_bytes = 0;
    const auto result = crash_dump::write(options);
    const bool vvar_overlap = has_vvar && dump_loads_overlap(result.file, vvar_start, vvar_end);
    const auto mapped_start = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mapped));
    const bool device_overlap = dump_loads_overlap(result.file, mapped_start, mapped_start + 4096U);
    static_cast<void>(::munmap(mapped, 4096));
    ASSERT_TRUE(result.written);
    if (has_vvar) {
        EXPECT_FALSE(vvar_overlap);
    }
    EXPECT_FALSE(device_overlap);
#else
    GTEST_SKIP() << "skip in platform without Linux native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpReportsWriteFailuresAtMultipleFileSizes) {
#if defined(NEFORCE_PLATFORM_POSIX)
    const auto previous_handler = ::signal(SIGXFSZ, SIG_IGN);
    struct ::rlimit original{};
    ASSERT_EQ(::getrlimit(RLIMIT_FSIZE, &original), 0);
    const uint64_t limits[] = {1, 64, 120, 128, 140, 200, 300, 512, 1024, 2048, 4096, 8192, 16384};
    int index = 0;
    for (const uint64_t value: limits) {
        string directory_name = "write-failure-";
        directory_name.append(to_string(index++));
        const path target = directory_ / path(directory_name);
        ASSERT_TRUE(filesystem::create_directories(target));
        struct ::rlimit limited{};
        limited.rlim_cur = static_cast<::rlim_t>(value);
        limited.rlim_max = original.rlim_max;
        ASSERT_EQ(::setrlimit(RLIMIT_FSIZE, &limited), 0);
        for (int memory = 0; memory < 2; ++memory) {
            crash_dump::options options;
            options.directory = target;
            options.file_prefix = "partial";
            options.include_memory = memory == 1;
            options.max_segments = 4096;
            options.max_segment_bytes = 0;
            options.max_file_bytes = 0;
            const auto result = crash_dump::write(options);
            if (memory == 1 || value <= 2048U) {
                EXPECT_FALSE(result.written);
                EXPECT_TRUE(result.file.empty());
            }
        }
        EXPECT_EQ(::setrlimit(RLIMIT_FSIZE, &original), 0);
    }
    static_cast<void>(::signal(SIGXFSZ, previous_handler));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, InstallHandlersAcceptsLargestDirectory) {
#ifdef NEFORCE_PLATFORM_POSIX
    crash_dump::options options;
    options.directory = path(string(2047, 'd'));
    options.install_terminate_handler = true;
    options.install_signal_handlers = false;
    options.install_exception_filter = false;
    EXPECT_TRUE(crash_dump::install_handlers(options));
    crash_dump::uninstall_handlers();
    EXPECT_FALSE(crash_dump::handlers_installed());

    crash_dump::options oversized = options;
    oversized.directory = path(string(2048, 'd'));
    EXPECT_FALSE(crash_dump::install_handlers(oversized));
    crash_dump::uninstall_handlers();
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, FatalSignalReportsSegfaultAddress) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "fault address reporting is unreliable under user-mode emulation";
    }
    static_cast<void>(filesystem::remove(g_death_marker));
    g_death_directory = directory_;
    g_death_marker = directory_ / path("segfault-address.txt");
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "segfault";
                options.include_memory = false;
                options.callback = record_crash;
                crash_dump::install_handlers(options);
                *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(1)) = 1;
            },
            ::testing::ExitedWithCode(128 + SIGSEGV), "");
    ASSERT_TRUE(g_death_marker.exists());
    const string recorded = read_all(g_death_marker);
    EXPECT_TRUE(recorded.contains("SIGSEGV"));
    EXPECT_TRUE(recorded.contains(" address=0x0000000000000001"));
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, TerminateLongStandardExceptionIsTruncated) {
#ifdef NEFORCE_PLATFORM_POSIX
    static_cast<void>(filesystem::remove(g_death_marker));
    g_death_directory = directory_;
    g_death_marker = directory_ / path("terminate-long.txt");
    EXPECT_EXIT(
            {
                const string message(400, 'r');
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "terminate";
                options.include_memory = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                try {
                    throw std::runtime_error(message.data());
                } catch (...) {
                    std::terminate();
                }
            },
            ::testing::ExitedWithCode(128 + SIGABRT), "");
    ASSERT_TRUE(g_death_marker.exists());
    const string recorded = read_all(g_death_marker);
    EXPECT_TRUE(recorded.contains(string(255, 'r')));
    EXPECT_FALSE(recorded.contains(string(256, 'r')));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, FatalSignalFallsBackWhenDumpWriteFails) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    const path blocker = directory_ / path("blocker");
    const string payload = "not a directory";
    ASSERT_TRUE(filesystem::create_and_write(blocker, payload, false));

    g_death_directory = directory_;
    g_death_marker = directory_ / path("fallback-write.txt");
    static_cast<void>(filesystem::remove(g_death_marker));
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = blocker / path("nested");
                options.file_prefix = "fallback";
                options.include_memory = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                ::raise(SIGSEGV);
            },
            ::testing::KilledBySignal(SIGSEGV), "");
    ASSERT_TRUE(g_death_marker.exists());
    const string recorded = read_all(g_death_marker);
    EXPECT_TRUE(recorded.contains("fatal signal"));
    EXPECT_TRUE(recorded.contains("dump-failed"));

    g_death_marker = directory_ / path("fallback-disabled.txt");
    static_cast<void>(filesystem::remove(g_death_marker));
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = blocker / path("nested");
                options.file_prefix = "fallback";
                options.include_memory = false;
                options.kernel_core_fallback = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                ::raise(SIGSEGV);
            },
            ::testing::ExitedWithCode(128 + SIGSEGV), "");
    ASSERT_TRUE(g_death_marker.exists());
    const string disabled_recorded = read_all(g_death_marker);
    EXPECT_TRUE(disabled_recorded.contains("fatal signal"));
    EXPECT_TRUE(disabled_recorded.contains("dump-failed"));
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, InstallHandlersRaisesCoreLimitWhenBelowHardLimit) {
#ifdef NEFORCE_PLATFORM_POSIX
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        struct ::rlimit original{};
        if (::getrlimit(RLIMIT_CORE, &original) == 0 && original.rlim_max != 0) {
            crash_dump::options options;
            options.directory = path::temp_directory_path() / path("neforce_crash_dump_core_limit");
            options.install_terminate_handler = false;
            options.install_signal_handlers = true;
            options.install_exception_filter = false;
            options.kernel_core_fallback = true;
            const ::rlim_t hard = original.rlim_max;
            const ::rlim_t finite_hard = hard == RLIM_INFINITY ? static_cast<::rlim_t>(4096) : hard;
            struct ::rlimit modes[3]{};
            int mode_count = 0;
            if (hard == RLIM_INFINITY) {
                modes[mode_count++] = {RLIM_INFINITY, RLIM_INFINITY};
            }
            modes[mode_count++] = {0, finite_hard};
            modes[mode_count++] = {finite_hard, finite_hard};
            for (int index = 0; index < mode_count; ++index) {
                if (::setrlimit(RLIMIT_CORE, &modes[index]) != 0) {
                    continue;
                }
                static_cast<void>(crash_dump::install_handlers(options));
                crash_dump::uninstall_handlers();
            }
        }
        flush_coverage();
        ::_exit(0);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpParsesHexMappingsAndHonorsExactSegmentByteLimit) {
#if defined(NEFORCE_SUPPORT_NATIVE_DUMP_LINUX)
    void* mapped = MAP_FAILED;
    uint64_t mapped_start = 0;
    const uintptr_t candidates[] = {0x0a0f09000000ULL, 0x0a9f0f000000ULL, 0x09af0f000000ULL};
    for (const uintptr_t candidate: candidates) {
        void* attempt = ::mmap(reinterpret_cast<void*>(candidate), 4096, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (attempt != MAP_FAILED) {
            mapped = attempt;
            mapped_start = static_cast<uint64_t>(candidate);
            break;
        }
    }
    ASSERT_NE(mapped, MAP_FAILED);

    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "hex-mapping";
    options.include_memory = true;
    options.max_segments = 4096;
    options.max_segment_bytes = 0;
    options.max_file_bytes = 0;
    const auto all = crash_dump::write(options);
    ASSERT_TRUE(all.written);
    const bool all_overlap = dump_loads_overlap(all.file, mapped_start, mapped_start + 4096U);

    crash_dump::options exact = options;
    exact.file_prefix = "hex-mapping-exact";
    exact.max_segment_bytes = 4096;
    const auto exact_result = crash_dump::write(exact);
    ASSERT_TRUE(exact_result.written);
    const bool exact_overlap = dump_loads_overlap(exact_result.file, mapped_start, mapped_start + 4096U);
    static_cast<void>(::munmap(mapped, 4096));

    EXPECT_TRUE(all_overlap);
    EXPECT_TRUE(exact_overlap);
#else
    GTEST_SKIP() << "skip in platform without Linux native dump writer";
#endif
}

TEST_F(CrashDumpTest, ReentrantFatalSignalDuringWriteExitsImmediately) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = directory_;
                options.file_prefix = "reentrant-fatal";
                options.include_memory = false;
                options.callback = segfault_during_write;
                crash_dump::install_handlers(options);
                crash_dump::write(options);
            },
            ::testing::ExitedWithCode(128 + SIGSEGV), "");
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpCoversEveryTruncationPoint) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "complete";
    options.include_memory = false;
    const auto complete = crash_dump::write(options);
    ASSERT_TRUE(complete.written);
    ASSERT_GT(complete.bytes, 1U);

    const auto previous_handler = ::signal(SIGXFSZ, SIG_IGN);
    struct ::rlimit original{};
    ASSERT_EQ(::getrlimit(RLIMIT_FSIZE, &original), 0);
    bool all_failed = true;
    for (uint64_t limit_value = 1; limit_value < complete.bytes; ++limit_value) {
        struct ::rlimit limited{};
        limited.rlim_cur = static_cast<::rlim_t>(limit_value);
        limited.rlim_max = original.rlim_max;
        if (::setrlimit(RLIMIT_FSIZE, &limited) != 0) {
            all_failed = false;
            break;
        }
        options.file_prefix = "truncation";
        options.file_prefix.append(to_string(limit_value));
        const auto result = crash_dump::write(options);
        all_failed = all_failed && !result.written;
    }
    EXPECT_EQ(::setrlimit(RLIMIT_FSIZE, &original), 0);
    static_cast<void>(::signal(SIGXFSZ, previous_handler));
    EXPECT_TRUE(all_failed);
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpHandlesTrimmedProcessNames) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    char previous_name[16]{};
    ASSERT_EQ(::prctl(PR_GET_NAME, previous_name), 0);
    const char* names[] = {"x", "\r"};
    bool all_written = true;
    int index = 0;
    for (const char* name: names) {
        ASSERT_EQ(::prctl(PR_SET_NAME, name), 0);
        crash_dump::options options;
        options.directory = directory_;
        options.file_prefix = "process-name-";
        options.file_prefix.append(to_string(index++));
        options.include_memory = false;
        const auto result = crash_dump::write(options);
        all_written = all_written && result.written;
    }
    EXPECT_EQ(::prctl(PR_SET_NAME, previous_name), 0);
    EXPECT_TRUE(all_written);
#else
    GTEST_SKIP() << "skip in platform without Linux native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpHandlesDirectoryTrailingSeparator) {
#ifdef NEFORCE_PLATFORM_POSIX
    string directory_text = directory_.str();
    directory_text.append("/");
    crash_dump::options options;
    options.directory = path(directory_text);
    options.file_prefix = "trailing";
    options.include_memory = false;
    const auto result = crash_dump::write(options);
    ASSERT_EQ(result.written, native_writer_available());
    if (result.written) {
        EXPECT_TRUE(result.file.exists());
    }
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpHandlesFaultingMemorySegment) {
#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    const path backing = directory_ / path("faulting-segment");
    const string payload(4096, 'z');
    ASSERT_TRUE(filesystem::create_and_write(backing, payload, false));
    const int fd = ::open(backing.str().data(), O_RDWR);
    ASSERT_GE(fd, 0);
    void* mapped = ::mmap(nullptr, 8192, PROT_READ, MAP_SHARED, fd, 0);
    ASSERT_NE(mapped, MAP_FAILED);

    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "faulting";
    options.include_memory = true;
    options.max_segments = 4096;
    options.max_segment_bytes = 0;
    options.max_file_bytes = 0;
    const auto result = crash_dump::write(options);
    const auto mapped_start = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(mapped));
    const bool overlap = dump_loads_overlap(result.file, mapped_start, mapped_start + 8192U);
    static_cast<void>(::munmap(mapped, 8192));
    static_cast<void>(::close(fd));
    ASSERT_TRUE(result.written);
    EXPECT_TRUE(result.truncated);
    EXPECT_TRUE(overlap);
#else
    GTEST_SKIP() << "skip in platform without Linux native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpStopsAtSegmentCapacity) {
#if defined(NEFORCE_SUPPORT_NATIVE_DUMP_LINUX)
    constexpr size_t mapping_count = 4200;
    constexpr uintptr_t base = 0x200000000000ULL;
    size_t mapped_count = 0;
    for (size_t index = 0; index < mapping_count; ++index) {
        const uintptr_t address = base + index * 0x200000ULL;
        void* mapped = ::mmap(reinterpret_cast<void*>(address), 4096, PROT_READ,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (mapped == MAP_FAILED) {
            break;
        }
        ++mapped_count;
    }
    if (mapped_count != mapping_count) {
        for (size_t index = 0; index < mapped_count; ++index) {
            static_cast<void>(::munmap(reinterpret_cast<void*>(base + index * 0x200000ULL), 4096));
        }
        FAIL() << "unable to reserve enough mappings";
    }
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "segment-capacity";
    options.include_memory = false;
    const auto result = crash_dump::write(options);
    for (size_t index = 0; index < mapping_count; ++index) {
        static_cast<void>(::munmap(reinterpret_cast<void*>(base + index * 0x200000ULL), 4096));
    }
    ASSERT_TRUE(result.written);
    EXPECT_TRUE(result.truncated);
#else
    GTEST_SKIP() << "skip in platform without Linux native dump writer";
#endif
}

TEST_F(CrashDumpTest, ManualDumpTruncatesLongMapsPathList) {
#if defined(NEFORCE_SUPPORT_NATIVE_DUMP_LINUX)
    const path long_file = directory_ / path(string(200, 'm'));
    const string payload(4096, 'p');
    ASSERT_TRUE(filesystem::create_and_write(long_file, payload, false));
    const int fd = ::open(long_file.str().data(), O_RDONLY);
    ASSERT_GE(fd, 0);
    constexpr size_t mapping_count = 1800;
    constexpr uintptr_t base = 0x300000000000ULL;
    size_t mapped_count = 0;
    for (size_t index = 0; index < mapping_count; ++index) {
        const uintptr_t address = base + index * 0x200000ULL;
        void* mapped =
                ::mmap(reinterpret_cast<void*>(address), 4096, PROT_READ, MAP_PRIVATE | MAP_FIXED_NOREPLACE, fd, 0);
        if (mapped == MAP_FAILED) {
            break;
        }
        ++mapped_count;
    }
    static_cast<void>(::close(fd));
    if (mapped_count != mapping_count) {
        for (size_t index = 0; index < mapped_count; ++index) {
            static_cast<void>(::munmap(reinterpret_cast<void*>(base + index * 0x200000ULL), 4096));
        }
        FAIL() << "unable to reserve enough mappings";
    }

    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "long-maps";
    options.include_memory = false;
    const auto result = crash_dump::write(options);
    for (size_t index = 0; index < mapping_count; ++index) {
        static_cast<void>(::munmap(reinterpret_cast<void*>(base + index * 0x200000ULL), 4096));
    }
    ASSERT_TRUE(result.written);
    EXPECT_TRUE(result.truncated);
#else
    GTEST_SKIP() << "skip in platform without Linux native dump writer";
#endif
}

TEST_F(CrashDumpTest, ReentrantTerminateDuringWriteExitsImmediately) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = directory_;
                options.file_prefix = "reentrant-terminate";
                options.include_memory = false;
                options.callback = terminate_during_write;
                crash_dump::install_handlers(options);
                crash_dump::write(options);
            },
            ::testing::ExitedWithCode(128 + SIGABRT), "");
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}

TEST_F(CrashDumpTest, TerminateWithoutActiveExceptionWritesCore) {
#ifdef NEFORCE_PLATFORM_POSIX
    static_cast<void>(filesystem::remove(g_death_marker));
    g_death_directory = directory_;
    g_death_marker = directory_ / path("terminate-no-active.txt");
    EXPECT_EXIT(
            {
                crash_dump::options options;
                options.directory = g_death_directory;
                options.file_prefix = "terminate";
                options.include_memory = false;
                options.callback = record_crash_deferred;
                crash_dump::install_handlers(options);
                std::terminate();
            },
            ::testing::ExitedWithCode(128 + SIGABRT), "");
    ASSERT_TRUE(g_death_marker.exists());
    const string recorded = read_all(g_death_marker);
    EXPECT_TRUE(recorded.contains("terminate"));
    EXPECT_FALSE(recorded.contains("terminate: "));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(CrashDumpTest, ManualDumpFailsWhenTruncateExceedsFileLimit) {
#if defined(NEFORCE_PLATFORM_POSIX) && defined(NEFORCE_SUPPORT_NATIVE_DUMP)
    crash_dump::options options;
    options.directory = directory_;
    options.file_prefix = "truncate-limit";
    options.include_memory = false;
    const auto full = crash_dump::write(options);
    ASSERT_TRUE(full.written);
    ASSERT_GT(full.bytes, 1U);

    const auto previous_handler = ::signal(SIGXFSZ, SIG_IGN);
    struct ::rlimit original{};
    ASSERT_EQ(::getrlimit(RLIMIT_FSIZE, &original), 0);
    struct ::rlimit limited{};
    limited.rlim_cur = static_cast<::rlim_t>(full.bytes - 1U);
    limited.rlim_max = original.rlim_max;
    ASSERT_EQ(::setrlimit(RLIMIT_FSIZE, &limited), 0);
    crash_dump::options second = options;
    second.file_prefix = "truncate-limit-second";
    const auto failed = crash_dump::write(second);
    EXPECT_EQ(::setrlimit(RLIMIT_FSIZE, &original), 0);
    static_cast<void>(::signal(SIGXFSZ, previous_handler));
    EXPECT_FALSE(failed.written);
    EXPECT_NE(failed.error, 0);
    EXPECT_TRUE(failed.file.empty());
#else
    GTEST_SKIP() << "skip in platform without POSIX native dump writer";
#endif
}
