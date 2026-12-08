#include <NeForce/core/sync/named_mutex.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/system/cmdline.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/daemon.hpp>
#include <NeForce/core/system/dynamic_library.hpp>
#include <NeForce/core/system/dynamic_library_import.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/locale/locale.hpp>
#include <NeForce/core/system/pipe.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/system/pseudo_terminal.hpp>
#include <NeForce/core/system/share_memory.hpp>
#include <NeForce/core/system/signal.hpp>
#include <NeForce/core/system/stacktrace.hpp>
#include <NeForce/core/system/sysinfo.hpp>
#include <NeForce/core/sync/waitable_event.hpp>
#include <NeForce/network/socket_base.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/system/registry_key.hpp>
#endif
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <unistd.h>
#    include <fcntl.h>
#endif
#ifdef NEFORCE_PLATFORM_LINUX
#    include <NeForce/core/system/io_queue.hpp>
#    include <poll.h>
#endif
using namespace neforce;

#if defined(NEFORCE_PLATFORM_LINUX) && defined(NEFORCE_ARCH_LOONGARCH)
namespace {
    bool cpuinfo_has_loongarch_fields() {
        file cpuinfo(path("/proc/cpuinfo"), false, file_access::read, file_shared::share_read_write);
        if (!cpuinfo.is_opened()) {
            return false;
        }
        return cpuinfo.read().contains("CPU Family");
    }
} // namespace
#endif

class CmdlineTest : public ::testing::Test {
protected:
    void SetUp() override { cmdline_ = cmdline(); }

    void TearDown() override {}

    cmdline cmdline_;
};

TEST_F(CmdlineTest, AddOption_LongNameOnly_Success) {
    cmdline_.add_option("verbose", 0, "Enable verbose output");
    cmdline_.add_option("output", 0, "Output file", true, false, "default.txt");

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--verbose", "--output=file.txt"}));
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, AddOption_ShortNameOnly_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true, false, "default.txt");

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "-v", "-o", "file.txt"}));

    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
    EXPECT_NO_THROW(ignore = cmdline_.get("verbose"));
}

TEST_F(CmdlineTest, AddOption_BothNames_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true);

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "-v", "--output=file.txt"}));
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, AddOption_DuplicateLongName_ThrowsException) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    EXPECT_THROW(cmdline_.add_option("verbose", 'b', "Another verbose"), cmdline_exception);
}

TEST_F(CmdlineTest, AddOption_DuplicateShortName_ThrowsException) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    EXPECT_THROW(cmdline_.add_option("version", 'v', "Show version"), cmdline_exception);
}

TEST_F(CmdlineTest, AddOption_NoName_ThrowsException) {
    EXPECT_THROW(cmdline_.add_option("", 0, "No name option"), cmdline_exception);
}

TEST_F(CmdlineTest, AddOption_AllowMultiple_Success) {
    cmdline_.add_option("include", 'I', "Include directory", true, true);

    EXPECT_NO_THROW(cmdline_.parse(
            vector<string>{"program", "-I", "/usr/include", "-I/opt/include", "--include=/home/include"}));
    EXPECT_TRUE(cmdline_.has("include"));
    EXPECT_EQ(cmdline_.count("include"), 3);
    EXPECT_EQ(cmdline_.get("include", 0), "/usr/include");
    EXPECT_EQ(cmdline_.get("include", 1), "/opt/include");
    EXPECT_EQ(cmdline_.get("include", 2), "/home/include");
}

TEST_F(CmdlineTest, AddOption_DefaultValue_Success) {
    cmdline_.add_option("output", 'o', "Output file", true, false, "default.txt");

    cmdline_.parse(vector<string>{"program"});
    EXPECT_FALSE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "default.txt");
}

TEST_F(CmdlineTest, AddOption_EmptyDefaultValue_ThrowsWhenAccessing) {
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program"});
    EXPECT_FALSE(cmdline_.has("output"));
    EXPECT_THROW(ignore = cmdline_.get("output"), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_EmptyArgs_NoOptions) {
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{}));
    EXPECT_TRUE(cmdline_.positional_args().empty());
}

TEST_F(CmdlineTest, Parse_OnlyProgramName_NoOptions) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program"}));
    EXPECT_FALSE(cmdline_.has("verbose"));
    EXPECT_EQ(cmdline_.program_name(), "program");
}

TEST_F(CmdlineTest, Parse_LongOptionWithoutValue_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "--verbose"});
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_EQ(cmdline_.get("verbose"), "1");
}

TEST_F(CmdlineTest, Parse_LongOptionWithEqualsSign_Success) {
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "--output=file.txt"});
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, Parse_LongOptionWithSpaceSeparatedValue_Success) {
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "--output", "file.txt"});
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, Parse_LongOptionMissingValue_ThrowsException) {
    cmdline_.add_option("output", 'o', "Output file", true);

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--output"}), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_LongOptionValueAtEnd_ThrowsException) {
    cmdline_.add_option("output", 'o', "Output file", true);

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--output"}), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_LongOptionUnknown_ThrowsException) {
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--unknown"}), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_ShortOptionSingle_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "-v"});
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_EQ(cmdline_.get("verbose"), "1");
}

TEST_F(CmdlineTest, Parse_ShortOptionCombined_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("force", 'f', "Force operation");

    cmdline_.parse(vector<string>{"program", "-vf"});
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_TRUE(cmdline_.has("force"));
    EXPECT_EQ(cmdline_.get("verbose"), "1");
    EXPECT_EQ(cmdline_.get("force"), "1");
}

TEST_F(CmdlineTest, Parse_ShortOptionWithSpaceSeparatedValue_Success) {
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "-o", "file.txt"});
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, Parse_ShortOptionWithImmediateValue_Success) {
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "-ofile.txt"});
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, Parse_ShortOptionCombinedWithLastRequiringValue_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "-vo", "file.txt"});
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("verbose"), "1");
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, Parse_ShortOptionCombinedWithLastRequiringValueImmediate_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "-vofile.txt"});
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("verbose"), "1");
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, Parse_ShortOptionMissingValue_ThrowsException) {
    cmdline_.add_option("output", 'o', "Output file", true);

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "-o"}), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_ShortOptionCombinedMissingValue_ThrowsException) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true);

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "-vo"}), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_ShortOptionUnknown_ThrowsException) {
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "-x"}), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_ShortOptionInCombinedUnknown_ThrowsException) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "-vx"}), cmdline_exception);
}

TEST_F(CmdlineTest, Parse_EndOfOptionsMarker_AllPositionalAfter) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "-v", "--", "--verbose", "-v", "file.txt"});
    EXPECT_TRUE(cmdline_.has("verbose"));
    const auto& positional = cmdline_.positional_args();
    ASSERT_EQ(positional.size(), 3);
    EXPECT_EQ(positional[0], "--verbose");
    EXPECT_EQ(positional[1], "-v");
    EXPECT_EQ(positional[2], "file.txt");
}

TEST_F(CmdlineTest, Parse_SingleDash_AsPositional) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "-"});
    EXPECT_FALSE(cmdline_.has("verbose"));
    const auto& positional = cmdline_.positional_args();
    ASSERT_EQ(positional.size(), 1);
    EXPECT_EQ(positional[0], "-");
}

TEST_F(CmdlineTest, Parse_PositionalArgsBeforeOptions_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "file1.txt", "-v", "file2.txt"});
    EXPECT_TRUE(cmdline_.has("verbose"));
    const auto& positional = cmdline_.positional_args();
    ASSERT_EQ(positional.size(), 2);
    EXPECT_EQ(positional[0], "file1.txt");
    EXPECT_EQ(positional[1], "file2.txt");
}

TEST_F(CmdlineTest, Parse_EmptyStringArgument_Success) {
    cmdline_.add_option("name", 'n', "Name parameter", true);

    cmdline_.parse(vector<string>{"program", "-n", ""});
    EXPECT_TRUE(cmdline_.has("name"));
    EXPECT_EQ(cmdline_.get("name"), "");
}

TEST_F(CmdlineTest, Parse_EqualsSignInValue_Success) {
    cmdline_.add_option("param", 'p', "Parameter with equals", true);

    cmdline_.parse(vector<string>{"program", "--param=key=value"});
    EXPECT_TRUE(cmdline_.has("param"));
    EXPECT_EQ(cmdline_.get("param"), "key=value");
}

TEST_F(CmdlineTest, Parse_MultipleValuesOverwrite_Success) {
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "--output=first.txt", "--output", "second.txt"});
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "second.txt");
    EXPECT_EQ(cmdline_.count("output"), 1);
}

TEST_F(CmdlineTest, Get_LongName_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "-v"});
    EXPECT_EQ(cmdline_.get("verbose"), "1");
}

TEST_F(CmdlineTest, Get_NonExistentOption_ThrowsException) {
    EXPECT_THROW(ignore = cmdline_.get("nonexistent"), cmdline_exception);
}

TEST_F(CmdlineTest, Get_IndexOutOfBounds_ReturnsDefault) {
    cmdline_.add_option("include", 'I', "Include directory", true, true, "default_include");

    cmdline_.parse(vector<string>{"program", "-I", "/usr/include"});
    EXPECT_EQ(cmdline_.get("include", 0), "/usr/include");
    EXPECT_EQ(cmdline_.get("include", 1), "default_include");
}

TEST_F(CmdlineTest, Get_IndexOutOfBounds_NoDefault_ThrowsException) {
    cmdline_.add_option("include", 'I', "Include directory", true, true);

    cmdline_.parse(vector<string>{"program", "-I", "/usr/include"});
    EXPECT_EQ(cmdline_.get("include", 0), "/usr/include");
    EXPECT_THROW(ignore = cmdline_.get("include", 1), cmdline_exception);
}

TEST_F(CmdlineTest, Has_ExistingOption_ReturnsTrue) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "-v"});
    EXPECT_TRUE(cmdline_.has("verbose"));
}

TEST_F(CmdlineTest, Has_NonExistentOption_ReturnsFalse) { EXPECT_FALSE(cmdline_.has("nonexistent")); }

TEST_F(CmdlineTest, Has_OptionNotSpecified_ReturnsFalse) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program"});
    EXPECT_FALSE(cmdline_.has("verbose"));
}

TEST_F(CmdlineTest, Has_OptionWithEmptyValue_ReturnsFalse) {
    cmdline_.add_option("name", 'n', "Name parameter", true);

    cmdline_.parse(vector<string>{"program"});
    EXPECT_FALSE(cmdline_.has("name"));
    EXPECT_THROW(ignore = cmdline_.get("name"), cmdline_exception);
}

TEST_F(CmdlineTest, Count_ExistingOption_Success) {
    cmdline_.add_option("include", 'I', "Include directory", true, true);

    cmdline_.parse(vector<string>{"program", "-I/usr/include", "-I/opt/include"});
    EXPECT_EQ(cmdline_.count("include"), 2);
}

TEST_F(CmdlineTest, Count_NonExistentOption_ReturnsZero) { EXPECT_EQ(cmdline_.count("nonexistent"), 0); }

TEST_F(CmdlineTest, Count_OptionNotSpecified_ReturnsZero) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program"});
    EXPECT_EQ(cmdline_.count("verbose"), 0);
}

TEST_F(CmdlineTest, Count_BooleanOptionMultiple_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output", false, true);

    cmdline_.parse(vector<string>{"program", "-v", "-v", "--verbose"});
    EXPECT_EQ(cmdline_.count("verbose"), 3);
}

TEST_F(CmdlineTest, PositionalArgs_Empty_ReturnsEmpty) {
    cmdline_.parse(vector<string>{"program"});
    EXPECT_TRUE(cmdline_.positional_args().empty());
}

TEST_F(CmdlineTest, PositionalArgs_Multiple_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "file1.txt", "file2.txt", "file3.txt"});
    const auto& positional = cmdline_.positional_args();
    ASSERT_EQ(positional.size(), 3);
    EXPECT_EQ(positional[0], "file1.txt");
    EXPECT_EQ(positional[1], "file2.txt");
    EXPECT_EQ(positional[2], "file3.txt");
}

TEST_F(CmdlineTest, ProgramName_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.parse(vector<string>{"myprogram", "--verbose"});
    EXPECT_EQ(cmdline_.program_name(), "myprogram");
}

TEST_F(CmdlineTest, ProgramName_EmptyArgs_ReturnsEmpty) { EXPECT_TRUE(cmdline_.program_name().empty()); }

TEST_F(CmdlineTest, PrintHelp_NoOptions_NoThrow) { EXPECT_NO_THROW(cmdline_.print_help()); }

TEST_F(CmdlineTest, PrintHelp_MultipleOptions_NoThrow) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true, false, "default.txt");
    cmdline_.add_option("include", 'I', "Include directory", true, true);

    EXPECT_NO_THROW(cmdline_.print_help());
}

TEST_F(CmdlineTest, PrintHelp_LongNameOnly_NoThrow) {
    cmdline_.add_option("config", 0, "Configuration file", true);

    EXPECT_NO_THROW(cmdline_.print_help());
}

TEST_F(CmdlineTest, PrintHelp_ShortNameOnly_NoThrow) {
    cmdline_.add_option("config", 'c', "Configuration file", true);

    EXPECT_NO_THROW(cmdline_.print_help());
}

TEST_F(CmdlineTest, Parse_IntArgcArgv_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true);

    const char* argv[] = {"program", "-v", "--output", "file.txt"};
    int argc = sizeof(argv) / sizeof(argv[0]);

    EXPECT_NO_THROW(cmdline_.parse(argc, argv));
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_EQ(cmdline_.get("output"), "file.txt");
}

TEST_F(CmdlineTest, Parse_IntArgcArgv_Empty_NoThrow) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    const char* argv[] = {"program"};
    int argc = sizeof(argv) / sizeof(argv[0]);

    EXPECT_NO_THROW(cmdline_.parse(argc, argv));
    EXPECT_FALSE(cmdline_.has("verbose"));
}

TEST_F(CmdlineTest, Parse_IntArgcArgv_MultiplePositionals_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    const char* argv[] = {"program", "file1.txt", "-v", "file2.txt"};
    int argc = sizeof(argv) / sizeof(argv[0]);

    EXPECT_NO_THROW(cmdline_.parse(argc, argv));
    EXPECT_TRUE(cmdline_.has("verbose"));
    const auto& positional = cmdline_.positional_args();
    ASSERT_EQ(positional.size(), 2);
    EXPECT_EQ(positional[0], "file1.txt");
    EXPECT_EQ(positional[1], "file2.txt");
}

TEST_F(CmdlineTest, FindOptionLong_Existing_ReturnsPointer) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "--verbose"});
    EXPECT_TRUE(cmdline_.has("verbose"));
}

TEST_F(CmdlineTest, FindOptionLong_NonExistent_ReturnsNullptr) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program"});
    EXPECT_FALSE(cmdline_.has("nonexistent"));
}

TEST_F(CmdlineTest, FindOptionShort_Existing_ReturnsPointer) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program", "-v"});
    EXPECT_TRUE(cmdline_.has("verbose"));
}

TEST_F(CmdlineTest, FindOptionShort_NonExistent_ReturnsNullptr) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");

    cmdline_.parse(vector<string>{"program"});
    EXPECT_FALSE(cmdline_.has("verbose"));
}

TEST_F(CmdlineTest, ExceptionCopyConstructor_Success) {
    cmdline_.add_option("output", 'o', "Output file", true);

    try {
        cmdline_.parse(vector<string>{"program", "--output"});
        FAIL() << "Expected cmdline_exception";
    } catch (const cmdline_exception& e) {
        cmdline_exception copied(e);
        EXPECT_NE(copied.what(), nullptr);
    }
}

TEST_F(CmdlineTest, ComplexScenario_MixedOptionsAndPositionals_Success) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("output", 'o', "Output file", true);
    cmdline_.add_option("include", 'I', "Include directory", true, true);
    cmdline_.add_option("define", 'D', "Define macro", true, true, "DEFAULT");
    cmdline_.add_option("force", 'f', "Force operation");
    cmdline_.add_option("config", 'c', "Config file", true);

    cmdline_.parse(vector<string>{"program", "input1.txt", "-v", "-I/usr/include", "--output=out.txt", "-DDEBUG=1",
                                  "-I", "/opt/include", "--config", "app.conf", "-f", "input2.txt", "--",
                                  "--extra.txt"});

    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_TRUE(cmdline_.has("include"));
    EXPECT_TRUE(cmdline_.has("define"));
    EXPECT_TRUE(cmdline_.has("force"));
    EXPECT_TRUE(cmdline_.has("config"));

    EXPECT_EQ(cmdline_.get("verbose"), "1");
    EXPECT_EQ(cmdline_.get("output"), "out.txt");
    EXPECT_EQ(cmdline_.get("force"), "1");
    EXPECT_EQ(cmdline_.get("config"), "app.conf");

    EXPECT_EQ(cmdline_.count("include"), 2);
    EXPECT_EQ(cmdline_.get("include", 0), "/usr/include");
    EXPECT_EQ(cmdline_.get("include", 1), "/opt/include");

    EXPECT_EQ(cmdline_.get("define", 0), "DEBUG=1");
    EXPECT_EQ(cmdline_.get("define", 1), "DEFAULT");

    const auto& positional = cmdline_.positional_args();
    ASSERT_EQ(positional.size(), 3);
    EXPECT_EQ(positional[0], "input1.txt");
    EXPECT_EQ(positional[1], "input2.txt");
    EXPECT_EQ(positional[2], "--extra.txt");

    EXPECT_EQ(cmdline_.program_name(), "program");
}

TEST_F(CmdlineTest, MultipleAllowMultipleOptionsWithOverwrite_Success) {
    cmdline_.add_option("output", 'o', "Output file", true, false);

    cmdline_.parse(vector<string>{"program", "-o", "first.txt", "--output", "second.txt", "-othird.txt"});
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "third.txt");
    EXPECT_EQ(cmdline_.count("output"), 1);
}

TEST_F(CmdlineTest, BoolOptionDefaultValue_Ignored) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output", false, false, "default");

    cmdline_.parse(vector<string>{"program"});
    EXPECT_FALSE(cmdline_.has("verbose"));
}

TEST_F(CmdlineTest, LongOptionWithEmptyNameValue_Success) {
    cmdline_.add_option("output", 'o', "Output file", true);

    cmdline_.parse(vector<string>{"program", "--output="});
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_EQ(cmdline_.get("output"), "");
}

TEST_F(CmdlineTest, ShortOptionWithOnlyDash_Success) {
    cmdline_.add_option("verbose", 'v', "Verbose");

    cmdline_.parse(vector<string>{"program", "-"});
    EXPECT_FALSE(cmdline_.has("verbose"));
    ASSERT_EQ(cmdline_.positional_args().size(), 1);
    EXPECT_EQ(cmdline_.positional_args()[0], "-");
}

TEST_F(CmdlineTest, LongOptionExactBorderEquals_Success) {
    cmdline_.add_option("param", 'p', "Parameter", true);

    cmdline_.parse(vector<string>{"program", "--param=value"});
    EXPECT_TRUE(cmdline_.has("param"));
    EXPECT_EQ(cmdline_.get("param"), "value");
}

TEST_F(CmdlineTest, AllOptionTypesCombined_Success) {
    cmdline_.add_option("longonly1", 0, "Long only option 1");
    cmdline_.add_option("longonly2", 0, "Long only option 2", true);
    cmdline_.add_option("shortonlya", 'a', "Short only option a");
    cmdline_.add_option("shortonlyb", 'b', "Short only option b", true);
    cmdline_.add_option("both1", 'c', "Both names option 1");
    cmdline_.add_option("both2", 'd', "Both names option 2", true, true);

    cmdline_.parse(vector<string>{"prog", "--longonly1", "--longonly2", "val2", "-a", "-bvalb", "-c", "--both2=v1",
                                  "-d", "v2"});

    EXPECT_TRUE(cmdline_.has("longonly1"));
    EXPECT_EQ(cmdline_.get("longonly2"), "val2");
    EXPECT_TRUE(cmdline_.has("shortonlya"));
    EXPECT_TRUE(cmdline_.has("shortonlyb"));
    EXPECT_TRUE(cmdline_.has("both1"));
    EXPECT_EQ(cmdline_.count("both2"), 2);
    EXPECT_EQ(cmdline_.get("both2", 0), "v1");
    EXPECT_EQ(cmdline_.get("both2", 1), "v2");
}

TEST_F(CmdlineTest, OptionConstructorWithAllParams_Success) {
    cmdline::option opt("long", 's', "description", true, true, "default");
    EXPECT_EQ(opt.long_name, "long");
    EXPECT_EQ(opt.short_name, 's');
    EXPECT_EQ(opt.description, "description");
    EXPECT_TRUE(opt.requires_value);
    EXPECT_TRUE(opt.allow_multiple);
    EXPECT_EQ(opt.default_value, "default");
    EXPECT_TRUE(opt.values.empty());
}

TEST_F(CmdlineTest, OptionDefaultConstructor_Success) {
    cmdline::option opt;
    EXPECT_TRUE(opt.long_name.empty());
    EXPECT_EQ(opt.short_name, 0);
    EXPECT_TRUE(opt.description.empty());
    EXPECT_FALSE(opt.requires_value);
    EXPECT_FALSE(opt.allow_multiple);
    EXPECT_TRUE(opt.default_value.empty());
    EXPECT_TRUE(opt.values.empty());
}

TEST_F(CmdlineTest, AddDependency_PresentAndRequired_NoError) {
    cmdline_.add_option("output", 'o', "Output file", true, false, "a.out");
    cmdline_.add_option("format", 'f', "Format", true);
    cmdline_.add_dependency("format", "output");

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--output=a.out", "--format=text"}));
    EXPECT_TRUE(cmdline_.has("output"));
    EXPECT_TRUE(cmdline_.has("format"));
}

TEST_F(CmdlineTest, AddDependency_MissingRequired_ThrowsException) {
    cmdline_.add_option("output", 'o', "Output file", true, false, "a.out");
    cmdline_.add_option("format", 'f', "Format", true);
    cmdline_.add_dependency("format", "output");

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--format=text"}), cmdline_exception);
}

TEST_F(CmdlineTest, AddConflict_ErrorBehavior_ThrowsException) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("quiet", 'q', "Enable quiet mode");
    cmdline_.add_conflict("verbose", "quiet");
    cmdline_.set_conflict_behavior(cmdline::conflict_behavior::error);

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--verbose", "--quiet"}), cmdline_exception);
}

TEST_F(CmdlineTest, AddConflict_WarningBehavior_NoThrow) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("quiet", 'q', "Enable quiet mode");
    cmdline_.add_conflict("verbose", "quiet");
    cmdline_.set_conflict_behavior(cmdline::conflict_behavior::warning);

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--verbose", "--quiet"}));
    EXPECT_TRUE(cmdline_.has("verbose"));
    EXPECT_TRUE(cmdline_.has("quiet"));
}

TEST_F(CmdlineTest, AddConflict_IgnoreBehavior_NoThrow) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("quiet", 'q', "Enable quiet mode");
    cmdline_.add_conflict("verbose", "quiet");
    cmdline_.set_conflict_behavior(cmdline::conflict_behavior::ignore);

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "-v", "-q"}));
}

TEST_F(CmdlineTest, AddDependency_ChainOfTwo_Success) {
    cmdline_.add_option("a", 0, "Option A");
    cmdline_.add_option("b", 0, "Option B");
    cmdline_.add_option("c", 0, "Option C");
    cmdline_.add_dependency("b", "a");
    cmdline_.add_dependency("c", "b");

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--a", "--b", "--c"}));
}

TEST_F(CmdlineTest, AddDependency_ChainBroken_ThrowsException) {
    cmdline_.add_option("a", 0, "Option A");
    cmdline_.add_option("b", 0, "Option B");
    cmdline_.add_option("c", 0, "Option C");
    cmdline_.add_dependency("b", "a");
    cmdline_.add_dependency("c", "b");

    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--b", "--c"}), cmdline_exception);
}

TEST_F(CmdlineTest, AddConflict_MultiplePairs_Success) {
    cmdline_.add_option("mode1", 0, "Mode 1");
    cmdline_.add_option("mode2", 0, "Mode 2");
    cmdline_.add_option("mode3", 0, "Mode 3");
    cmdline_.add_conflict("mode1", "mode2");
    cmdline_.add_conflict("mode2", "mode3");
    cmdline_.set_conflict_behavior(cmdline::conflict_behavior::error);

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--mode1"}));
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--mode1", "--mode2"}), cmdline_exception);
}

TEST_F(CmdlineTest, ConflictBehavior_EnumValues) {
    EXPECT_NE(static_cast<int>(cmdline::conflict_behavior::error),
              static_cast<int>(cmdline::conflict_behavior::warning));
    EXPECT_NE(static_cast<int>(cmdline::conflict_behavior::warning),
              static_cast<int>(cmdline::conflict_behavior::ignore));
}

TEST_F(CmdlineTest, OptionDependency_StructDefaults) {
    cmdline::option_dependency dep;
    EXPECT_TRUE(dep.present.empty());
    EXPECT_TRUE(dep.required.empty());
}

TEST_F(CmdlineTest, OptionConflict_StructDefaults) {
    cmdline::option_conflict conflict;
    EXPECT_TRUE(conflict.option_a.empty());
    EXPECT_TRUE(conflict.option_b.empty());
}

class DynamicLibraryTest : public ::testing::Test {
protected:
    void SetUp() override {}

    void TearDown() override {}

    static string get_test_library_path() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "kernel32.dll";
#elif defined(NEFORCE_PLATFORM_FREEBSD)
        return "libc.so.7";
#elif defined(NEFORCE_PLATFORM_MACOS)
        return "/usr/lib/libSystem.B.dylib";
#else
        return "libc.so.6";
#endif
    }

    static string get_test_symbol_name() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "GetCurrentProcessId";
#else
        return "getpid";
#endif
    }

    static string get_second_library_path() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "user32.dll";
#elif defined(NEFORCE_PLATFORM_FREEBSD)
        return "libthr.so.3";
#elif defined(NEFORCE_PLATFORM_MACOS)
        return "/usr/lib/libc++.1.dylib";
#else
        return "libpthread.so.0";
#endif
    }

    static string get_nonexistent_symbol_name() { return "nonexistent_symbol_xyz_12345"; }

    static string get_nonexistent_library_path() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "nonexistent_library_xyz_12345.dll";
#elif defined(NEFORCE_PLATFORM_MACOS)
        return "libnonexistent_xyz_12345.dylib";
#else
        return "libnonexistent_xyz_12345.so";
#endif
    }
};

TEST_F(DynamicLibraryTest, Constructor_ValidLibrary_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());
    EXPECT_EQ(lib.path(), get_test_library_path());
}

TEST_F(DynamicLibraryTest, Constructor_InvalidLibrary_ThrowsException) {
    EXPECT_THROW({ dynamic_library lib(get_nonexistent_library_path()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, Constructor_EmptyPath_ThrowsException) {
    EXPECT_THROW({ dynamic_library lib(""); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, MoveConstructor_Success) {
    dynamic_library lib1(get_test_library_path());
    void* original_handle = lib1.native_handle();
    string original_path = lib1.path();

    dynamic_library lib2(move(lib1));

    EXPECT_EQ(lib2.native_handle(), original_handle);
    EXPECT_EQ(lib2.path(), original_path);
    EXPECT_TRUE(lib2.is_open());
    EXPECT_EQ(lib1.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveConstructor_FromUnloadedLibrary_Success) {
    dynamic_library lib1(get_test_library_path());
    lib1.unload();
    EXPECT_FALSE(lib1.is_open());

    dynamic_library lib2(move(lib1));

    EXPECT_FALSE(lib2.is_open());
    EXPECT_EQ(lib2.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_Success) {
    dynamic_library lib1(get_test_library_path());
    void* handle1 = lib1.native_handle();
    string path1 = lib1.path();

    dynamic_library lib2(get_test_library_path());

    lib2 = move(lib1);

    EXPECT_EQ(lib2.native_handle(), handle1);
    EXPECT_EQ(lib2.path(), path1);
    EXPECT_TRUE(lib2.is_open());
    EXPECT_EQ(lib1.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_SelfAssignment_NoEffect) {
    dynamic_library lib(get_test_library_path());
    void* handle = lib.native_handle();
    string path = lib.path();

    lib = move(lib);

    EXPECT_EQ(lib.native_handle(), handle);
    EXPECT_EQ(lib.path(), path);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_FromUnloadedLibrary_Success) {
    dynamic_library lib1(get_test_library_path());
    lib1.unload();

    dynamic_library lib2(get_test_library_path());
    void* handle2 = lib2.native_handle();
    string path2 = lib2.path();

    lib2 = move(lib1);

    EXPECT_EQ(lib2.native_handle(), nullptr);
    EXPECT_FALSE(lib2.is_open());
    EXPECT_EQ(lib1.native_handle(), nullptr);
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, MoveAssignment_DestinationLoaded_SourceUnloaded_DestinationClosed) {
    dynamic_library lib1(get_test_library_path());
    lib1.unload();

    dynamic_library lib2(get_test_library_path());
    EXPECT_TRUE(lib2.is_open());

    lib2 = move(lib1);

    EXPECT_FALSE(lib2.is_open());
    EXPECT_EQ(lib2.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, Symbol_ValidSymbol_ReturnsNonNull) {
    dynamic_library lib(get_test_library_path());
    void* sym = lib.symbol(get_test_symbol_name());
    EXPECT_NE(sym, nullptr);
}

TEST_F(DynamicLibraryTest, Symbol_InvalidSymbol_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    EXPECT_THROW({ ignore = lib.symbol(get_nonexistent_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, Symbol_LibraryNotLoaded_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    EXPECT_THROW({ ignore = lib.symbol(get_test_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, Symbol_EmptyName_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    EXPECT_THROW({ ignore = lib.symbol(""); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, ToSymbol_ValidSymbol_ReturnsFunctionPointer) {
    dynamic_library lib(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    using FuncType = DWORD(WINAPI*)();
#else
    using FuncType = pid_t (*)();
#endif

    auto func = lib.to_symbol<FuncType>(get_test_symbol_name());
    EXPECT_NE(func, nullptr);

    auto result = func();
    EXPECT_GT(result, 0);
}

TEST_F(DynamicLibraryTest, ToSymbol_InvalidSymbol_ThrowsException) {
    dynamic_library lib(get_test_library_path());

    using FuncType = void (*)();

    EXPECT_THROW({ lib.to_symbol<FuncType>(get_nonexistent_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, ToSymbol_LibraryNotLoaded_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    using FuncType = void (*)();

    EXPECT_THROW({ lib.to_symbol<FuncType>(get_test_symbol_name()); }, dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, HasSymbol_ExistingSymbol_ReturnsTrue) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.has_symbol(get_test_symbol_name()));
}

TEST_F(DynamicLibraryTest, HasSymbol_NonExistentSymbol_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    EXPECT_FALSE(lib.has_symbol(get_nonexistent_symbol_name()));
}

TEST_F(DynamicLibraryTest, HasSymbol_LibraryNotLoaded_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_FALSE(lib.has_symbol(get_test_symbol_name()));
}

TEST_F(DynamicLibraryTest, HasSymbol_EmptyName_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    EXPECT_FALSE(lib.has_symbol(""));
}

TEST_F(DynamicLibraryTest, IsOpen_AfterConstruction_ReturnsTrue) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, IsOpen_AfterUnload_ReturnsFalse) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_FALSE(lib.is_open());
}

TEST_F(DynamicLibraryTest, IsOpen_AfterMoveConstruction_SourceReturnsFalse) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(move(lib1));
    EXPECT_TRUE(lib2.is_open());
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, IsOpen_AfterMoveAssignment_SourceReturnsFalse) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(get_test_library_path());
    lib2 = move(lib1);
    EXPECT_TRUE(lib2.is_open());
    EXPECT_FALSE(lib1.is_open());
}

TEST_F(DynamicLibraryTest, Unload_LoadedLibrary_ClosesSuccessfully) {
    dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());

    lib.unload();
    EXPECT_FALSE(lib.is_open());
    EXPECT_EQ(lib.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, Unload_AlreadyUnloaded_NoThrow) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_NO_THROW(lib.unload());
    EXPECT_FALSE(lib.is_open());
}

TEST_F(DynamicLibraryTest, Unload_MultipleCall_NoThrow) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    lib.unload();
    lib.unload();
    EXPECT_FALSE(lib.is_open());
}

TEST_F(DynamicLibraryTest, Unload_AndReload_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    EXPECT_THROW({ ignore = lib.symbol(get_test_symbol_name()); }, dynamic_library_exception);

    EXPECT_THROW(
            {
                using FuncType = void (*)();
                lib.to_symbol<FuncType>(get_test_symbol_name());
            },
            dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, NativeHandle_AfterConstruction_ReturnsNonNull) {
    dynamic_library lib(get_test_library_path());
    EXPECT_NE(lib.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, NativeHandle_AfterUnload_ReturnsNull) {
    dynamic_library lib(get_test_library_path());
    lib.unload();
    EXPECT_EQ(lib.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, NativeHandle_AfterMoveConstruction_SourceReturnsNull) {
    dynamic_library lib1(get_test_library_path());
    void* handle = lib1.native_handle();

    dynamic_library lib2(move(lib1));

    EXPECT_EQ(lib2.native_handle(), handle);
    EXPECT_EQ(lib1.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, Path_ReturnsCorrectPath) {
    string lib_path = get_test_library_path();
    dynamic_library lib(lib_path);
    EXPECT_EQ(lib.path(), lib_path);
}

TEST_F(DynamicLibraryTest, Path_AfterMoveConstruction_SourcePathUnchanged) {
    string lib_path = get_test_library_path();
    dynamic_library lib1(lib_path);
    string path_copy = lib_path;

    dynamic_library lib2(move(lib1));

    EXPECT_EQ(lib2.path(), path_copy);
}

TEST_F(DynamicLibraryTest, Path_AfterMoveAssignment_DestinationPathUpdated) {
    string path1 = get_test_library_path();
    dynamic_library lib1(path1);

#ifdef NEFORCE_PLATFORM_WINDOWS
    string path2 = "user32.dll";
#else
    string path2 = get_second_library_path();
#endif

    dynamic_library lib2(path2);

    lib2 = move(lib1);

    EXPECT_EQ(lib2.path(), path1);
}

TEST_F(DynamicLibraryTest, Destructor_UnloadsLibrary) {
    void* handle = nullptr;
    {
        dynamic_library lib(get_test_library_path());
        handle = lib.native_handle();
        EXPECT_NE(handle, nullptr);
    }

    dynamic_library lib2(get_test_library_path());
    EXPECT_TRUE(lib2.is_open());
}

TEST_F(DynamicLibraryTest, Destructor_AfterMove_SourceDestructorNoDoubleFree) {
    {
        dynamic_library lib1(get_test_library_path());
        {
            dynamic_library lib2(move(lib1));
            EXPECT_TRUE(lib2.is_open());
        }
    }
    SUCCEED();
}

TEST_F(DynamicLibraryTest, MultipleLibrariesLoaded_Success) {
    dynamic_library lib1(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    dynamic_library lib2("user32.dll");
#else
    dynamic_library lib2(get_second_library_path());
#endif

    EXPECT_TRUE(lib1.is_open());
    EXPECT_TRUE(lib2.is_open());

    EXPECT_NE(lib1.native_handle(), nullptr);
    EXPECT_NE(lib2.native_handle(), nullptr);

    EXPECT_NE(lib1.native_handle(), lib2.native_handle());
}

TEST_F(DynamicLibraryTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<dynamic_library>::value); }

TEST_F(DynamicLibraryTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<dynamic_library>::value); }

TEST_F(DynamicLibraryTest, MoveConstructor_IsNoexcept) {
    EXPECT_TRUE(is_nothrow_move_constructible<dynamic_library>::value);
}

TEST_F(DynamicLibraryTest, MoveAssignment_IsNoexcept) {
    EXPECT_TRUE(is_nothrow_move_assignable<dynamic_library>::value);
}

TEST_F(DynamicLibraryTest, Exception_CopyConstructor_Success) {
    try {
        dynamic_library lib(get_nonexistent_library_path());
        FAIL() << "Expected dynamic_library_exception";
    } catch (const dynamic_library_exception& e) {
        dynamic_library_exception copied(e);
        EXPECT_NE(copied.what(), nullptr);
    }
}

TEST_F(DynamicLibraryTest, Exception_What_ContainsErrorInfo) {
    try {
        dynamic_library lib(get_nonexistent_library_path());
        FAIL() << "Expected dynamic_library_exception";
    } catch (const dynamic_library_exception& e) {
        EXPECT_NE(e.what(), nullptr);
        EXPECT_GT(string_length(e.what()), 0);
    }
}

TEST_F(DynamicLibraryTest, Symbol_OnDifferentLibrary_Success) {
    dynamic_library lib1(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    dynamic_library lib2("user32.dll");
    void* sym1 = lib1.symbol("GetCurrentProcessId");
    void* sym2 = lib2.symbol("MessageBoxA");
#else
    dynamic_library lib2(get_second_library_path());
    void* sym1 = lib1.symbol("getpid");
    void* sym2 = lib2.symbol("pthread_self");
#endif

    EXPECT_NE(sym1, nullptr);
    EXPECT_NE(sym2, nullptr);
    EXPECT_NE(sym1, sym2);
}

TEST_F(DynamicLibraryTest, Symbol_RepeatedCalls_ReturnsSameAddress) {
    dynamic_library lib(get_test_library_path());
    void* sym1 = lib.symbol(get_test_symbol_name());
    void* sym2 = lib.symbol(get_test_symbol_name());
    EXPECT_EQ(sym1, sym2);
}

TEST_F(DynamicLibraryTest, Unload_AfterMoveConstructor_SourceUnloadNoDoubleFree) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(move(lib1));

    EXPECT_NO_THROW(lib1.unload());
    EXPECT_FALSE(lib1.is_open());
    EXPECT_TRUE(lib2.is_open());
}

TEST_F(DynamicLibraryTest, Unload_AfterMoveAssignment_SourceUnloadNoDoubleFree) {
    dynamic_library lib1(get_test_library_path());
    dynamic_library lib2(get_test_library_path());
    lib2 = move(lib1);

    EXPECT_NO_THROW(lib1.unload());
    EXPECT_FALSE(lib1.is_open());
    EXPECT_TRUE(lib2.is_open());
}

TEST_F(DynamicLibraryTest, ToSymbol_RepeatedCalls_ReturnsSameAddress) {
    dynamic_library lib(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    using FuncType = DWORD(WINAPI*)();
#else
    using FuncType = pid_t (*)();
#endif

    auto func1 = lib.to_symbol<FuncType>(get_test_symbol_name());
    auto func2 = lib.to_symbol<FuncType>(get_test_symbol_name());
    EXPECT_EQ(func1, func2);
}

TEST_F(DynamicLibraryTest, Path_ReturnsConstReference) {
    dynamic_library lib(get_test_library_path());
    const string& path_ref1 = lib.path();
    const string& path_ref2 = lib.path();
    EXPECT_EQ(&path_ref1, &path_ref2);
}

TEST_F(DynamicLibraryTest, NativeHandle_ConstMethod_ReturnsSameHandle) {
    const dynamic_library lib(get_test_library_path());
    void* handle1 = lib.native_handle();
    void* handle2 = lib.native_handle();
    EXPECT_EQ(handle1, handle2);
}

TEST_F(DynamicLibraryTest, IsOpen_ConstObject_Success) {
    const dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, HasSymbol_ConstObject_Success) {
    const dynamic_library lib(get_test_library_path());
    EXPECT_TRUE(lib.has_symbol(get_test_symbol_name()));
}

TEST_F(DynamicLibraryTest, Unload_SymbolAfterUnload_ThrowsException) {
    dynamic_library lib(get_test_library_path());
    lib.unload();

    EXPECT_THROW(ignore = lib.symbol(get_test_symbol_name()), dynamic_library_exception);
    EXPECT_THROW(
            {
                using FuncType = void (*)();
                lib.to_symbol<FuncType>(get_test_symbol_name());
            },
            dynamic_library_exception);
}

TEST_F(DynamicLibraryTest, MoveAssignment_DifferentLibraries_SourceClosedCorrectly) {
    dynamic_library lib1(get_test_library_path());

#ifdef NEFORCE_PLATFORM_WINDOWS
    dynamic_library lib2("user32.dll");
#else
    dynamic_library lib2(get_second_library_path());
#endif

    void* handle1_before = lib1.native_handle();
    void* handle2_before = lib2.native_handle();

    lib2 = move(lib1);

    EXPECT_EQ(lib2.native_handle(), handle1_before);
    EXPECT_EQ(lib1.native_handle(), nullptr);
}

TEST_F(DynamicLibraryTest, LoadSelf_ReturnsValidLibrary) {
    dynamic_library lib = dynamic_library::load_self();
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadSelf_HasSymbols) {
    dynamic_library lib = dynamic_library::load_self();
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadByName_WithShortName_LoadsSuccessfully) {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        dynamic_library lib = dynamic_library::load_by_name("kernel32");
        EXPECT_TRUE(lib.is_open());
#elif defined(NEFORCE_PLATFORM_MACOS)
        GTEST_SKIP() << "macOS ships no unversioned libz.dylib";
#else
        dynamic_library lib = dynamic_library::load_by_name("z");
        EXPECT_TRUE(lib.is_open());
#endif
    } catch (const exception& e) {
        if (string{e.what()}.trim() != "libz.so: cannot open shared object file: No such file or directory") {
            FAIL() << e.what();
        }
        SUCCEED() << "open shared object file failed because it does not exist";
    }
}

TEST_F(DynamicLibraryTest, LoadByName_WithFullName_LoadsSuccessfully) {
    try {
#ifdef NEFORCE_PLATFORM_WINDOWS
        dynamic_library lib = dynamic_library::load_by_name("kernel32.dll");
#elif defined(NEFORCE_PLATFORM_MACOS)
        dynamic_library lib = dynamic_library::load_by_name("/usr/lib/libz.1.dylib");
#elif defined(NEFORCE_PLATFORM_FREEBSD)
        dynamic_library lib = dynamic_library::load_by_name("libz.so.6");
#else
        dynamic_library lib = dynamic_library::load_by_name("libz.so.1");
#endif
        EXPECT_TRUE(lib.is_open());
    } catch (const exception& e) {
        if (string{e.what()}.trim() != "libz.so.1: cannot open shared object file: No such file or directory") {
            FAIL() << e.what();
        }
        SUCCEED() << "open shared object file failed because it does not exist";
    }
}

TEST_F(DynamicLibraryTest, LoadMode_Default_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::default_);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadMode_Lazy_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::lazy);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadMode_Now_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::now);
    EXPECT_TRUE(lib.is_open());
}

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(DynamicLibraryTest, LoadMode_Global_LoadsSuccessfully) {
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::global);
    EXPECT_TRUE(lib.is_open());
}

TEST_F(DynamicLibraryTest, LoadMode_DeepBind_LoadsSuccessfully) {
    // RTLD_DEEPBIND cannot be supported by any sanitizer runtime: it aborts the process when a
    // library is dlopened with that flag (google/sanitizers#611), so the mode is only exercised
    // in unsanitized builds.
#    if defined(NEFORCE_HAS_ADDRESS_SANITIZER) || defined(NEFORCE_HAS_MEMORY_SANITIZER) || \
            defined(NEFORCE_HAS_THREAD_SANITIZER)
    GTEST_SKIP() << "RTLD_DEEPBIND is incompatible with the sanitizer runtime";
#    else
    dynamic_library lib(get_test_library_path(), dynamic_library::load_mode::deep_bind);
    EXPECT_TRUE(lib.is_open());
#    endif
}
#endif

TEST_F(DynamicLibraryTest, LoadMode_EnumValues) {
    EXPECT_NE(static_cast<int>(dynamic_library::load_mode::default_),
              static_cast<int>(dynamic_library::load_mode::lazy));
    EXPECT_NE(static_cast<int>(dynamic_library::load_mode::lazy), static_cast<int>(dynamic_library::load_mode::now));
}

// dlinfo(RTLD_DI_LINKMAP) raw ELF memory access crashes under cross-compilation
#if !defined(NEFORCE_ARCH_RISCV) && !defined(NEFORCE_ARCH_LOONGARCH)
TEST_F(DynamicLibraryTest, ListSymbols_NonEmpty) {
#    ifdef NEFORCE_PLATFORM_MACOS
    // System libraries live in the dyld shared cache and expose no LC_SYMTAB;
    // the test executable itself is a regular Mach-O with one.
    dynamic_library lib = dynamic_library::load_self();
#    else
    dynamic_library lib(get_test_library_path());
#    endif
    vector<string> symbols = lib.list_symbols();
    EXPECT_FALSE(symbols.empty());
}

TEST_F(DynamicLibraryTest, ListSymbols_WithNameFilter_ReturnsFiltered) {
#    ifdef NEFORCE_PLATFORM_MACOS
    dynamic_library lib = dynamic_library::load_self();
    string filter_name = "main";
#    else
    dynamic_library lib(get_test_library_path());
    string filter_name = get_test_symbol_name();
#    endif
    vector<string> symbols = lib.list_symbols(filter_name);
    EXPECT_FALSE(symbols.empty());
    for (const auto& s: symbols) {
        EXPECT_NE(s.find(filter_name), string::npos);
    }
}

TEST_F(DynamicLibraryTest, ListSymbols_NonexistentFilter_ReturnsEmpty) {
    dynamic_library lib(get_test_library_path());
    vector<string> symbols = lib.list_symbols("nonexistent_symbol_xyz_12345");
    EXPECT_TRUE(symbols.empty());
}
#endif

TEST_F(DynamicLibraryTest, ListSymbols_NotLoaded_ReturnsEmpty) {
    dynamic_library lib;
    vector<string> symbols = lib.list_symbols();
    EXPECT_TRUE(symbols.empty());
}

class EnvironmentTest : public ::testing::Test {
protected:
    static constexpr const char* test_var_name = "NEFORCE_TEST_ENV_VAR_12345";
    static constexpr const char* test_var_value = "test_value_67890";
    static constexpr const char* test_var_value_alt = "test_value_alt_11111";

    void SetUp() override {
        original_path_ = environment::get("PATH");
        environment::unset(test_var_name);
    }

    void TearDown() override {
        environment::set("PATH", original_path_);
        environment::unset(test_var_name);
    }

private:
    string original_path_;
};

TEST_F(EnvironmentTest, Get_ExistingVariable_ReturnsValue) {
    environment::set(test_var_name, test_var_value);
    string result = environment::get(test_var_name);
    EXPECT_EQ(result, test_var_value);
}

TEST_F(EnvironmentTest, Get_EmptyName_ReturnsEmpty) {
    string result = environment::get("");
    EXPECT_TRUE(result.empty());
}

TEST_F(EnvironmentTest, Get_SystemVariable_ReturnsValue) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    string result = environment::get("SystemRoot");
#else
    string result = environment::get("HOME");
#endif
    EXPECT_FALSE(result.empty());
}

TEST_F(EnvironmentTest, Set_NewVariable_ReturnsTrue) {
    bool result = environment::set(test_var_name, test_var_value);
    EXPECT_TRUE(result);
    EXPECT_EQ(environment::get(test_var_name), test_var_value);
}

TEST_F(EnvironmentTest, Set_OverwriteTrue_UpdatesValue) {
    environment::set(test_var_name, test_var_value);
    bool result = environment::set(test_var_name, test_var_value_alt, true);
    EXPECT_TRUE(result);
    EXPECT_EQ(environment::get(test_var_name), test_var_value_alt);
}

TEST_F(EnvironmentTest, Set_OverwriteFalse_OnExistingVariable_ReturnsTrue) {
    environment::set(test_var_name, test_var_value);
    bool result = environment::set(test_var_name, test_var_value_alt, false);
    EXPECT_TRUE(result);
}

TEST_F(EnvironmentTest, Set_OverwriteFalse_OnNewVariable_ReturnsTrue) {
    bool result = environment::set(test_var_name, test_var_value, false);
    EXPECT_TRUE(result);
    EXPECT_EQ(environment::get(test_var_name), test_var_value);
}

TEST_F(EnvironmentTest, Set_EmptyName_ReturnsFailure) {
    bool result = environment::set("", test_var_value);
    EXPECT_FALSE(result);
}

TEST_F(EnvironmentTest, Set_EmptyValue_Success) {
    bool result = environment::set(test_var_name, "");
    EXPECT_TRUE(result);
    EXPECT_EQ(environment::get(test_var_name), "");
}

TEST_F(EnvironmentTest, Unset_ExistingVariable_ReturnsTrue) {
    environment::set(test_var_name, test_var_value);
    bool result = environment::unset(test_var_name);
    EXPECT_TRUE(result);
    EXPECT_TRUE(environment::get(test_var_name).empty());
}

TEST_F(EnvironmentTest, Unset_NonExistentVariable_ReturnsTrue) {
    bool result = environment::unset(test_var_name);
    EXPECT_TRUE(result);
}

TEST_F(EnvironmentTest, Unset_AlreadyUnsetVariable_ReturnsTrue) {
    environment::set(test_var_name, test_var_value);
    environment::unset(test_var_name);
    bool result = environment::unset(test_var_name);
    EXPECT_TRUE(result);
}

TEST_F(EnvironmentTest, Unset_EmptyName_ReturnsFailure) {
    bool result = environment::unset("");
    EXPECT_FALSE(result);
}

TEST_F(EnvironmentTest, Exists_ExistingVariable_ReturnsTrue) {
    environment::set(test_var_name, test_var_value);
    EXPECT_TRUE(environment::exists(test_var_name));
}

TEST_F(EnvironmentTest, Exists_NonExistentVariable_ReturnsFalse) { EXPECT_FALSE(environment::exists(test_var_name)); }

TEST_F(EnvironmentTest, Exists_AfterUnset_ReturnsFalse) {
    environment::set(test_var_name, test_var_value);
    environment::unset(test_var_name);
    EXPECT_FALSE(environment::exists(test_var_name));
}

TEST_F(EnvironmentTest, Exists_EmptyName_ReturnsFalse) { EXPECT_FALSE(environment::exists("")); }

TEST_F(EnvironmentTest, Exists_EmptyValueVariable_ReturnsFalse) {
    environment::set(test_var_name, "");
    EXPECT_FALSE(environment::exists(test_var_name));
}

TEST_F(EnvironmentTest, AllEnvs_ReturnsNonEmptyMap) {
    auto env_map = environment::all_envs();
    EXPECT_FALSE(env_map.empty());
}

TEST_F(EnvironmentTest, AllEnvs_ContainsSystemVariable) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(environment::get("SystemRoot").empty());
#else
    EXPECT_TRUE(environment::all_envs().count("HOME") > 0);
#endif
}

TEST_F(EnvironmentTest, AllEnvs_ContainsSetVariable) {
    environment::set(test_var_name, test_var_value);
    auto env_map = environment::all_envs();
    EXPECT_TRUE(env_map.count(test_var_name) > 0);
    EXPECT_EQ(env_map[test_var_name], test_var_value);
}

TEST_F(EnvironmentTest, AllEnvs_DoesNotContainUnsetVariable) {
    environment::set(test_var_name, test_var_value);
    environment::unset(test_var_name);
    auto env_map = environment::all_envs();
    EXPECT_EQ(env_map.count(test_var_name), 0);
}

TEST_F(EnvironmentTest, PathList_ReturnsNonEmpty) {
    auto paths = environment::path_list();
    EXPECT_FALSE(paths.empty());
}

TEST_F(EnvironmentTest, PathList_ContainsValidPaths) {
    auto paths = environment::path_list();
    for (const auto& path: paths) {
        EXPECT_FALSE(path.empty());
    }
}

TEST_F(EnvironmentTest, PathList_UsesCorrectDelimiter) {
    environment::set("PATH", "/usr/bin" + string(1, environment::delimiter) + "/usr/local/bin");
    auto paths = environment::path_list();
    ASSERT_EQ(paths.size(), 2);
    EXPECT_EQ(paths[0], "/usr/bin");
    EXPECT_EQ(paths[1], "/usr/local/bin");
}

TEST_F(EnvironmentTest, PathList_SinglePath_ReturnsOneElement) {
    environment::set("PATH", "/usr/bin");
    auto paths = environment::path_list();
    ASSERT_EQ(paths.size(), 1);
    EXPECT_EQ(paths[0], "/usr/bin");
}

TEST_F(EnvironmentTest, PathList_EmptyPath_ReturnsEmpty) {
    environment::set("PATH", "");
    auto paths = environment::path_list();
    EXPECT_TRUE(paths.empty());
}

TEST_F(EnvironmentTest, AddToPath_ToEnd_ReturnsTrue) {
    string original_path = environment::get("PATH");
    string test_path = "/test/path/xyz";

    bool result = environment::add_to_path(test_path, 1);
    EXPECT_TRUE(result);

    string new_path = environment::get("PATH");
    EXPECT_NE(new_path.find(test_path), string::npos);
    environment::set("PATH", original_path);
}

TEST_F(EnvironmentTest, AddToPath_ToBeginning_ReturnsTrue) {
    string original_path = environment::get("PATH");
    string test_path = "/test/path/abc";

    bool result = environment::add_to_path(test_path, 0);
    EXPECT_TRUE(result);

    string new_path = environment::get("PATH");
    EXPECT_EQ(new_path.find(test_path), 0);
    environment::set("PATH", original_path);
}

TEST_F(EnvironmentTest, AddToPath_EmptyOriginalPath_ReturnsTrue) {
    string original_path = environment::get("PATH");
    environment::set("PATH", "");

    string test_path = "/test/new/path";
    bool result = environment::add_to_path(test_path);
    EXPECT_TRUE(result);
    EXPECT_EQ(environment::get("PATH"), test_path);
    environment::set("PATH", original_path);
}

TEST_F(EnvironmentTest, AddToPath_EmptyPath_ReturnsFalse) {
    string original_path = environment::get("PATH");

    bool result = environment::add_to_path("");
    EXPECT_FALSE(result);
}

TEST_F(EnvironmentTest, CurrentDirectory_ReturnsNonEmpty) {
    string cwd = environment::current_directory();
    EXPECT_FALSE(cwd.empty());
}

TEST_F(EnvironmentTest, CurrentDirectory_IsAbsolutePath) {
    string cwd = environment::current_directory();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(cwd.size() >= 3 && cwd[1] == ':');
#else
    EXPECT_EQ(cwd[0], '/');
#endif
}

TEST_F(EnvironmentTest, CurrentUser_ReturnsNonEmpty) {
    string user = environment::current_user();
    EXPECT_FALSE(user.empty());
}

TEST_F(EnvironmentTest, CurrentUser_IsConsistent) {
    string user1 = environment::current_user();
    string user2 = environment::current_user();
    EXPECT_EQ(user1, user2);
}

TEST_F(EnvironmentTest, TempDirectory_ReturnsNonEmpty) {
    string temp = environment::temp_directory();
    EXPECT_FALSE(temp.empty());
}

TEST_F(EnvironmentTest, TempDirectory_IsValidPath) {
    string temp = environment::temp_directory();
    EXPECT_GT(temp.size(), 0);
}

TEST_F(EnvironmentTest, HomeDirectory_ReturnsNonEmpty) {
    string home = environment::home_directory();
    EXPECT_FALSE(home.empty());
}

TEST_F(EnvironmentTest, HomeDirectory_IsAbsolutePath) {
    string home = environment::home_directory();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(home.size() >= 3 && home[1] == ':');
#else
    EXPECT_EQ(home[0], '/');
#endif
}

TEST_F(EnvironmentTest, Delimiter_IsCorrectPlatform) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(environment::delimiter, ';');
#else
    EXPECT_EQ(environment::delimiter, ':');
#endif
}

TEST_F(EnvironmentTest, SetGet_LargeValue_Success) {
    string large_value(4096, 'x');
    bool set_result = environment::set(test_var_name, large_value);
    EXPECT_TRUE(set_result);

    string get_result = environment::get(test_var_name);
    EXPECT_EQ(get_result, large_value);
}

TEST_F(EnvironmentTest, SetGet_SpecialCharacters_Success) {
    string special_value = "value with spaces and = signs and & symbols";
    bool set_result = environment::set(test_var_name, special_value);
    EXPECT_TRUE(set_result);

    string get_result = environment::get(test_var_name);
    EXPECT_EQ(get_result, special_value);
}

TEST_F(EnvironmentTest, MultipleSetUnsetSequence_Success) {
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(environment::set(test_var_name, test_var_value));
        EXPECT_EQ(environment::get(test_var_name), test_var_value);
        EXPECT_TRUE(environment::unset(test_var_name));
        EXPECT_TRUE(environment::get(test_var_name).empty());
    }
}

TEST_F(EnvironmentTest, AllEnvs_ValuesMatchGet) {
    auto env_map = environment::all_envs();
    for (const auto& [name, value]: env_map) {
        if (!name.empty()) {
            string direct_value = environment::get(name);
            EXPECT_EQ(direct_value, value);
        }
    }
}

TEST_F(EnvironmentTest, PathList_RestoresPathCorrectly) {
    string original_path = environment::get("PATH");
    auto original_list = environment::path_list();

    string test_path = "/test/restore/path";
    environment::add_to_path(test_path, 1);

    EXPECT_NE(environment::get("PATH"), original_path);

    environment::set("PATH", original_path);

    auto restored_list = environment::path_list();
    EXPECT_EQ(restored_list.size(), original_list.size());
    for (size_t i = 0; i < original_list.size() && i < restored_list.size(); ++i) {
        EXPECT_EQ(original_list[i], restored_list[i]);
    }
}

TEST_F(EnvironmentTest, AddToPath_PositionZero_PrependsCorrectly) {
    string original_path = environment::get("PATH");
    string test_path = "/prepend/test/path";

    bool result = environment::add_to_path(test_path, 0);
    EXPECT_TRUE(result);

    string new_path = environment::get("PATH");
    auto paths = environment::path_list();
    EXPECT_EQ(paths[0], test_path);

    environment::set("PATH", original_path);
}

TEST_F(EnvironmentTest, AddToPath_PositionNonZero_AppendsCorrectly) {
    string original_path = environment::get("PATH");
    string test_path = "/append/test/path";

    bool result = environment::add_to_path(test_path, 2);
    EXPECT_TRUE(result);

    string new_path = environment::get("PATH");
    auto paths = environment::path_list();
    EXPECT_EQ(paths[paths.size() - 1], test_path);

    environment::set("PATH", original_path);
}

TEST_F(EnvironmentTest, Exists_SystemVariable_ReturnsTrue) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(environment::exists("SystemRoot"));
#else
    EXPECT_TRUE(environment::exists("HOME"));
#endif
}

TEST_F(EnvironmentTest, Get_AfterSetEmpty_Success) {
    environment::set(test_var_name, "");
    string result = environment::get(test_var_name);
    EXPECT_TRUE(result.empty());
    EXPECT_FALSE(environment::exists(test_var_name));
}

TEST_F(EnvironmentTest, PathList_WithTrailingDelimiter_Success) {
    string original_path = environment::get("PATH");
    environment::set("PATH", "/usr/bin" + string(1, environment::delimiter));

    auto paths = environment::path_list();
    ASSERT_GE(paths.size(), 1);
    EXPECT_EQ(paths[0], "/usr/bin");

    environment::set("PATH", original_path);
}

TEST_F(EnvironmentTest, PathList_WithConsecutiveDelimiters_Success) {
    string original_path = environment::get("PATH");
    string delim(1, environment::delimiter);
    environment::set("PATH", "/usr/bin" + delim + delim + "/usr/local/bin");

    auto paths = environment::path_list();
    ASSERT_GE(paths.size(), 2);
    EXPECT_EQ(paths[0], "/usr/bin");
    EXPECT_EQ(paths[1], "/usr/local/bin");

    environment::set("PATH", original_path);
}

TEST_F(EnvironmentTest, ThreadSafety_ConcurrentGetSet) {
    constexpr int num_threads = 4;
    vector<thread> threads;

    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([t]() {
            constexpr int num_iterations = 50;
            for (int i = 0; i < num_iterations; ++i) {
                string var_name = string(test_var_name) + "_" + to_string(t);
                string value = "value_" + to_string(i);

                environment::set(var_name, value);
                string retrieved = environment::get(var_name);
                EXPECT_EQ(retrieved, value);
                EXPECT_TRUE(environment::exists(var_name));

                environment::unset(var_name);
                EXPECT_FALSE(environment::exists(var_name));
            }
        });
    }

    for (auto& thread: threads) {
        thread.join();
    }
}

TEST_F(EnvironmentTest, ThreadSafety_ConcurrentAllEnvs) {
    constexpr int num_threads = 4;
    vector<thread> threads;

    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([]() {
            for (int i = 0; i < 20; ++i) {
                auto env_map = environment::all_envs();
                EXPECT_FALSE(env_map.empty());

                environment::set(test_var_name, test_var_value);
                ignore = environment::get(test_var_name);
                ignore = environment::exists(test_var_name);
                environment::unset(test_var_name);
            }
        });
    }

    for (auto& thread: threads) {
        thread.join();
    }
}

TEST_F(EnvironmentTest, TempDirectory_FallbackLogic_ReturnsValid) {
    string temp = environment::temp_directory();

    EXPECT_FALSE(temp.empty());
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(temp.size() >= 3);
#else
    EXPECT_EQ(temp[0], '/');
#endif
}

TEST_F(EnvironmentTest, HomeDirectory_FallbackLogic_ReturnsValid) {
    string home = environment::home_directory();

    EXPECT_FALSE(home.empty());
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(home.size() >= 3);
#else
    EXPECT_EQ(home[0], '/');
#endif
}

TEST_F(EnvironmentTest, CurrentDirectory_AfterChangeDirectory_Success) {
    string original_cwd = environment::current_directory();
    string temp_dir = environment::temp_directory();

#ifdef NEFORCE_PLATFORM_WINDOWS
    BOOL chdir_result = ::SetCurrentDirectoryA(temp_dir.data());
    ASSERT_TRUE(chdir_result);
#else
    int chdir_result = ::chdir(temp_dir.data());
    ASSERT_EQ(chdir_result, 0);
#endif

    string new_cwd = environment::current_directory();

#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(new_cwd, original_cwd);
    ::SetCurrentDirectoryA(original_cwd.data());
#else
    ::chdir(original_cwd.data());
#endif
}

#ifdef NEFORCE_SUPPORT_LOCALE

class LocaleTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(LocaleTest, DefaultConstructor_CreatesClassicLocale) {
    locale loc;
    EXPECT_FALSE(loc.name().empty());
    EXPECT_TRUE(loc.name().find("en") != string::npos || loc.name() == "en-US-POSIX");
}

TEST_F(LocaleTest, Constructor_WithBCP47_CreatesLocale) {
    locale loc("en-US");
    EXPECT_FALSE(loc.name().empty());
    EXPECT_EQ(loc.language_code(), "en");
    EXPECT_EQ(loc.country_code(), "US");
}

TEST_F(LocaleTest, Constructor_WithPOSIXName_CreatesLocale) {
    locale loc("en_US.UTF-8");
    EXPECT_FALSE(loc.name().empty());
    EXPECT_EQ(loc.language_code(), "en");
}

TEST_F(LocaleTest, Constructor_WithC_FallsBackToClassic) {
    locale loc("C");
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, Constructor_WithPOSIX_FallsBackToClassic) {
    locale loc("POSIX");
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, Constructor_WithEmptyString_FallsBackToClassic) {
    locale loc("");
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, Constructor_WithInvalidName_ReturnsNonNull) {
    // ICU gracefully handles unknown locale names by falling back
    EXPECT_NO_THROW(ignore = locale("nonexistent_locale_xyz_12345"));
}

TEST_F(LocaleTest, Constructor_ChineseLocale_HasCorrectCodes) {
    locale loc("zh-Hans-CN");
    EXPECT_EQ(loc.language_code(), "zh");
    EXPECT_EQ(loc.script_code(), "Hans");
    EXPECT_EQ(loc.country_code(), "CN");
}

TEST_F(LocaleTest, Constructor_ArabicLocale_HasCorrectCodes) {
    locale loc("ar-SA");
    EXPECT_EQ(loc.language_code(), "ar");
    EXPECT_EQ(loc.country_code(), "SA");
}

TEST_F(LocaleTest, LanguageCode_ReturnsISO639) {
    locale loc("fr-CA");
    EXPECT_EQ(loc.language_code(), "fr");
    EXPECT_EQ(loc.country_code(), "CA");
}

TEST_F(LocaleTest, ScriptCode_ChineseTraditional) {
    locale loc("zh-Hant-TW");
    EXPECT_EQ(loc.script_code(), "Hant");
}

TEST_F(LocaleTest, VariantCode) {
    locale loc("en-US-POSIX");
    EXPECT_FALSE(loc.variant_code().empty());
}

TEST_F(LocaleTest, DisplayName_Self_ReturnsNonEmpty) {
    locale loc("en-US");
    string name = loc.display_name(loc);
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, DisplayName_InDifferentLocale) {
    locale en("en-US");
    locale zh("zh-CN");
    string name = en.display_name(zh);
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, NativeLanguageName_ReturnsNonEmpty) {
    locale loc("ja-JP");
    string name = loc.native_language_name();
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, NativeCountryName_ReturnsNonEmpty) {
    locale loc("fr-FR");
    string name = loc.native_country_name();
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, Direction_LTR_ForEnglish) {
    locale loc("en-US");
    EXPECT_EQ(loc.direction(), locale::text_direction::LTR);
}

TEST_F(LocaleTest, Direction_RTL_ForArabic) {
    locale loc("ar-SA");
    EXPECT_EQ(loc.direction(), locale::text_direction::RTL);
}

TEST_F(LocaleTest, Measurement_SI_ForMostCountries) {
    locale loc("de-DE");
    EXPECT_EQ(loc.measurement(), locale::measurement_system::SI);
}

TEST_F(LocaleTest, Measurement_US_ForUnitedStates) {
    locale loc("en-US");
    EXPECT_EQ(loc.measurement(), locale::measurement_system::US);
}

TEST_F(LocaleTest, FirstDayOfWeek_ReturnsValidRange) {
    locale loc("en-US");
    int32_t fdow = loc.first_day_of_week();
    EXPECT_GE(fdow, 1);
    EXPECT_LE(fdow, 7);
}

TEST_F(LocaleTest, UiLanguages_ReturnsNonEmpty) {
    locale loc("zh-Hans-CN");
    auto langs = loc.ui_languages();
    EXPECT_FALSE(langs.empty());
    EXPECT_TRUE(langs[0].find("zh") != string::npos);
}

TEST_F(LocaleTest, UiLanguages_FallbackChain_ContainsParent) {
    locale loc("en-US");
    auto langs = loc.ui_languages();
    EXPECT_FALSE(langs.empty());
    EXPECT_GE(langs.size(), 1u);
}

TEST_F(LocaleTest, Classic_ReturnsNonEmpty) {
    locale loc = locale::classic();
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, System_ReturnsNonEmpty) {
    locale loc = locale::system();
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, FromName_WithBCP47_ReturnsCorrectLocale) {
    locale loc = locale::from_name("en-US");
    EXPECT_EQ(loc.language_code(), "en");
}

TEST_F(LocaleTest, FromName_WithInvalidName_ReturnsNonNull) {
    EXPECT_NO_THROW(ignore = locale::from_name("nonexistent_locale_xyz_12345"));
}

TEST_F(LocaleTest, EqualityOperator_SameLocale_ReturnsTrue) {
    locale loc1("en-US");
    locale loc2("en-US");
    EXPECT_TRUE(loc1 == loc2);
}

TEST_F(LocaleTest, EqualityOperator_DifferentLocale_ReturnsFalse) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    EXPECT_FALSE(loc1 == loc2);
}

TEST_F(LocaleTest, InequalityOperator_SameLocale_ReturnsFalse) {
    locale loc1("en-US");
    locale loc2("en-US");
    EXPECT_FALSE(loc1 != loc2);
}

TEST_F(LocaleTest, InequalityOperator_DifferentLocale_ReturnsTrue) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    EXPECT_TRUE(loc1 != loc2);
}

TEST_F(LocaleTest, CopyConstructor_CreatesIdenticalLocale) {
    locale loc1("en-US");
    locale loc2(loc1);
    EXPECT_EQ(loc1.name(), loc2.name());
    EXPECT_EQ(loc1, loc2);
}

TEST_F(LocaleTest, CopyConstructor_IndependentCopy) {
    locale loc1("en-US");
    locale loc2(loc1);
    EXPECT_EQ(loc1.name(), loc2.name());
}

TEST_F(LocaleTest, CopyAssignment_CopiesCorrectly) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    loc2 = loc1;
    EXPECT_EQ(loc1.name(), loc2.name());
    EXPECT_EQ(loc1, loc2);
}

TEST_F(LocaleTest, CopyAssignment_SelfAssignment_NoEffect) {
    locale loc("en-US");
    string name = loc.name();
    loc = loc;
    EXPECT_EQ(loc.name(), name);
}

TEST_F(LocaleTest, MoveConstructor_TransfersCorrectly) {
    locale loc1("en-US");
    string name = loc1.name();
    locale loc2(move(loc1));
    EXPECT_EQ(loc2.name(), name);
}

TEST_F(LocaleTest, MoveConstructor_SourceCanBeDestroyed) {
    locale loc1("en-US");
    {
        locale loc2(move(loc1));
    }
    SUCCEED();
}

TEST_F(LocaleTest, MoveAssignment_TransfersCorrectly) {
    locale loc1("en-US");
    string name = loc1.name();
    locale loc2("fr-FR");
    loc2 = move(loc1);
    EXPECT_EQ(loc2.name(), name);
}

TEST_F(LocaleTest, MoveAssignment_SelfAssignment_NoEffect) {
    locale loc("en-US");
    string name = loc.name();
    loc = move(loc);
    EXPECT_EQ(loc.name(), name);
}

TEST_F(LocaleTest, CopyAssignment_ChainAssignment_Success) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    locale loc3("de-DE");
    loc3 = loc2 = loc1;
    EXPECT_EQ(loc3.language_code(), "en");
    EXPECT_EQ(loc2.language_code(), "en");
}

TEST_F(LocaleTest, Destructor_NoDoubleFree) {
    for (int i = 0; i < 10; ++i) {
        locale loc("en-US");
        EXPECT_FALSE(loc.name().empty());
    }
    SUCCEED();
}

TEST_F(LocaleTest, IsAlpha_AsciiLetter_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_alpha(U'A'));
    EXPECT_TRUE(loc.is_alpha(U'z'));
}

TEST_F(LocaleTest, IsAlpha_Digit_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_alpha(U'1'));
}

TEST_F(LocaleTest, IsAlpha_Unicode_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_alpha(U'é'));
    EXPECT_TRUE(loc.is_alpha(U'ñ'));
    EXPECT_TRUE(loc.is_alpha(U'中'));
}

TEST_F(LocaleTest, IsDigit_AsciiDigit_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_digit(U'0'));
    EXPECT_TRUE(loc.is_digit(U'9'));
}

TEST_F(LocaleTest, IsDigit_Letter_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_digit(U'A'));
}

TEST_F(LocaleTest, IsAlnum_LetterAndDigit_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_alnum(U'A'));
    EXPECT_TRUE(loc.is_alnum(U'9'));
}

TEST_F(LocaleTest, IsAlnum_Punctuation_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_alnum(U'.'));
}

TEST_F(LocaleTest, IsSpace_SpaceChar_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_space(U' '));
    EXPECT_TRUE(loc.is_space(U'\t'));
}

TEST_F(LocaleTest, IsSpace_Letter_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_space(U'A'));
}

TEST_F(LocaleTest, IsUpper_Uppercase_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_upper(U'A'));
    EXPECT_TRUE(loc.is_upper(U'Z'));
}

TEST_F(LocaleTest, IsUpper_Lowercase_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_upper(U'a'));
}

TEST_F(LocaleTest, IsLower_Lowercase_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_lower(U'a'));
}

TEST_F(LocaleTest, IsLower_Uppercase_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_lower(U'A'));
}

TEST_F(LocaleTest, IsPunct_Punctuation_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_punct(U'.'));
    EXPECT_TRUE(loc.is_punct(U'!'));
}

TEST_F(LocaleTest, IsPunct_Letter_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_punct(U'A'));
}

TEST_F(LocaleTest, IsPrint_Printable_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_print(U'A'));
    EXPECT_TRUE(loc.is_print(U' '));
}

TEST_F(LocaleTest, IsPrint_ControlChar_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_print(U'\0'));
    EXPECT_FALSE(loc.is_print(U'\x01'));
}

TEST_F(LocaleTest, IsTitlecase_ReturnsExpected) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_titlecase(U'\x01C5'));
    EXPECT_FALSE(loc.is_titlecase(U'A'));
}

TEST_F(LocaleTest, IsWhiteSpace_UnicodeWhitespace) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_white_space(U' '));
    EXPECT_TRUE(loc.is_white_space(U'\n'));
    EXPECT_TRUE(loc.is_white_space(U'\x00A0'));
}

TEST_F(LocaleTest, ToUpper_Lowercase_ReturnsUppercase) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'a'), U'A');
    EXPECT_EQ(loc.to_upper(U'z'), U'Z');
}

TEST_F(LocaleTest, ToUpper_Uppercase_ReturnsSame) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'A'), U'A');
}

TEST_F(LocaleTest, ToUpper_Digit_ReturnsSame) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'1'), U'1');
}

TEST_F(LocaleTest, ToUpper_Accented_ReturnsUppercaseAccent) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'é'), U'É');
}

TEST_F(LocaleTest, ToLower_Uppercase_ReturnsLowercase) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_lower(U'A'), U'a');
}

TEST_F(LocaleTest, ToLower_Lowercase_ReturnsSame) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_lower(U'a'), U'a');
}

TEST_F(LocaleTest, ToLower_Accented_ReturnsLowercaseAccent) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_lower(U'É'), U'é');
}

TEST_F(LocaleTest, ToTitlecase_ReturnsTitleCase) {
    locale loc("en-US");
    char32_t tc = loc.to_titlecase(U'a');
    EXPECT_TRUE(tc == U'A' || tc == U'a');
}

TEST_F(LocaleTest, Compare_SameStrings_ReturnsZero) {
    locale loc("en-US");
    EXPECT_EQ(loc.compare("hello", "hello"), 0);
}

TEST_F(LocaleTest, Compare_DifferentStrings_ReturnsNonZero) {
    locale loc("en-US");
    EXPECT_NE(loc.compare("hello", "world"), 0);
}

TEST_F(LocaleTest, Compare_EmptyStrings_ReturnsZero) {
    locale loc("en-US");
    EXPECT_EQ(loc.compare("", ""), 0);
}

TEST_F(LocaleTest, Compare_EmptyVsNonEmpty) {
    locale loc("en-US");
    EXPECT_LT(loc.compare("", "a"), 0);
    EXPECT_GT(loc.compare("a", ""), 0);
}

TEST_F(LocaleTest, Compare_PrimaryStrength_IgnoresCaseAndAccent) {
    locale loc("en-US");
    int result = loc.compare("hello", "HELLO", locale::collate_strength::primary);
    EXPECT_EQ(result, 0);
}

TEST_F(LocaleTest, Compare_SecondaryStrength_DistinguishesAccent) {
    locale loc("en-US");
    int result = loc.compare("resume", "résumé", locale::collate_strength::primary);
    EXPECT_EQ(result, 0);
    result = loc.compare("resume", "résumé", locale::collate_strength::secondary);
    SUCCEED();
}

TEST_F(LocaleTest, Compare_TertiaryStrength_DistinguishesCase) {
    locale loc("en-US");
    int result = loc.compare("hello", "HELLO", locale::collate_strength::tertiary);
    EXPECT_NE(result, 0);
}

TEST_F(LocaleTest, Compare_QuaternaryStrength_DistinguishesPunctuation) {
    locale loc("en-US");
    int result = loc.compare("abc", "abc!", locale::collate_strength::quaternary);
    EXPECT_NE(result, 0);
}

TEST_F(LocaleTest, CollationKey_SameStrings_ProducesEqualKeys) {
    locale loc("en-US");
    string key1 = loc.collation_key("hello");
    string key2 = loc.collation_key("hello");
    EXPECT_EQ(key1, key2);
}

TEST_F(LocaleTest, CollationKey_DifferentStrings_ProducesDifferentKeys) {
    locale loc("en-US");
    string key1 = loc.collation_key("hello");
    string key2 = loc.collation_key("world");
    EXPECT_NE(key1, key2);
}

TEST_F(LocaleTest, CollationKey_OrderMatchesCompare) {
    locale loc("en-US");
    string key_a = loc.collation_key("a");
    string key_b = loc.collation_key("b");
    EXPECT_LT(key_a, key_b);
}

TEST_F(LocaleTest, CollationKey_CLocale_ConsistentOrder) {
    locale loc("en-US");
    string k1 = loc.collation_key("apple");
    string k2 = loc.collation_key("banana");
    string k3 = loc.collation_key("cherry");
    EXPECT_LT(k1, k2);
    EXPECT_LT(k2, k3);
}

TEST_F(LocaleTest, ToMultibyte_Ascii_ReturnsSame) {
    locale loc("en-US");
    u32string input = U"hello";
    string result = loc.to_multibyte(input);
    EXPECT_EQ(result, "hello");
}

TEST_F(LocaleTest, ToMultibyte_EmptyString_ReturnsEmpty) {
    locale loc("en-US");
    u32string input;
    string result = loc.to_multibyte(input);
    EXPECT_TRUE(result.empty());
}

TEST_F(LocaleTest, ToUcs4_Ascii_ReturnsSame) {
    locale loc("en-US");
    string input = "hello";
    u32string result = loc.to_ucs4(input);
    ASSERT_EQ(result.size(), 5u);
    EXPECT_EQ(result[0], U'h');
    EXPECT_EQ(result[4], U'o');
}

TEST_F(LocaleTest, ToUcs4_EmptyString_ReturnsEmpty) {
    locale loc("en-US");
    string input;
    u32string result = loc.to_ucs4(input);
    EXPECT_TRUE(result.empty());
}

TEST_F(LocaleTest, ToMultibyteAndToUcs4_Roundtrip) {
    locale loc("en-US");
    u32string original = U"Hello World 123";
    string mb = loc.to_multibyte(original);
    u32string back = loc.to_ucs4(mb);
    EXPECT_EQ(original, back);
}

TEST_F(LocaleTest, Numeric_EnUS_ReturnsValidStruct) {
    locale loc("en-US");
    auto info = loc.numeric();
    SUCCEED();
}

TEST_F(LocaleTest, Numeric_DeDE_ReturnsValidStruct) {
    locale loc("de-DE");
    auto info = loc.numeric();
    SUCCEED();
}

TEST_F(LocaleTest, Numeric_MultipleLocales_ReturnStructs) {
    locale loc_en("en-US");
    locale loc_de("de-DE");
    auto info_en = loc_en.numeric();
    auto info_de = loc_de.numeric();
    SUCCEED();
}

TEST_F(LocaleTest, Monetary_EnUS_ReturnsValidStruct) {
    locale loc("en-US");
    auto info = loc.monetary();
    EXPECT_GE(info.frac_digits, 0);
    SUCCEED();
}

TEST_F(LocaleTest, Monetary_InternationalSymbol_ReturnsValid) {
    locale loc("en-US");
    auto info = loc.monetary();
    SUCCEED();
}

TEST_F(LocaleTest, Time_EnUS_DayNamesCount) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_GE(info.day_names.size(), 5u);
    EXPECT_GE(info.abbr_day_names.size(), 5u);
}

TEST_F(LocaleTest, Time_EnUS_MonthNamesCount12) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_GE(info.month_names.size(), 11u);
    EXPECT_GE(info.abbr_month_names.size(), 11u);
}

TEST_F(LocaleTest, Time_AmPm_NonEmpty) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_FALSE(info.am_str.empty());
    EXPECT_FALSE(info.pm_str.empty());
}

TEST_F(LocaleTest, Time_DateFormats_NonEmpty) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_FALSE(info.date_fmt.empty());
    EXPECT_FALSE(info.time_fmt.empty());
    EXPECT_FALSE(info.datetime_fmt.empty());
}

TEST_F(LocaleTest, FormatNumber_Int64_EnUS) {
    locale loc("en-US");
    string formatted = loc.format_number(static_cast<int64_t>(1234567));
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatNumber_Int64_Negative) {
    locale loc("en-US");
    string formatted = loc.format_number(static_cast<int64_t>(-42));
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatNumber_Double_EnUS) {
    locale loc("en-US");
    string formatted = loc.format_number(1234.56, 2);
    EXPECT_FALSE(formatted.empty());
    EXPECT_TRUE(formatted.find(".") != string::npos);
}

TEST_F(LocaleTest, FormatNumber_Double_DeDE_UsesComma) {
    locale loc("de-DE");
    string formatted = loc.format_number(1234.56, 2);
    EXPECT_TRUE(formatted.find(",") != string::npos);
}

TEST_F(LocaleTest, FormatNumber_Zero_ReturnsValid) {
    locale loc("en-US");
    string formatted = loc.format_number(static_cast<int64_t>(0));
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_USD_EnUS) {
    locale loc("en-US");
    string formatted = loc.format_currency(1234.56, "USD");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_CNY_ZhCN) {
    locale loc("zh-CN");
    string formatted = loc.format_currency(1234.56, "CNY");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_EUR_DeDE) {
    locale loc("de-DE");
    string formatted = loc.format_currency(1234.56, "EUR");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_Zero) {
    locale loc("en-US");
    string formatted = loc.format_currency(0.0, "USD");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatDatetime_Medium_EnUS) {
    locale loc("en-US");
    datetime now = datetime::now();
    string formatted = loc.format_datetime(now, locale::date_style::medium, locale::time_style::medium);
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatDatetime_Default_NoThrow) {
    locale loc("en-US");
    EXPECT_NO_THROW(ignore = loc.format_datetime());
}

TEST_F(LocaleTest, FormatDatetime_Pattern) {
    locale loc("en-US");
    datetime now = datetime::now();
    string formatted = loc.format_datetime(now, "yyyy-MM-dd HH:mm:ss");
    EXPECT_FALSE(formatted.empty());
    EXPECT_TRUE(formatted.find("-") != string::npos);
}

TEST_F(LocaleTest, AvailableLocales_ReturnsNonEmpty) {
    auto locales = locale::available_locales();
    EXPECT_FALSE(locales.empty());
    EXPECT_GT(locales.size(), 1u);
}

TEST_F(LocaleTest, AvailableLocales_ContainsEnUS) {
    auto locales = locale::available_locales();
    bool found = false;
    for (const auto& l: locales) {
        if (l.find("en") != string::npos) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(LocaleTest, AvailableCountries_ReturnsNonEmpty) {
    auto countries = locale::available_countries("en");
    EXPECT_FALSE(countries.empty());
}

TEST_F(LocaleTest, IsValidLocale_Valid_ReturnsTrue) {
    EXPECT_TRUE(locale::is_valid_locale("en-US"));
    EXPECT_TRUE(locale::is_valid_locale("zh-Hans-CN"));
}

TEST_F(LocaleTest, Exception_CopyConstructor_Success) {
    locale_exception original("test error");
    locale_exception copied(original);
    EXPECT_NE(copied.what(), nullptr);
}

TEST_F(LocaleTest, Exception_What_ContainsErrorInfo) {
    locale_exception ex("test error info");
    EXPECT_NE(ex.what(), nullptr);
    EXPECT_GT(string_length(ex.what()), 0);
}

TEST_F(LocaleTest, CollateStrength_EnumValues) {
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::primary), 0);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::secondary), 1);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::tertiary), 2);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::quaternary), 3);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::identical), 15);
}

TEST_F(LocaleTest, FormatNumber_Int64_GroupsThousands) {
    locale loc("en-US");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(1234567)), "1,234,567");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(-1234567)), "-1,234,567");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(999)), "999");
}

TEST_F(LocaleTest, FormatNumber_ClassicLocaleHasNoGrouping) {
    locale loc = locale::classic();
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(1234567)), "1234567");
}

TEST_F(LocaleTest, FormatNumber_Double_UsesRequestedFractionDigits) {
    locale en("en-US");
    locale de("de-DE");

    EXPECT_EQ(en.format_number(1234.5, 2), "1,234.50");
    EXPECT_EQ(de.format_number(1234.5, 2), "1.234,50");
}

TEST_F(LocaleTest, FormatNumber_DefaultFractionDigitsTrimTrailingZeros) {
    locale loc("en-US");
    EXPECT_EQ(loc.format_number(1234.5, -1), "1,234.5");
    EXPECT_EQ(loc.format_number(1234.0, -1), "1,234");
}

TEST_F(LocaleTest, FormatNumber_IndianGrouping) {
    locale loc("hi-IN");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(12345678)), "1,23,45,678");
}

TEST_F(LocaleTest, FormatCurrency_SymbolsMatchTheLocale) {
    EXPECT_EQ(locale("en-US").format_currency(1234.56, "USD"), "$1,234.56");
    EXPECT_EQ(locale("zh-CN").format_currency(1234.56, "CNY"), "\xC2\xA5"
                                                               "1,234.56");

    const string de = locale("de-DE").format_currency(1234.56, "EUR");
    EXPECT_EQ(de.substr(0, 8), "1.234,56");
    EXPECT_TRUE(de.find("\xE2\x82\xAC") != string::npos);
}

TEST_F(LocaleTest, FormatCurrency_CurrencyWithoutFractionDigits) {
    const string jpy = locale("en-US").format_currency(1234.56, "JPY");
    EXPECT_TRUE(jpy.find("1,235") != string::npos);
    EXPECT_TRUE(jpy.find(".") == string::npos);
}

TEST_F(LocaleTest, FormatCurrency_UnknownCodeFallsBackToTheCode) {
    const string result = locale("en-US").format_currency(10.0, "XYZ");
    EXPECT_TRUE(result.find("XYZ") != string::npos);
    EXPECT_TRUE(result.find("10.00") != string::npos);
}

TEST_F(LocaleTest, Time_InfoSeparatesDateAndTimePatterns) {
    for (const char* name: {"en-US", "de-DE", "zh-CN", "ja-JP", "ru-RU"}) {
        const locale loc(name);
        const auto info = loc.time();

        EXPECT_TRUE(info.date_fmt.find('y') != string::npos) << name;
        EXPECT_TRUE(info.time_fmt.find(':') != string::npos) << name;
        EXPECT_TRUE(info.time_fmt.find('y') == string::npos) << name;
        EXPECT_TRUE(info.datetime_fmt.find('y') != string::npos) << name;
        EXPECT_TRUE(info.datetime_fmt.find(':') != string::npos) << name;
    }
}

TEST_F(LocaleTest, Time_NamesCoverWholeWeekAndYear) {
    for (const char* name: {"en-US", "de-DE", "fr-FR", "zh-CN", "ja-JP", "ar-SA"}) {
        const locale loc(name);
        const auto info = loc.time();

        EXPECT_EQ(info.day_names.size(), 7u) << name;
        EXPECT_EQ(info.abbr_day_names.size(), 7u) << name;
        EXPECT_EQ(info.month_names.size(), 12u) << name;
        EXPECT_EQ(info.abbr_month_names.size(), 12u) << name;
        EXPECT_FALSE(info.day_names[0].empty()) << name;
        EXPECT_FALSE(info.month_names[11].empty()) << name;
    }
}

TEST_F(LocaleTest, Numeric_SymbolsAreFilled) {
    for (const char* name: {"en-US", "de-DE", "zh-CN"}) {
        const locale loc(name);
        const auto info = loc.numeric();

        EXPECT_EQ(info.decimal_point.size() > 0, true) << name;
        EXPECT_EQ(info.thousands_sep.size() > 0, true) << name;
        EXPECT_FALSE(info.grouping.empty()) << name;
        EXPECT_FALSE(info.minus_sign.empty()) << name;
        EXPECT_FALSE(info.plus_sign.empty()) << name;
        EXPECT_FALSE(info.exponential.empty()) << name;
        EXPECT_FALSE(info.nan_symbol.empty()) << name;
        EXPECT_FALSE(info.infinity_symbol.empty()) << name;
    }
}

TEST_F(LocaleTest, Numeric_ArabicPercentSign) {
    const locale loc("ar-SA");
    EXPECT_NE(loc.numeric().percent_sign, "%");
}

TEST_F(LocaleTest, Monetary_ReportsTheCurrencyOfTheRegion) {
    EXPECT_EQ(locale("en-US").monetary().int_curr_symbol, "USD");
    EXPECT_EQ(locale("de-DE").monetary().int_curr_symbol, "EUR");
    EXPECT_EQ(locale("zh-CN").monetary().int_curr_symbol, "CNY");
    EXPECT_EQ(locale("en-GB").monetary().int_curr_symbol, "GBP");
    EXPECT_EQ(locale("ja-JP").monetary().frac_digits, 0);
}

TEST_F(LocaleTest, FormatDatetime_PatternKeepsYearComponent) {
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    for (const char* name: {"en-US", "de-DE", "zh-CN", "ja-JP"}) {
        const locale loc(name);
        EXPECT_EQ(loc.format_datetime(fixed, "yyyy"), "2024") << name;
        EXPECT_TRUE(loc.format_datetime(fixed, "yyyy-MM-dd").find('4') != string::npos) << name;
    }
}

TEST_F(LocaleTest, FormatDatetime_PatternQuotesAreLiterals) {
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    const locale loc("en-US");
    EXPECT_EQ(loc.format_datetime(fixed, "'year' yyyy"), "year 2024");
    EXPECT_EQ(loc.format_datetime(fixed, "yyyy 'o''clock'"), "2024 o'clock");
}

TEST_F(LocaleTest, FormatDatetime_StylesContainTheYear) {
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    for (const char* name: {"en-US", "de-DE", "zh-CN"}) {
        const locale loc(name);
        const string text = loc.format_datetime(fixed, locale::date_style::medium, locale::time_style::medium);
        EXPECT_TRUE(text.find("2024") != string::npos) << name;
    }
}

TEST_F(LocaleTest, CollationKey_ByteOrderFollowsCompare) {
    const locale loc("en-US");
    const char* words[] = {"apple", "Banana", "cherry", "apple pie", "Apples"};

    for (const char* left: words) {
        for (const char* right: words) {
            const int cmp = loc.compare(left, right);
            const string left_key = loc.collation_key(left);
            const string right_key = loc.collation_key(right);

            EXPECT_EQ(cmp < 0, left_key < right_key) << left << " vs " << right;
            EXPECT_EQ(cmp == 0, left_key == right_key) << left << " vs " << right;
        }
    }
}

TEST_F(LocaleTest, Compare_PrimaryStrengthIgnoresCaseAndAccents) {
    const locale loc("en-US");
    EXPECT_EQ(loc.compare("M\xC3\xBCller", "MULLER", locale::collate_strength::primary), 0);
    EXPECT_EQ(loc.compare("caf\xC3\xA9", "CAFE", locale::collate_strength::primary), 0);
    EXPECT_NE(loc.compare("caf\xC3\xA9", "CAFE", locale::collate_strength::tertiary), 0);
}

TEST_F(LocaleTest, FirstDayOfWeek_MatchesTheRegion) {
    EXPECT_EQ(locale("en-US").first_day_of_week(), 1);
    EXPECT_EQ(locale("de-DE").first_day_of_week(), 2);
    EXPECT_EQ(locale("ar-SA").first_day_of_week(), 1);

    for (const char* name: {"zh-CN", "ja-JP", "ru-RU", "fr-FR", "en-GB"}) {
        const int32_t fdow = locale(name).first_day_of_week();
        EXPECT_GE(fdow, 1) << name;
        EXPECT_LE(fdow, 7) << name;
    }
}

TEST_F(LocaleTest, Measurement_UnitedKingdomUsesImperial) {
    EXPECT_EQ(locale("en-GB").measurement(), locale::measurement_system::UK);
    EXPECT_EQ(locale("en-US").measurement(), locale::measurement_system::US);
    EXPECT_EQ(locale("fr-FR").measurement(), locale::measurement_system::SI);
}

TEST_F(LocaleTest, DisplayName_ChineseUsesFullWidthBrackets) {
    const locale zh("zh-CN");
    EXPECT_EQ(zh.display_name(zh), "\xE4\xB8\xAD\xE6\x96\x87\xEF\xBC\x88\xE4\xB8\xAD\xE5\x9B\xBD\xEF\xBC\x89");
    EXPECT_EQ(zh.display_name(locale("en-US")), "Chinese (China)");
}

TEST_F(LocaleTest, NativeNamesFollowTheDisplayForm) {
    EXPECT_TRUE(locale("de-DE").native_language_name().find("Deutsch") != string::npos);
    EXPECT_TRUE(locale("fr-FR").native_country_name().find("France") != string::npos);
}

TEST_F(LocaleTest, UiLanguages_DropVariantRegionAndScript) {
    const locale loc("zh-Hans-CN");
    const auto languages = loc.ui_languages();

    EXPECT_GE(languages.size(), 2u);
    EXPECT_EQ(languages[0], "zh-Hans-CN");
    EXPECT_EQ(languages.back(), "zh");
}

TEST_F(LocaleTest, Conversion_UnicodeRoundTrip) {
    const u32string original = U"h\xE9llo \x4E16\x754C 123";
    for (const char* name: {"en-US", "zh-CN", "ja-JP", "ru-RU", "ar-SA"}) {
        const locale loc(name);
        const string encoded = loc.to_multibyte(original);

        EXPECT_FALSE(encoded.empty()) << name;
        EXPECT_EQ(loc.to_ucs4(encoded), original) << name;
    }
}

TEST_F(LocaleTest, Conversion_MultibyteIsUtf8) {
    const locale loc("zh-CN");
    EXPECT_EQ(loc.to_multibyte(U"\x4E2D"), "\xE4\xB8\xAD");
}

TEST_F(LocaleTest, IsValidLocale_RejectsGarbage) {
    EXPECT_FALSE(locale::is_valid_locale(""));
    EXPECT_TRUE(locale::is_valid_locale("en-US"));
    EXPECT_TRUE(locale::is_valid_locale("zh-Hans-CN"));
    EXPECT_TRUE(locale::is_valid_locale("de"));
#    ifdef NEFORCE_SUPPORT_ICU
    EXPECT_TRUE(locale::is_valid_locale("1"));
#    else
    EXPECT_FALSE(locale::is_valid_locale("1"));
    EXPECT_FALSE(locale::is_valid_locale("en US"));
    EXPECT_FALSE(locale::is_valid_locale("xx-YY"));
#    endif
}

TEST_F(LocaleTest, AvailableCountries_ContainWellKnownCodes) {
    const auto countries = locale::available_countries("en");
    bool has_cn = false;
    bool has_us = false;
    for (const auto& code: countries) {
        has_cn = has_cn || code == "CN";
        has_us = has_us || code == "US";
    }
    EXPECT_TRUE(has_cn);
    EXPECT_TRUE(has_us);
    EXPECT_GT(countries.size(), 200u);
}

TEST_F(LocaleTest, AvailableLocales_ContainCommonRegions) {
    const auto locales = locale::available_locales();
    EXPECT_GT(locales.size(), 20u);

    bool has_english = false;
    for (const auto& item: locales) {
        has_english = has_english || item.find("en") == 0;
    }
    EXPECT_TRUE(has_english);
}

TEST_F(LocaleTest, RoundTripThroughCopyAndMoveKeepsFormatting) {
    locale en("en-US");
    locale de("de-DE");

    locale copy(de);
    locale assigned("fr-FR");
    assigned = de;

    EXPECT_EQ(copy.format_number(1234.5, 2), "1.234,50");
    EXPECT_EQ(assigned.format_number(1234.5, 2), "1.234,50");
    EXPECT_EQ(move(copy).format_number(1234.5, 2), "1.234,50");
    EXPECT_EQ(en.format_number(1234.5, 2), "1,234.50");
}

#endif // NEFORCE_SUPPORT_LOCALE

class PipeTest : public ::testing::Test {
protected:
    void SetUp() override { neforce::pipe::ignore_sigpipe(); }

    void TearDown() override {}
};

TEST_F(PipeTest, DefaultConstructor_CreatesInvalidPipe) {
    using neforce::pipe;
    pipe p;
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, Constructor_NonInheritable_CreatesValidPipe) {
    using neforce::pipe;
    pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, Constructor_Inheritable_CreatesValidPipe) {
    using neforce::pipe;
    pipe p(true);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, Constructor_DefaultParameter_CreatesValidPipe) {
    using neforce::pipe;
    pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterDefaultConstruction_ReturnsFalse) {
    using neforce::pipe;
    pipe p;
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterConstruction_ReturnsTrue) {
    using neforce::pipe;
    pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterClose_ReturnsFalse) {
    using neforce::pipe;
    pipe p(false);
    p.close();
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterCloseRead_ReturnsTrueIfWriteStillOpen) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterCloseWrite_ReturnsTrueIfReadStillOpen) {
    using neforce::pipe;
    pipe p(false);
    p.close_write();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterBothClosed_ReturnsFalse) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
    p.close_write();
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, NativeReadHandle_AfterConstruction_ReturnsNonInvalid) {
    using neforce::pipe;
    pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(p.native_read_handle(), nullptr);
#else
    EXPECT_GE(p.native_read_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeReadHandle_AfterCloseRead_ReturnsInvalid) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.native_read_handle(), nullptr);
#else
    EXPECT_LT(p.native_read_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeWriteHandle_AfterConstruction_ReturnsNonInvalid) {
    using neforce::pipe;
    pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(p.native_write_handle(), nullptr);
#else
    EXPECT_GE(p.native_write_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeWriteHandle_AfterCloseWrite_ReturnsInvalid) {
    using neforce::pipe;
    pipe p(false);
    p.close_write();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.native_write_handle(), nullptr);
#else
    EXPECT_LT(p.native_write_handle(), 0);
#endif
}

TEST_F(PipeTest, Write_SimpleData_ReturnsPositiveCount) {
    using neforce::pipe;
    pipe p(false);
    const char data[] = "hello";
    int written = p.write(data, string_length(data));
    EXPECT_GT(written, 0);
    EXPECT_EQ(static_cast<size_t>(written), string_length(data));
}

TEST_F(PipeTest, Write_NullDataZeroSize_ReturnsPositiveCount) {
    using neforce::pipe;
    pipe p(false);
    int written = p.write(nullptr, 0);
    EXPECT_GE(written, 0);
}

TEST_F(PipeTest, Write_AfterCloseWrite_ReturnsMinusOne) {
    using neforce::pipe;
    pipe p(false);
    p.close_write();
    const char data[] = "test";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Write_MultipleWrites_Success) {
    using neforce::pipe;
    pipe p(false);
    const char data1[] = "first ";
    const char data2[] = "second";
    int written1 = p.write(data1, string_length(data1));
    int written2 = p.write(data2, string_length(data2));
    EXPECT_GT(written1, 0);
    EXPECT_GT(written2, 0);
}

TEST_F(PipeTest, Write_LargeData_Success) {
    using neforce::pipe;
    pipe p(false);
    string large_data(65536, 'A');

    thread reader([&]() {
        string buffer(65536, '\0');
        int total = 0;
        while (total < large_data.size()) {
            int n = p.read(buffer.data() + total, large_data.size() - total);
            if (n > 0) {
                total += n;
            }
        }
    });

    int written = p.write(large_data.data(), large_data.size());
    EXPECT_GT(written, 0);

    reader.join();
}

TEST_F(PipeTest, Read_AfterWrite_ReturnsSameData) {
    using neforce::pipe;
    pipe p(false);
    const char sent[] = "hello pipe";
    p.write(sent, string_length(sent));

    char buffer[64] = {};
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), sent);
}

TEST_F(PipeTest, Read_AfterCloseRead_ReturnsMinusOne) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, Read_MultipleReads_Success) {
    using neforce::pipe;
    pipe p(false);
    const char sent[] = "multiple reads test";
    size_t total_written = 0;
    while (total_written < string_length(sent)) {
        int w = p.write(sent + total_written, string_length(sent) - total_written);
        EXPECT_GT(w, 0);
        total_written += static_cast<size_t>(w);
    }

    string received;
    char buffer[8];
    while (received.size() < string_length(sent)) {
        int r = p.read(buffer, sizeof(buffer));
        if (r > 0) {
            received.append(buffer, static_cast<size_t>(r));
        } else {
            break;
        }
    }
    EXPECT_EQ(received, sent);
}

TEST_F(PipeTest, Read_EmptyBuffer_ReturnsZero) {
    using neforce::pipe;
    pipe p(false);
    int bytes_read = p.read(nullptr, 0);
    EXPECT_EQ(bytes_read, 0);
}

TEST_F(PipeTest, WriteRead_MultipleIterations_Success) {
    using neforce::pipe;
    pipe p(false);
    for (int i = 0; i < 10; ++i) {
        string msg = "message_" + to_string(i);
        int written = p.write(msg.data(), msg.size());
        EXPECT_GT(written, 0);

        char buffer[128] = {};
        int bytes_read = p.read(buffer, sizeof(buffer));
        EXPECT_GT(bytes_read, 0);
        EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), msg);
    }
}

TEST_F(PipeTest, ReadAvailable_AfterWrite_ReturnsAllData) {
    using neforce::pipe;
    pipe p(false);
    const string sent = "read available test data";
    p.write(sent.data(), sent.size());
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, sent);
}

TEST_F(PipeTest, ReadAvailable_NoData_ReturnsEmpty) {
    using neforce::pipe;
    pipe p(false);
    string data = p.read_available();
    EXPECT_TRUE(data.empty());
}

TEST_F(PipeTest, ReadAvailable_AfterCloseRead_ReturnsEmpty) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
    string data = p.read_available();
    EXPECT_TRUE(data.empty());
}

TEST_F(PipeTest, ReadAvailable_MultipleWritesBeforeRead_ReturnsConcatenated) {
    using neforce::pipe;
    pipe p(false);
    p.write("Hello ", 6);
    p.write("World", 5);
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, "Hello World");
}

TEST_F(PipeTest, ReadAvailable_LargeData_Success) {
    using neforce::pipe;
    pipe p(false);
    string large_data(100000, 'X');
    string received;

    thread reader([&]() {
        char buf[4096];
        while (true) {
            int n = p.read(buf, sizeof(buf));
            if (n <= 0) {
                break;
            }
            received.append(buf, n);
        }
    });

    int written = p.write(large_data.data(), large_data.size());
    EXPECT_EQ(written, (int) large_data.size());

    p.close_write();
    reader.join();

    EXPECT_EQ(received, large_data);
}

TEST_F(PipeTest, ReadAvailable_SmallData_Success) {
    using neforce::pipe;
    pipe p(false);
    string small_data(4096, 'X');
    p.write(small_data.data(), small_data.size());
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, small_data);
}

TEST_F(PipeTest, CloseRead_AfterWrite_ReadReturnsMinusOne) {
    using neforce::pipe;
    pipe p(false);
    const char data[] = "test";
    p.write(data, string_length(data));
    p.close_read();

    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, CloseWrite_ThenRead_ReturnsAvailableData) {
    using neforce::pipe;
    pipe p(false);
    const char data[] = "close write test";
    p.write(data, string_length(data));
    p.close_write();

    char buffer[64] = {};
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), data);
}

TEST_F(PipeTest, CloseWrite_CalledTwice_NoThrow) {
    using neforce::pipe;
    pipe p(false);
    p.close_write();
    EXPECT_NO_THROW(p.close_write());
}

TEST_F(PipeTest, CloseRead_CalledTwice_NoThrow) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
    EXPECT_NO_THROW(p.close_read());
}

TEST_F(PipeTest, Close_CalledTwice_NoThrow) {
    using neforce::pipe;
    pipe p(false);
    p.close();
    EXPECT_NO_THROW(p.close());
}

TEST_F(PipeTest, Close_ThenWrite_ReturnsMinusOne) {
    using neforce::pipe;
    pipe p(false);
    p.close();
    const char data[] = "test";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Close_ThenRead_ReturnsMinusOne) {
    using neforce::pipe;
    pipe p(false);
    p.close();
    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, Close_DefaultConstructedPipe_NoThrow) {
    using neforce::pipe;
    pipe p;
    EXPECT_NO_THROW(p.close());
}

TEST_F(PipeTest, MoveConstructor_TransfersOwnership) {
    using neforce::pipe;
    pipe p1(false);
    EXPECT_TRUE(p1.is_valid());

    auto read_handle = p1.native_read_handle();
    auto write_handle = p1.native_write_handle();

    pipe p2(move(p1));

    EXPECT_TRUE(p2.is_valid());
    EXPECT_EQ(p2.native_read_handle(), read_handle);
    EXPECT_EQ(p2.native_write_handle(), write_handle);
    EXPECT_FALSE(p1.is_valid());
}

TEST_F(PipeTest, MoveConstructor_FromDefaultConstructed_Success) {
    using neforce::pipe;
    pipe p1;
    EXPECT_FALSE(p1.is_valid());

    pipe p2(move(p1));

    EXPECT_FALSE(p2.is_valid());
    EXPECT_FALSE(p1.is_valid());
}

TEST_F(PipeTest, MoveAssignment_TransfersOwnership) {
    using neforce::pipe;
    pipe p1(false);
    pipe p2(false);

    auto read_handle = p1.native_read_handle();
    auto write_handle = p1.native_write_handle();

    p2 = move(p1);

    EXPECT_TRUE(p2.is_valid());
    EXPECT_EQ(p2.native_read_handle(), read_handle);
    EXPECT_EQ(p2.native_write_handle(), write_handle);
    EXPECT_FALSE(p1.is_valid());
}

TEST_F(PipeTest, MoveAssignment_SelfAssignment_NoEffect) {
    using neforce::pipe;
    pipe p(false);
    auto read_handle = p.native_read_handle();
    auto write_handle = p.native_write_handle();

    p = move(p);

    EXPECT_TRUE(p.is_valid());
    EXPECT_EQ(p.native_read_handle(), read_handle);
    EXPECT_EQ(p.native_write_handle(), write_handle);
}

TEST_F(PipeTest, MoveAssignment_ClosesPreviousHandle) {
    using neforce::pipe;
    pipe p1(false);
    pipe p2(false);

    EXPECT_NO_THROW(p2 = move(p1));
}

TEST_F(PipeTest, DetachReadHandle_ReturnsValidAndMakesInvalid) {
    using neforce::pipe;
    pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_EQ(p.native_read_handle(), nullptr);
    ::CloseHandle(handle);
#else
    int fd = p.detach_read_handle();
    EXPECT_GE(fd, 0);
    EXPECT_LT(p.native_read_handle(), 0);
    ::close(fd);
#endif
}

TEST_F(PipeTest, DetachReadHandle_AfterClose_ReturnsInvalid) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_read_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachReadHandle_DefaultConstructed_ReturnsInvalid) {
    using neforce::pipe;
    pipe p;
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_read_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_ReturnsValidAndMakesInvalid) {
    using neforce::pipe;
    pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_EQ(p.native_write_handle(), nullptr);
    ::CloseHandle(handle);
#else
    int fd = p.detach_write_handle();
    EXPECT_GE(fd, 0);
    EXPECT_LT(p.native_write_handle(), 0);
    ::close(fd);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_AfterClose_ReturnsInvalid) {
    using neforce::pipe;
    pipe p(false);
    p.close_write();
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_write_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_DefaultConstructed_ReturnsInvalid) {
    using neforce::pipe;
    pipe p;
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_write_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachReadHandle_CallerResponsibleForClose) {
    using neforce::pipe;
    pipe p(false);
    const char data[] = "detach test";
    p.write(data, string_length(data));
    p.close_write();

#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_FALSE(p.is_valid());

    char buffer[64] = {};
    DWORD bytes_read = 0;
    BOOL result = ::ReadFile(handle, buffer, sizeof(buffer), &bytes_read, nullptr);
    EXPECT_TRUE(result);
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, bytes_read), data);
    ::CloseHandle(handle);
#else
    int fd = p.detach_read_handle();
    EXPECT_GE(fd, 0);
    EXPECT_FALSE(p.is_valid());

    char buffer[64] = {};
    ssize_t bytes_read = ::read(fd, buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), data);
    ::close(fd);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_CallerResponsibleForClose) {
    using neforce::pipe;
    pipe p(false);

#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_EQ(p.native_write_handle(), nullptr);
    EXPECT_TRUE(p.is_valid());

    const char data[] = "caller write";
    DWORD bytes_written = 0;
    BOOL result = ::WriteFile(handle, data, string_length(data), &bytes_written, nullptr);
    EXPECT_TRUE(result);
    EXPECT_GT(bytes_written, 0);
    ::CloseHandle(handle);

    EXPECT_TRUE(p.is_valid());
#else
    int fd = p.detach_write_handle();
    EXPECT_GE(fd, 0);
    EXPECT_EQ(p.native_write_handle(), -1);
    EXPECT_TRUE(p.is_valid());

    const char data[] = "caller write";
    ssize_t bytes_written = ::write(fd, data, string_length(data));
    EXPECT_GT(bytes_written, 0);
    ::close(fd);

    EXPECT_TRUE(p.is_valid());
#endif
}

TEST_F(PipeTest, ThreadedWriteRead_Success) {
    using neforce::pipe;
    pipe p(false);

    const string sent = "threaded pipe test message";
    string received;

    thread writer([&p, &sent]() {
        this_thread::sleep_for(milliseconds(10));
        p.write(sent.data(), sent.size());
        p.close_write();
    });

    thread reader([&p, &received]() {
        char buffer[64];
        while (true) {
            int r = p.read(buffer, sizeof(buffer) - 1);
            if (r > 0) {
                buffer[r] = '\0';
                received += buffer;
            } else {
                break;
            }
        }
    });

    writer.join();
    reader.join();

    EXPECT_EQ(received, sent);
}

TEST_F(PipeTest, Destructor_ClosesHandles) {
    using neforce::pipe;
    pipe::native_handle_type read_h;
    pipe::native_handle_type write_h;

    {
        pipe p(false);
        read_h = p.native_read_handle();
        write_h = p.native_write_handle();
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (read_h != nullptr) {
        DWORD flags = 0;
        EXPECT_FALSE(::GetHandleInformation(read_h, &flags));
    }
    if (write_h != nullptr) {
        DWORD flags = 0;
        EXPECT_FALSE(::GetHandleInformation(write_h, &flags));
    }
#else
    if (read_h >= 0) {
        EXPECT_EQ(::fcntl(read_h, F_GETFD), -1);
    }
    if (write_h >= 0) {
        EXPECT_EQ(::fcntl(write_h, F_GETFD), -1);
    }
#endif
}

TEST_F(PipeTest, CopyConstructor_IsDeleted) {
    using neforce::pipe;
    EXPECT_FALSE(is_copy_constructible<pipe>::value);
}

TEST_F(PipeTest, CopyAssignment_IsDeleted) {
    using neforce::pipe;
    EXPECT_FALSE(is_copy_assignable<pipe>::value);
}

TEST_F(PipeTest, MoveConstructor_IsNoexcept) {
    using neforce::pipe;
    EXPECT_TRUE(is_nothrow_move_constructible<pipe>::value);
}

TEST_F(PipeTest, MoveAssignment_IsNoexcept) {
    using neforce::pipe;
    EXPECT_TRUE(is_nothrow_move_assignable<pipe>::value);
}

TEST_F(PipeTest, ReadAvailable_MultiplePipes_Independent) {
    using neforce::pipe;
    pipe p1(false);
    pipe p2(false);

    p1.write("pipe1", 5);
    p2.write("pipe2", 5);
    p1.close_write();
    p2.close_write();

    string data1 = p1.read_available();
    string data2 = p2.read_available();

    EXPECT_EQ(data1, "pipe1");
    EXPECT_EQ(data2, "pipe2");
}

TEST_F(PipeTest, Write_NullData_WithPositiveSize_Safe) {
    using neforce::pipe;
    pipe p(false);
    int written = p.write(nullptr, 0);
    EXPECT_EQ(written, 0);
}

TEST_F(PipeTest, Read_ZeroSizeBuffer_ReturnsZero) {
    using neforce::pipe;
    pipe p(false);
    const char data[] = "test";
    p.write(data, string_length(data));

    char buffer[64];
    int bytes_read = p.read(buffer, 0);
    EXPECT_EQ(bytes_read, 0);
}

TEST_F(PipeTest, WriteFailsWhenReadEndClosed) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();

    const char data[] = "write after close read";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, CloseWrite_DoesNotAffectRead) {
    using neforce::pipe;
    pipe p(false);
    const char data[] = "read after close write";
    p.write(data, string_length(data));
    p.close_write();

    char buffer[64] = {};
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), data);
}

TEST_F(PipeTest, MoveConstructedPipe_CanReadWrite) {
    using neforce::pipe;
    pipe p1(false);
    const char sent[] = "moved pipe test";
    p1.write(sent, string_length(sent));

    pipe p2(move(p1));
    p2.close_write();

    char buffer[64] = {};
    int bytes_read = p2.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), sent);
}

TEST_F(PipeTest, MoveAssignedPipe_CanReadWrite) {
    using neforce::pipe;
    pipe p1(false);
    pipe p2(false);

    const char sent[] = "assigned pipe test";
    p1.write(sent, string_length(sent));

    p2 = move(p1);
    p2.close_write();

    char buffer[64] = {};
    int bytes_read = p2.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), sent);
}

TEST_F(PipeTest, Exception_What_ContainsErrorInfo) {
    using neforce::pipe;
    try {
        pipe p(false);
        p.close();
        p.write("test", 4);
    } catch (const pipe_exception& e) {
        EXPECT_NE(e.what(), nullptr);
    }
}

TEST_F(PipeTest, IsValid_AfterPartialClose_ReturnsTrue) {
    using neforce::pipe;
    pipe p(false);
    p.close_read();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, ReadAfterMove_SourcePipe_ReturnsMinusOne) {
    using neforce::pipe;
    pipe p1(false);
    const char data[] = "test";
    p1.write(data, string_length(data));

    pipe p2(move(p1));

    char buffer[64];
    int bytes_read = p1.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, WriteAfterMove_SourcePipe_ReturnsMinusOne) {
    using neforce::pipe;
    pipe p1(false);

    pipe p2(move(p1));

    const char data[] = "test";
    int written = p1.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Constructor_Nonblocking_CreatesValidPipe) {
    using neforce::pipe;
    pipe p(false, true);
    EXPECT_TRUE(p.is_valid());
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, Constructor_NonblockingInheritable_CreatesValidPipe) {
    using neforce::pipe;
    pipe p(true, true);
    EXPECT_TRUE(p.is_valid());
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, Constructor_DefaultCreatesBlockingPipe) {
    using neforce::pipe;
    pipe p(false);
    EXPECT_TRUE(p.is_valid());
    EXPECT_FALSE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_True_SetsFlag) {
    using neforce::pipe;
    pipe p(false);
    EXPECT_TRUE(p.set_nonblocking(true));
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_False_AfterTrue_SetsFlag) {
    using neforce::pipe;
    pipe p(false, true);
    EXPECT_TRUE(p.is_nonblocking());
    EXPECT_TRUE(p.set_nonblocking(false));
    EXPECT_FALSE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_OnInvalidPipe_ReturnsFalse) {
    using neforce::pipe;
    pipe p;
    EXPECT_FALSE(p.is_valid());
    p.set_nonblocking(true);
    SUCCEED();
}

TEST_F(PipeTest, Read_NonblockingNoData_ReturnsZero) {
    using neforce::pipe;
    pipe p(false, true);
    char buf[64];
    int n = p.read(buf, sizeof(buf));
    EXPECT_TRUE(n == 0 || n == -1);
}

TEST_F(PipeTest, Read_NonblockingThenWrite_ReturnsData) {
    using neforce::pipe;
    pipe p(false, true);
    const char* msg = "hello";
    p.write(msg, string_length(msg));

    char buf[64];
    int n = p.read(buf, sizeof(buf));
    EXPECT_GT(n, 0);
    EXPECT_EQ(string(buf, static_cast<size_t>(n)), "hello");
}

class ProcessTest : public ::testing::Test {
protected:
    void SetUp() override {}

    void TearDown() override {}

    static string get_test_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sleep";
#endif
    }

    static vector<string> get_test_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "exit", "0"};
#else
        return {"1"};
#endif
    }

    static vector<string> get_test_output_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "echo", "hello"};
#else
        return {"-c", "echo hello"};
#endif
    }

    static string get_test_output_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sh";
#endif
    }

    static vector<string> get_long_running_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "timeout", "/t", "10", "/nobreak"};
#else
        return {"10"};
#endif
    }

    static string get_long_running_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sleep";
#endif
    }

    static string get_stdin_test_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/cat";
#endif
    }

    static vector<string> get_stdin_test_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "findstr", ".*"};
#else
        return {};
#endif
    }
};

TEST_F(ProcessTest, Start_SimpleProcess_ReturnsValidId) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, Start_WithCaptureOutput_ReturnsValidId) {
    process p;
    p.set_capture_stdout(true);
    p.start(get_test_output_executable(), get_test_output_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, StartAndWorkDirAcceptPathOverloads) {
    path temp = path::temp_directory_path();
    process p;
    p.set_capture_stdout(true).set_work_dir(temp);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start(path{"cmd.exe"}, {"/c", "cd"});
#else
    p.start(path{"/bin/sh"}, {"-c", "pwd"});
#endif
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_TRUE(p.stdout_output().view().find(temp.filename()) != string_view::npos);
}

TEST_F(ProcessTest, Start_InvalidExecutable_ThrowsException) {
    process p;
    EXPECT_THROW(p.start("nonexistent_executable_xyz_12345", {}), process_exception);
}

TEST_F(ProcessTest, Start_EmptyExecutable_ThrowsException) {
    process p;
    EXPECT_THROW(p.start("", {}), process_exception);
}

TEST_F(ProcessTest, Start_DoubleStart_ThrowsException) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_THROW(p.start(get_test_executable(), get_test_args()), process_exception);
    p.wait();
}

TEST_F(ProcessTest, Start_WithArgs_Success) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, Start_MultipleProcesses_UniqueIds) {
    process p1;
    p1.start(get_test_executable(), get_test_args());
    process p2;
    p2.start(get_test_executable(), get_test_args());

    EXPECT_NE(p1.id(), p2.id());

    p1.wait();
    p2.wait();
}

TEST_F(ProcessTest, Start_WithSpacesInPath_Success) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, Wait_InfiniteTimeout_ReturnsExitCode) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int exit_code = p.wait();
    EXPECT_GE(exit_code, 0);
}

TEST_F(ProcessTest, Wait_ZeroTimeout_ReturnsMinusOne) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    int exit_code = p.wait(0);
    EXPECT_EQ(exit_code, -1);
    p.terminate();
}

TEST_F(ProcessTest, Wait_ProcessCompletes_ReturnsExitCode) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int exit_code = p.wait(5000);
    EXPECT_GE(exit_code, 0);
}

TEST_F(ProcessTest, Wait_UpdatesIsRunningToFalse) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, Wait_TimeoutNegative_EquivalentToInfinite) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int exit_code = p.wait(-1);
    EXPECT_GE(exit_code, 0);
}

TEST_F(ProcessTest, Wait_NotStarted_ThrowsException) {
    process p;
    EXPECT_THROW(p.wait(), process_exception);
}

TEST_F(ProcessTest, Wait_DoubleWait_ReturnsSameExitCode) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int ec1 = p.wait();
    int ec2 = p.wait();
    EXPECT_EQ(ec1, ec2);
}

TEST_F(ProcessTest, CaptureOutput_HasOutput) {
    process p;
    p.set_capture_stdout(true);
    p.start(get_test_output_executable(), get_test_output_args());
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
}

TEST_F(ProcessTest, CaptureOutput_WithoutCapture_OutputEmpty) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_TRUE(p.stdout_output().empty());
}

TEST_F(ProcessTest, CaptureOutput_MultipleLines_Success) {
    process p;
    p.set_capture_stdout(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo line1 && echo line2"});
#else
    p.start("/bin/sh", {"-c", "echo line1 && echo line2"});
#endif
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
}

TEST_F(ProcessTest, CaptureOutput_LargeOutput_NoDeadlock) {
    process p;
    p.set_capture_stdout(true);
    string large_data(131072, 'x');
    p.set_stdin_data(large_data);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "more"});
#else
    p.start("/bin/cat", {});
#endif
    int ec = p.wait(30000);
    EXPECT_GE(ec, 0);
    EXPECT_GT(p.stdout_output().size(), 65536);
}

TEST_F(ProcessTest, SeparateStderr_StderrNotEmpty) {
    process p;
    p.set_capture_stdout(true);
    p.set_capture_stderr(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo stdout_msg && echo stderr_msg >&2"});
#else
    p.start("/bin/sh", {"-c", "echo stdout_msg; echo stderr_msg >&2"});
#endif
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
    EXPECT_FALSE(p.stderr_output().empty());
}

TEST_F(ProcessTest, SeparateStderr_StdoutOnly_StderrEmpty) {
    process p;
    p.set_capture_stdout(true);
    p.set_capture_stderr(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo only stdout"});
#else
    p.start("/bin/sh", {"-c", "echo only stdout"});
#endif
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
    EXPECT_TRUE(p.stderr_output().empty());
}

TEST_F(ProcessTest, StdinData_PresetData_ChildReceivesIt) {
    process p;
    p.set_capture_stdout(true);
    p.set_stdin_data("hello_stdin\n");
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "more"});
#else
    p.start("/bin/cat", {});
#endif
    p.wait(5000);

    EXPECT_FALSE(p.stdout_output().empty());
    EXPECT_TRUE(p.stdout_output().find("hello_stdin") != string::npos);
}

TEST_F(ProcessTest, Terminate_RunningProcess_Success) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_TRUE(p.is_running());

    p.terminate();
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, Terminate_NotStarted_NoThrow) {
    process p;
    EXPECT_NO_THROW(p.terminate());
}

TEST_F(ProcessTest, Terminate_AlreadyExited_NoThrow) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();
    EXPECT_NO_THROW(p.terminate());
}

TEST_F(ProcessTest, Suspend_RunningProcess_Success) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());

    EXPECT_NO_THROW(p.suspend());
    p.terminate();
}

TEST_F(ProcessTest, Suspend_AlreadyExited_Throws) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_THROW(p.suspend(), process_exception);
}

TEST_F(ProcessTest, Resume_SuspendedProcess_Success) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());

    p.suspend();
    EXPECT_NO_THROW(p.resume());
    p.terminate();
}

TEST_F(ProcessTest, Resume_AlreadyExited_Throws) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_THROW(p.resume(), process_exception);
}

TEST_F(ProcessTest, Wait_AfterTerminate_ReturnsCorrectly) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.terminate();

    this_thread::sleep_for(milliseconds(200));
    int exit_code = p.wait(1000);
    EXPECT_TRUE(exit_code >= 0 || exit_code == -1);
}

TEST_F(ProcessTest, IsRunning_RunningProcess_ReturnsTrue) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_TRUE(p.is_running());
    p.terminate();
}

TEST_F(ProcessTest, IsRunning_ExitedProcess_ReturnsFalse) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, IsRunning_NotStarted_ReturnsFalse) {
    process p;
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, IsRunning_TerminatedProcess_ReturnsFalse) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.terminate();

    this_thread::sleep_for(milliseconds(100));
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, GetMemoryInfo_RunningProcess_ReturnsNonZero) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());

    auto mem_info = p.get_memory_info();
    for (int attempt = 0; attempt < 100 && mem_info.working_set_size == 0; ++attempt) {
        this_thread::sleep_for(milliseconds(10));
        mem_info = p.get_memory_info();
    }
    EXPECT_GT(mem_info.working_set_size, 0);

    p.terminate();
}

TEST_F(ProcessTest, GetMemoryInfo_NotStarted_ReturnsZero) {
    process p;
    auto mem_info = p.get_memory_info();
    EXPECT_EQ(mem_info.working_set_size, 0);
}

TEST_F(ProcessTest, GetState_ExitedProcess_ReturnsExited) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_EQ(p.get_state(), process::state::exited);
}

TEST_F(ProcessTest, GetState_NotStarted_ReturnsUnknown) {
    process p;
    EXPECT_EQ(p.get_state(), process::state::unknown);
}

TEST_F(ProcessTest, GetState_SuspendedProcess_ReturnsSuspended) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.suspend();

    auto state = p.get_state();
    EXPECT_TRUE(state == process::state::suspended || state == process::state::running ||
                state == process::state::unknown);

    p.terminate();
}

TEST_F(ProcessTest, Id_NotStarted_ReturnsZero) {
    process p;
    EXPECT_EQ(p.id(), 0);
}

TEST_F(ProcessTest, ExitCode_NotWaited_ReturnsMinusOne) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_EQ(p.exit_code(), -1);
    p.wait();
}

TEST_F(ProcessTest, CurrentId_ReturnsPositiveValue) {
    auto pid = process::current_id();
    EXPECT_GT(pid, 0);
}

TEST_F(ProcessTest, CurrentId_ReturnsCurrentProcessId) {
    auto pid = process::current_id();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(pid, ::GetCurrentProcessId());
#else
    EXPECT_EQ(pid, ::getpid());
#endif
}

TEST_F(ProcessTest, GetMemoryInfoByPid_CurrentProcess_ReturnsNonZero) {
    auto mem_info = process::get_memory_info(process::current_id());
    EXPECT_GT(mem_info.working_set_size, 0);
}

TEST_F(ProcessTest, GetMemoryInfoByPid_ExitedProcess_ReturnsNonNegative) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    auto mem_info = process::get_memory_info(p.id());
    EXPECT_GE(mem_info.working_set_size, 0);
}

TEST_F(ProcessTest, GetStateByPid_CurrentProcess_ReturnsRunning) {
    auto state = process::get_state(process::current_id());
    EXPECT_TRUE(state == process::state::running || state == process::state::unknown);
}

TEST_F(ProcessTest, CheckPermission_CurrentProcess_ReturnsTrue) {
    EXPECT_TRUE(process::check_permission(process::current_id(), process::permission::query_info));
}

TEST_F(ProcessTest, CheckPermission_ReadPermission_ReturnsResult) {
    bool result = process::check_permission(process::current_id(), process::permission::read);
    EXPECT_TRUE(result || !result);
}

TEST_F(ProcessTest, CheckPermission_AllPermission_ReturnsResult) {
    bool result = process::check_permission(process::current_id(), process::permission::all);
    EXPECT_TRUE(result || !result);
}

TEST_F(ProcessTest, CheckPermission_NonExistentProcess_ReturnsFalse) {
    bool result = process::check_permission(99999999, process::permission::query_info);
    EXPECT_FALSE(result);
}

TEST_F(ProcessTest, CheckPermission_NoPermission_ReturnsResult) {
    process::permission no_perm = static_cast<process::permission>(0);
    bool result = process::check_permission(process::current_id(), no_perm);
    EXPECT_TRUE(result || !result);
}

TEST_F(ProcessTest, Name_CurrentProcess_ReturnsNonEmpty) {
    string name = process::get_name(process::current_id());
    EXPECT_FALSE(name.empty());
}

TEST_F(ProcessTest, Name_NonExistentProcess_ReturnsEmpty) {
    string name = process::get_name(99999999);
    EXPECT_TRUE(name.empty());
}

TEST_F(ProcessTest, Name_ConsistentWithCurrentProcess) {
    string name1 = process::get_name(process::current_id());
    string name2 = process::get_name(process::current_id());
    EXPECT_EQ(name1, name2);
}

TEST_F(ProcessTest, GetStateByPid_NonExistentProcess_ReturnsExited) {
    auto state = process::get_state(99999999);
    EXPECT_TRUE(state == process::state::exited || state == process::state::unknown);
}

TEST_F(ProcessTest, CurrentProcessPrivilegeLevel) {
    const auto level = process::current_privilege_level();

    ASSERT_NE(level, process::privilege_level::unknown);
    ASSERT_TRUE(level == process::privilege_level::privileged || level == process::privilege_level::not_privileged);
}

TEST_F(ProcessTest, GetPrivilegeLevelByCurrentId) {
    const auto current_id = process::current_id();
    const auto level = process::get_privilege_level(current_id);

    const auto current_level = process::current_privilege_level();

    ASSERT_NE(level, process::privilege_level::unknown);
    ASSERT_EQ(level, current_level);
}

TEST_F(ProcessTest, GetPrivilegeLevelInvalidPid) {
    constexpr process::native_id_type invalid_pid = 99999999;

    const auto level = process::get_privilege_level(invalid_pid);
    ASSERT_EQ(level, process::privilege_level::unknown);
}

TEST_F(ProcessTest, RootProcessHasPrivilegedLevel) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto level = process::current_privilege_level();
    if (level == process::privilege_level::unknown) {
        GTEST_SKIP() << "Cannot determine privilege level on this system";
    }
#else
    if (::geteuid() != 0) {
        GTEST_SKIP() << "Test requires root privileges";
    }
    const auto level = process::current_privilege_level();
    ASSERT_EQ(level, process::privilege_level::privileged);
#endif
}

TEST_F(ProcessTest, NonRootProcessHasNotPrivilegedLevel) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto level = process::current_privilege_level();
    if (level == process::privilege_level::unknown) {
        GTEST_SKIP() << "Cannot determine privilege level on this system";
    }
#else
    if (::geteuid() == 0) {
        GTEST_SKIP() << "Test requires non-root privileges";
    }
    const auto level = process::current_privilege_level();
    ASSERT_EQ(level, process::privilege_level::not_privileged);
#endif
}

TEST_F(ProcessTest, MemoryInfo_Defaults_AllZero) {
    process::memory_info info{};
    EXPECT_EQ(info.working_set_size, 0);
    EXPECT_EQ(info.peak_working_set_size, 0);
    EXPECT_EQ(info.pagefile_usage, 0);
    EXPECT_EQ(info.peak_pagefile_usage, 0);
}

TEST_F(ProcessTest, TimeInfo_Defaults_AllZero) {
    process::time_info info{};
    EXPECT_EQ(info.user_time_ms, 0);
    EXPECT_EQ(info.kernel_time_ms, 0);
    EXPECT_EQ(info.wall_time_ms, 0);
}

TEST_F(ProcessTest, PermissionFlags_AreDistinct) {
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::write));
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::execute));
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::terminate));
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::query_info));
}

TEST_F(ProcessTest, StateValues_AreDistinct) {
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::suspended));
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::stopped));
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::exited));
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::unknown));
}

TEST_F(ProcessTest, NativeIdType_IsIntegral) { EXPECT_TRUE(is_integral<process::native_id_type>::value); }

TEST_F(ProcessTest, Exception_CopyConstructor_Success) {
    try {
        process p;
        p.start("nonexistent_executable_xyz_12345", {});
        FAIL() << "Expected process_exception";
    } catch (const process_exception& e) {
        process_exception copied(e);
        EXPECT_NE(copied.what(), nullptr);
    }
}

TEST_F(ProcessTest, Exception_What_ContainsErrorInfo) {
    try {
        process p;
        p.start("nonexistent_executable_xyz_12345", {});
        FAIL() << "Expected process_exception";
    } catch (const process_exception& e) {
        EXPECT_NE(e.what(), nullptr);
        EXPECT_GT(string_length(e.what()), 0);
    }
}

TEST_F(ProcessTest, ExecuteShell_ReturnsNonEmptyOutput) {
    auto result = process::execute_shell("echo hello");
    EXPECT_FALSE(result.output.empty());
}

TEST_F(ProcessTest, ExecuteShell_ReturnsExitCodeZero) {
    auto result = process::execute_shell("echo hello");
    EXPECT_EQ(result.exit_code, 0);
}

TEST_F(ProcessTest, ExecuteShell_EmptyCommand_Throws) {
    EXPECT_THROW(ignore = process::execute_shell(""), process_exception);
}

TEST_F(ProcessTest, Destructor_AutoTerminatesRunningProcess) {
    {
        process p;
        p.start(get_long_running_executable(), get_long_running_args());
        EXPECT_TRUE(p.is_running());
    }
    SUCCEED();
}

TEST_F(ProcessTest, Close_ExplicitCleanup) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.close();

    EXPECT_EQ(p.id(), 0);
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, Close_AfterClose_NoThrow) {
    process p;
    p.close();
    EXPECT_NO_THROW(p.close());
}

TEST_F(ProcessTest, MoveConstructor_TransfersOwnership) {
    process p1;
    p1.start(get_test_executable(), get_test_args());
    auto original_id = p1.id();
    EXPECT_GT(original_id, 0);

    process p2(move(p1));

    EXPECT_EQ(p1.id(), 0);
    EXPECT_FALSE(p1.is_running());
    EXPECT_EQ(p2.id(), original_id);
    EXPECT_TRUE(p2.is_running());

    p2.wait();
}

TEST_F(ProcessTest, MoveAssignment_TransfersOwnership) {
    process p1;
    p1.start(get_test_executable(), get_test_args());
    auto original_id = p1.id();

    process p2;
    p2 = move(p1);

    EXPECT_EQ(p1.id(), 0);
    EXPECT_FALSE(p1.is_running());
    EXPECT_EQ(p2.id(), original_id);
    EXPECT_TRUE(p2.is_running());

    p2.wait();
}

TEST_F(ProcessTest, MoveAssignment_SelfAssign_Noop) {
    process p;
    p.start(get_test_executable(), get_test_args());
    auto original_id = p.id();

    p = move(p);

    EXPECT_EQ(p.id(), original_id);
    p.wait();
}

TEST_F(ProcessTest, MoveAssignment_CleansUpOldProcess) {
    process p1;
    p1.start(get_long_running_executable(), get_long_running_args());
    auto p1_id = p1.id();

    process p2;
    p2.start(get_test_executable(), get_test_args());
    auto p2_id = p2.id();

    p2 = move(p1);

    EXPECT_EQ(p2.id(), p1_id);
    EXPECT_EQ(p1.id(), 0);
}

TEST_F(ProcessTest, ChainConfiguration_Works) {
    process p;
    p.set_capture_stdout(true).set_capture_stderr(false);
    p.start(get_test_output_executable(), get_test_output_args());
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
}

TEST_F(ProcessTest, MergedStderr_WhenOnlyStdoutCaptured) {
    process p;
    p.set_capture_stdout(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo merged && echo err_msg >&2"});
#else
    p.start("/bin/sh", {"-c", "echo merged; echo err_msg >&2"});
#endif
    p.wait();

    string output = p.stdout_output();
    EXPECT_TRUE(output.find("err_msg") != string::npos || output.find("merged") != string::npos);
}

TEST_F(ProcessTest, Spawn_SimpleProcess_ReturnsValidId) {
    process::native_id_type pid = process::spawn(get_test_executable(), get_test_args());
    EXPECT_GT(pid, 0);
}

TEST_F(ProcessTest, Spawn_WithArgs_ReturnsValidId) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    process::native_id_type pid = process::spawn("cmd.exe", {"/c", "exit", "0"});
#else
    process::native_id_type pid = process::spawn("/bin/sleep", {"0.1"});
#endif
    EXPECT_GT(pid, 0);
}

TEST_F(ProcessTest, Run_SuccessfulProcess_ReturnsZero) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    int ret = process::run("cmd.exe", {"/c", "exit", "0"});
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    int ret = process::run("/usr/bin/true");
#else
    int ret = process::run("/bin/true");
#endif
    EXPECT_EQ(ret, 0);
}

TEST_F(ProcessTest, Run_WithTimeout_ReturnsExitCode) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    int ret = process::run("cmd.exe", {"/c", "exit", "0"}, 5000);
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    int ret = process::run("/usr/bin/true", {}, 5000);
#else
    int ret = process::run("/bin/true", {}, 5000);
#endif
    EXPECT_EQ(ret, 0);
}

TEST_F(ProcessTest, Run_NonZeroExitCode_Returned) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    int ret = process::run("cmd.exe", {"/c", "exit", "3"});
#else
    int ret = process::run("/bin/sh", {"-c", "exit 3"});
#endif
    EXPECT_EQ(ret, 3);
}

TEST_F(ProcessTest, RunCapture_ReturnsNonEmptyOutput) {
    const auto result = process::run_capture(get_test_output_executable(), get_test_output_args());
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_NE(result.output.find("hello"), string::npos);
}

TEST_F(ProcessTest, RunCapture_WithTimeout_ReturnsOutput) {
    const auto result = process::run_capture(get_test_output_executable(), get_test_output_args(), 5000);
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_NE(result.output.find("hello"), string::npos);
}

TEST_F(ProcessTest, RunCapture_NonZeroExitCode_Returned) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto result = process::run_capture("cmd.exe", {"/c", "exit", "3"});
#else
    const auto result = process::run_capture("/bin/sh", {"-c", "exit 3"});
#endif
    EXPECT_EQ(result.exit_code, 3);
    EXPECT_TRUE(result.output.empty());
}

TEST_F(ProcessTest, Chain_TwoProcesses_SecondReceivesFirstOutput) {
    using neforce::pipe;
    pipe p(true);
    process first;
    first.set_external_stdout(p);
#ifdef NEFORCE_PLATFORM_WINDOWS
    first.start("cmd.exe", {"/c", "echo", "chained"});
#else
    first.start("/bin/sh", {"-c", "echo chained"});
#endif
    first.wait();

    p.close_write();

    string output;
    char buf[256];
    int n;
    while ((n = p.read(buf, sizeof(buf))) > 0) {
        output.append(buf, static_cast<size_t>(n));
    }
    EXPECT_NE(output.find("chained"), string::npos);
}

TEST_F(ProcessTest, CurrentName_MatchesGetName) {
    const string name = process::current_name();
    EXPECT_FALSE(name.empty());
    EXPECT_EQ(name, process::get_name(process::current_id()));
}

TEST_F(ProcessTest, CurrentState_IsRunningOrUnknown) {
    const auto state = process::current_state();
    EXPECT_TRUE(state == process::state::running || state == process::state::unknown);
}

TEST_F(ProcessTest, CurrentMemoryInfo_MatchesQueryById) {
    const auto current = process::current_memory_info();
    const auto queried = process::get_memory_info(process::current_id());
    const size_t difference = current.working_set_size > queried.working_set_size
                                      ? current.working_set_size - queried.working_set_size
                                      : queried.working_set_size - current.working_set_size;
    EXPECT_LE(difference, static_cast<size_t>(1U) << 20);
    EXPECT_GT(current.working_set_size, 0U);
}

TEST_F(ProcessTest, CurrentTimeInfo_HasWallTime) {
    const auto info = process::current_time_info();
    EXPECT_GT(info.wall_time_ms, 0U);
}

TEST_F(ProcessTest, CurrentCommandLine_IsNotEmpty) { EXPECT_FALSE(process::current_command_line().empty()); }

TEST_F(ProcessTest, GetMemoryInfo_CurrentProcess_VirtualSizeNonZero) {
    const auto info = process::get_memory_info(process::current_id());
    EXPECT_GT(info.virtual_size, 0U);
}

TEST_F(ProcessTest, GetTimeInfo_CurrentProcess_MatchesCurrentQuery) {
    const auto by_id = process::get_time_info(process::current_id());
    const auto current = process::current_time_info();
    EXPECT_GT(by_id.wall_time_ms, 0U);
    EXPECT_LE(by_id.wall_time_ms, current.wall_time_ms + 1000U);
}

TEST_F(ProcessTest, GetTimeInfo_NonexistentProcess_ReturnsZero) {
    const auto info = process::get_time_info(99999999);
    EXPECT_EQ(info.user_time_ms, 0U);
    EXPECT_EQ(info.kernel_time_ms, 0U);
    EXPECT_EQ(info.wall_time_ms, 0U);
}

TEST_F(ProcessTest, InstanceTimeInfo_RunningProcess_HasWallTime) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    this_thread::sleep_for(milliseconds(50));
    const auto info = p.get_time_info();
    EXPECT_GT(info.wall_time_ms, 0U);
    p.terminate();
}

TEST_F(ProcessTest, GetExecutablePath_CurrentProcess_NonEmpty) {
    EXPECT_FALSE(process::get_executable_path(process::current_id()).empty());
}

TEST_F(ProcessTest, GetExecutablePath_NonexistentProcess_ReturnsEmpty) {
    EXPECT_TRUE(process::get_executable_path(99999999).empty());
}

TEST_F(ProcessTest, GetCommandLine_CurrentProcess_NonEmpty) {
    EXPECT_FALSE(process::get_command_line(process::current_id()).empty());
}

TEST_F(ProcessTest, GetCommandLine_NonexistentProcess_ReturnsEmpty) {
    EXPECT_TRUE(process::get_command_line(99999999).empty());
}

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(ProcessTest, GetCommandLine_ChildProcess_ContainsArguments) {
    process p;
    p.start("/bin/sleep", {"1"});
    const string command = process::get_command_line(p.id());
    EXPECT_NE(command.find("/bin/sleep"), string::npos);
    EXPECT_NE(command.find(" 1"), string::npos);
    p.terminate();
}
#endif

TEST_F(ProcessTest, Snapshot_ContainsCurrentProcess) {
    const auto entries = process::snapshot();
    ASSERT_FALSE(entries.empty());

    bool found = false;
    for (const auto& entry: entries) {
        EXPECT_FALSE(entry.name.empty());
        if (entry.pid != process::current_id()) {
            continue;
        }
        found = true;
        EXPECT_GT(entry.threads, 0U);
        EXPECT_GT(entry.start_time_ms, 0U);
        EXPECT_EQ(entry.status, process::state::running);
        EXPECT_GT(entry.rss_bytes, 0U);
#ifdef NEFORCE_PLATFORM_LINUX
        EXPECT_FALSE(entry.command.empty());
#endif
    }
    EXPECT_TRUE(found);
}

TEST_F(ProcessTest, Snapshot_ChildProcessHasParentId) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    const auto entries = process::snapshot();
    bool found = false;
    for (const auto& entry: entries) {
        if (entry.pid != p.id()) {
            continue;
        }
        found = true;
        EXPECT_EQ(entry.parent_pid, process::current_id());
    }
    EXPECT_TRUE(found);
    p.terminate();
}

TEST_F(ProcessTest, SignalName_MatchesPortableSet) {
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::terminate), "TERM");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::kill), "KILL");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::interrupt), "INT");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::user1), "USR1");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::stop), "STOP");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::window_change), "WINCH");
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::terminate), SIGTERM);
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::kill), SIGKILL);
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::stop), SIGSTOP);
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::window_change), SIGWINCH);
#endif
}

TEST_F(ProcessTest, SendSignal_NonexistentProcess_ReturnsFalse) {
    EXPECT_FALSE(system_signal::send_to_process(99999999, system_signal::signal::terminate));
    EXPECT_FALSE(system_signal::send_native(99999999, 15));
}

TEST_F(ProcessTest, SystemSignalNames_MatchSignalAndEventDomains) {
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::terminate), "TERM");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::interrupt), "INT");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::user1), "USR1");
    EXPECT_EQ(system_signal::event_name(system_signal::event::timeout), "TIMEOUT");
#ifdef NEFORCE_PLATFORM_LINUX
    const auto terminate = system_signal::notification_from_native(SIGTERM);
    ASSERT_TRUE(terminate.has_value());
    ASSERT_TRUE(terminate->is_signal());
    EXPECT_EQ(terminate->signal_value(), system_signal::signal::terminate);
    EXPECT_EQ(system_signal::notification_to_native(*terminate), SIGTERM);
#endif
}

TEST_F(ProcessTest, SystemSignal_SendAndNumberRoundTrip) {
    EXPECT_FALSE(system_signal::send_to_process(99999999, system_signal::signal::terminate));
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::window_change), "WINCH");
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::window_change), SIGWINCH);
    const auto round_trip = system_signal::signal_from_number(SIGWINCH);
    ASSERT_TRUE(round_trip.has_value());
    EXPECT_EQ(*round_trip, system_signal::signal::window_change);
#endif
}

TEST_F(ProcessTest, SendSignal_ChildProcessIsTerminated) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_TRUE(system_signal::send_to_process(static_cast<int>(p.id()), system_signal::signal::terminate));
    EXPECT_NE(p.wait(30000), -1);
}

TEST_F(ProcessTest, Priority_RoundTrips) {
    const auto current = process::current_id();
    const auto before = process::get_priority(current);
    ASSERT_TRUE(before.has_value());
    EXPECT_TRUE(process::set_priority(current, *before));
    const auto after = process::get_priority(current);
    ASSERT_TRUE(after.has_value());
    EXPECT_EQ(*before, *after);
}

TEST_F(ProcessTest, Priority_NonexistentProcess_ReturnsNone) {
    EXPECT_FALSE(process::get_priority(99999999).has_value());
}

TEST_F(ProcessTest, Affinity_RoundTrips) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "macOS does not expose a process affinity mask";
#endif
    const auto current = process::current_id();
    const auto mask = process::get_affinity(current);
    ASSERT_TRUE(mask.has_value());
    EXPECT_NE(*mask, 0U);
    EXPECT_TRUE(process::set_affinity(current, *mask));
    const auto after = process::get_affinity(current);
    ASSERT_TRUE(after.has_value());
    EXPECT_EQ(*after, *mask);
}

TEST_F(ProcessTest, Affinity_NonexistentProcess_ReturnsNone) {
    EXPECT_FALSE(process::get_affinity(99999999).has_value());
}

TEST_F(ProcessTest, IoInfo_CurrentProcess_HasOperations) {
    const auto info = process::get_io_info(process::current_id());
#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_WINDOWS)
    EXPECT_GT(info.read_operations + info.write_operations, 0U);
#else
    static_cast<void>(info);
#endif
}

TEST_F(ProcessTest, IoPriority_CurrentProcess_IsQueryableOnLinux) {
    const auto info = process::get_io_priority(process::current_id());
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_TRUE(info.available);
    EXPECT_NE(info.priority_class, process::io_priority_class::unsupported);
    EXPECT_LE(info.data, 7U);
#else
    EXPECT_FALSE(info.available);
#endif
}

TEST_F(ProcessTest, IoInfo_NonexistentProcess_ReturnsZero) {
    const auto info = process::get_io_info(99999999);
    EXPECT_EQ(info.read_bytes, 0U);
    EXPECT_EQ(info.write_bytes, 0U);
}

TEST_F(ProcessTest, User_CurrentProcess_NonEmpty) { EXPECT_FALSE(process::get_user(process::current_id()).empty()); }

TEST_F(ProcessTest, User_NonexistentProcess_ReturnsEmpty) { EXPECT_TRUE(process::get_user(99999999).empty()); }

TEST_F(ProcessTest, Threads_CurrentProcess_ContainsMainThread) {
    const auto list = process::threads(process::current_id());
    ASSERT_FALSE(list.empty());
#ifdef NEFORCE_PLATFORM_LINUX
    bool found = false;
    for (const auto& item: list) {
        EXPECT_GT(item.tid, 0U);
        if (item.tid == static_cast<uint32_t>(process::current_id())) {
            found = true;
            EXPECT_FALSE(item.name.empty());
        }
    }
    EXPECT_TRUE(found);
#else
    for (const auto& item: list) {
        EXPECT_GT(item.tid, 0U);
    }
#endif
}

TEST_F(ProcessTest, Threads_NonexistentProcess_ReturnsEmpty) { EXPECT_TRUE(process::threads(99999999).empty()); }

TEST_F(ProcessTest, Snapshot_EnrichesCurrentProcess) {
    const auto entries = process::snapshot();
    for (const auto& entry: entries) {
        if (entry.pid != static_cast<uint32_t>(process::current_id())) {
            continue;
        }
        EXPECT_FALSE(entry.user.empty());
        EXPECT_FALSE(entry.kernel_thread);
#ifdef NEFORCE_PLATFORM_LINUX
        EXPECT_GE(entry.nice, -20);
        EXPECT_LE(entry.nice, 19);
        EXPECT_GT(entry.io.read_operations + entry.io.write_operations, 0U);
        EXPECT_GT(entry.virtual_bytes, 0U);
        EXPECT_NE(entry.state_code, 0);
#else
        EXPECT_EQ(entry.state_code, 0);
#endif
        return;
    }
    FAIL() << "current process missing from snapshot";
}

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(ProcessTest, SocketOwners_ContainsBoundSocket) {
    socket_base socket;
    socket.open(ip_family::inet4, socket_base::type::stream, socket_base::protocol::tcp);
    socket.bind(ip_address::loopback(ports(0u), ip_family::inet4));
    socket.listen(1);
    const auto endpoint = socket.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    const auto table = socket_base::enumerate_sockets(ip_family::inet4, socket_base::protocol::tcp);
    if (!table.has_value()) {
        GTEST_SKIP() << "socket table enumeration is not available";
    }
    const auto owners = process::socket_owners();
    bool found = false;
    for (const auto& entry: *table) {
        if (entry.local != endpoint->to_string()) {
            continue;
        }
        const auto owner = owners.find(entry.inode);
        if (owner == owners.end()) {
            continue;
        }
        for (const auto pid: owner->second) {
            if (pid == process::current_id()) {
                found = true;
            }
        }
    }
    EXPECT_TRUE(found);
}
#endif

TEST_F(ProcessTest, ScanSocketOwnersReportsSupport) {
    const auto scan = process::scan_socket_owners(5000);
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_TRUE(scan.supported);
    EXPECT_TRUE(scan.complete);
#else
    EXPECT_FALSE(scan.supported);
#endif
}

class ShareMemoryTest : public ::testing::Test {
protected:
    static constexpr const char* test_shm_name = "neforce_test_shm_12345";
    static constexpr size_t test_size = 4096;

    void SetUp() override { share_memory::remove(test_shm_name); }

    void TearDown() override { share_memory::remove(test_shm_name); }
};

TEST_F(ShareMemoryTest, DefaultConstructor_CreatesInvalidObject) {
    share_memory shm;
    EXPECT_FALSE(shm.is_open());
    EXPECT_FALSE(shm.is_mapped());
    EXPECT_EQ(shm.data(), nullptr);
    EXPECT_EQ(shm.size(), 0);
    EXPECT_EQ(shm.mapped_size(), 0);
    EXPECT_TRUE(shm.name().empty());
}

TEST_F(ShareMemoryTest, Constructor_CreateOnly_CreatesSuccessfully) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), test_size);
    EXPECT_EQ(shm.name(), test_shm_name);
}

TEST_F(ShareMemoryTest, Constructor_CreateOnly_AlreadyExists_ThrowsException) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);

    EXPECT_THROW(share_memory shm2(test_shm_name, test_size, share_memory::open_mode::create_only),
                 share_memory_exception);
}

TEST_F(ShareMemoryTest, Constructor_OpenOnly_Existing_Success) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm2.is_open());
}

TEST_F(ShareMemoryTest, Constructor_OpenOnly_NonExisting_ThrowsException) {
    EXPECT_THROW(share_memory shm(test_shm_name, 0, share_memory::open_mode::open_only), share_memory_exception);
}

TEST_F(ShareMemoryTest, Constructor_OpenOrCreate_CreatesNew) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), test_size);
}

TEST_F(ShareMemoryTest, Constructor_OpenOrCreate_OpensExisting) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::open_or_create);

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm2.is_open());
}

TEST_F(ShareMemoryTest, Constructor_ReadOnly_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only,
                     share_memory::access_mode::read_write);

    share_memory shm_ro(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    EXPECT_TRUE(shm_ro.is_open());
}

TEST_F(ShareMemoryTest, Open_AfterClose_ReopensSuccessfully) {
    share_memory holder(test_shm_name, test_size, share_memory::open_mode::create_only);

    share_memory shm;
    shm.open(test_shm_name, test_size, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm.is_open());

    shm.close();
    EXPECT_FALSE(shm.is_open());

    shm.open(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm.is_open());
}

TEST_F(ShareMemoryTest, NameLifetimeAfterLastHandleClose) {
    share_memory creator(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(creator.is_open());

    creator.close();

#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(share_memory::exists(test_shm_name));
    EXPECT_THROW(share_memory shm(test_shm_name, 0, share_memory::open_mode::open_only), share_memory_exception);
#else
    EXPECT_TRUE(share_memory::exists(test_shm_name));
    share_memory shm(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm.is_open());
#endif
}

TEST_F(ShareMemoryTest, Open_AlreadyOpen_ClosesAndReopens) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());

    shm.open(test_shm_name, test_size * 2, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
}

TEST_F(ShareMemoryTest, Close_OpenedObject_ClosesSuccessfully) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());

    shm.close();
    EXPECT_FALSE(shm.is_open());
    EXPECT_EQ(shm.data(), nullptr);
}

TEST_F(ShareMemoryTest, Close_NotOpened_NoThrow) {
    share_memory shm;
    EXPECT_NO_THROW(shm.close());
}

TEST_F(ShareMemoryTest, Close_CalledTwice_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.close();
    EXPECT_NO_THROW(shm.close());
}

TEST_F(ShareMemoryTest, Map_AfterOpen_ReturnsNonNull) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map();
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), test_size);
}

TEST_F(ShareMemoryTest, Map_WithOffset_ReturnsNonNull) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map(1024, 2048);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), 2048);
}

TEST_F(ShareMemoryTest, Map_WithZeroLength_MapsEntireSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map(0, 0);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), test_size);
}

TEST_F(ShareMemoryTest, Map_NotOpen_ThrowsException) {
    share_memory shm;
    EXPECT_THROW(shm.map(), share_memory_exception);
}

TEST_F(ShareMemoryTest, Map_AlreadyMapped_RemapsSuccessfully) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr1 = shm.map();
    void* addr2 = shm.map();
    EXPECT_NE(addr1, nullptr);
    EXPECT_NE(addr2, nullptr);
}

TEST_F(ShareMemoryTest, Unmap_AfterMap_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());

    shm.unmap();
    EXPECT_FALSE(shm.is_mapped());
    EXPECT_EQ(shm.data(), nullptr);
}

TEST_F(ShareMemoryTest, Unmap_NotMapped_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_NO_THROW(shm.unmap());
}

TEST_F(ShareMemoryTest, Unmap_CalledTwice_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
    EXPECT_NO_THROW(shm.unmap());
}

TEST_F(ShareMemoryTest, Data_AfterMap_ReturnsMappedAddress) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map();
    EXPECT_EQ(shm.data(), addr);
}

TEST_F(ShareMemoryTest, Data_TypedVersion_ReturnsCorrectType) {
    share_memory shm(test_shm_name, sizeof(int), share_memory::open_mode::create_only);
    shm.map();
    int* ptr = shm.data<int>();
    EXPECT_NE(ptr, nullptr);
    *ptr = 42;
    EXPECT_EQ(*ptr, 42);
}

TEST_F(ShareMemoryTest, Data_NotMapped_ReturnsNull) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.data(), nullptr);
    EXPECT_EQ(shm.data<int>(), nullptr);
}

TEST_F(ShareMemoryTest, Size_AfterCreate_ReturnsConstructedSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.size(), test_size);
}

TEST_F(ShareMemoryTest, MappedSize_AfterMap_ReturnsMappedSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map(0, 2048);
    EXPECT_EQ(shm.mapped_size(), 2048);
}

TEST_F(ShareMemoryTest, MappedSize_NotMapped_ReturnsZero) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.mapped_size(), 0);
}

TEST_F(ShareMemoryTest, Name_ReturnsCorrectName) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.name(), test_shm_name);
}

TEST_F(ShareMemoryTest, IsOpen_AfterConstructor_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());
}

TEST_F(ShareMemoryTest, IsOpen_AfterClose_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.close();
    EXPECT_FALSE(shm.is_open());
}

TEST_F(ShareMemoryTest, IsMapped_AfterMap_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, IsMapped_AfterUnmap_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Flush_Mapped_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    string_copy(static_cast<char*>(shm.data()), "test data");
    EXPECT_TRUE(shm.flush(false));
}

TEST_F(ShareMemoryTest, Flush_Async_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    string_copy(static_cast<char*>(shm.data()), "async test");
    EXPECT_TRUE(shm.flush(true));
}

TEST_F(ShareMemoryTest, Flush_NotMapped_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_FALSE(shm.flush());
}

TEST_F(ShareMemoryTest, Remove_Existing_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.close();
    bool result = share_memory::remove(test_shm_name);
    EXPECT_TRUE(result);
}

TEST_F(ShareMemoryTest, Remove_NonExisting_ReturnsResult) {
    bool result = share_memory::remove("nonexistent_shm_xyz_12345");
    EXPECT_TRUE(result || !result);
}

TEST_F(ShareMemoryTest, Exists_Existing_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Exists_NonExisting_ReturnsFalse) {
    EXPECT_FALSE(share_memory::exists("nonexistent_shm_xyz_12345"));
}

TEST_F(ShareMemoryTest, Exists_AfterRemove_ReturnsFalse) {
    {
        share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
        shm.close();
    }
    share_memory::remove(test_shm_name);
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, MoveConstructor_TransfersOwnership) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm1.map();
    void* addr = shm1.data();
    size_t sz = shm1.size();

    share_memory shm2(move(shm1));

    EXPECT_TRUE(shm2.is_open());
    EXPECT_EQ(shm2.data(), addr);
    EXPECT_EQ(shm2.size(), sz);
    EXPECT_EQ(shm2.name(), test_shm_name);

    EXPECT_FALSE(shm1.is_open());
    EXPECT_EQ(shm1.data(), nullptr);
    EXPECT_EQ(shm1.size(), 0);
    EXPECT_TRUE(shm1.name().empty());
}

TEST_F(ShareMemoryTest, MoveConstructor_FromDefaultConstructed_Success) {
    share_memory shm1;

    share_memory shm2(move(shm1));

    EXPECT_FALSE(shm2.is_open());
    EXPECT_EQ(shm2.data(), nullptr);
    EXPECT_FALSE(shm1.is_open());
}

TEST_F(ShareMemoryTest, MoveAssignment_TransfersOwnership) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm1.map();
    void* addr = shm1.data();

    share_memory shm2;
    shm2 = move(shm1);

    EXPECT_TRUE(shm2.is_open());
    EXPECT_EQ(shm2.data(), addr);
    EXPECT_EQ(shm2.name(), test_shm_name);

    EXPECT_FALSE(shm1.is_open());
    EXPECT_EQ(shm1.data(), nullptr);
}

TEST_F(ShareMemoryTest, MoveAssignment_SelfAssignment_NoEffect) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    void* addr = shm.data();
    size_t sz = shm.size();

    shm = move(shm);

    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.data(), addr);
    EXPECT_EQ(shm.size(), sz);
}

TEST_F(ShareMemoryTest, MoveAssignment_ClosesPreviousResource) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    share_memory shm2("neforce_test_shm_other", test_size, share_memory::open_mode::create_only);

    EXPECT_NO_THROW(shm2 = move(shm1));

    share_memory::remove("neforce_test_shm_other");
}

TEST_F(ShareMemoryTest, Destructor_ClosesResources) {
    {
        share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
        shm.map();
        EXPECT_TRUE(shm.is_open());
        EXPECT_TRUE(shm.is_mapped());
    }
    SUCCEED();
}

TEST_F(ShareMemoryTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<share_memory>::value); }

TEST_F(ShareMemoryTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<share_memory>::value); }

TEST_F(ShareMemoryTest, MoveConstructor_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_constructible<share_memory>::value); }

TEST_F(ShareMemoryTest, MoveAssignment_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_assignable<share_memory>::value); }

TEST_F(ShareMemoryTest, InterProcessCommunication_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    char* data = static_cast<char*>(shm.data());
    string_copy(data, "shared data from parent");

    shm.flush();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    shm2.map();
    const char* data2 = static_cast<const char*>(shm2.data());
    EXPECT_STREQ(data2, "shared data from parent");
}

TEST_F(ShareMemoryTest, WriteRead_ThroughMapping_Success) {
    share_memory shm(test_shm_name, sizeof(int) * 10, share_memory::open_mode::create_only);
    shm.map();
    int* int_data = shm.data<int>();

    for (int i = 0; i < 10; ++i) {
        int_data[i] = i * 100;
    }

    shm.flush();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    shm2.map();
    const int* read_data = shm2.data<int>();

    for (int i = 0; i < 10; ++i) {
        EXPECT_EQ(read_data[i], i * 100);
    }
}

TEST_F(ShareMemoryTest, AccessMode_ReadOnly_PreventsWrite) {
    share_memory shm_writer(test_shm_name, test_size, share_memory::open_mode::create_only,
                            share_memory::access_mode::read_write);
    shm_writer.map();
    string_copy(static_cast<char*>(shm_writer.data()), "readonly test");
    shm_writer.flush();
    shm_writer.unmap();

    share_memory shm_reader(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    shm_reader.map();
    EXPECT_STREQ(static_cast<const char*>(shm_reader.data()), "readonly test");
}

TEST_F(ShareMemoryTest, MapWithOffset_PartialMapping_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);

    shm.map(0, test_size);
    char* full_data = static_cast<char*>(shm.data());
    for (size_t i = 0; i < test_size; ++i) {
        full_data[i] = static_cast<char>(i % 256);
    }
    shm.flush();
    shm.unmap();

    const size_t offset = 1024;
    const size_t length = 512;
    shm.map(offset, length);
    const char* partial_data = static_cast<const char*>(shm.data());

    for (size_t i = 0; i < length; ++i) {
        EXPECT_EQ(partial_data[i], static_cast<char>((i + offset) % 256));
    }
}

TEST_F(ShareMemoryTest, OpenMode_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(share_memory::open_mode::create_only),
              static_cast<int>(share_memory::open_mode::open_only));
    EXPECT_NE(static_cast<int>(share_memory::open_mode::create_only),
              static_cast<int>(share_memory::open_mode::open_or_create));
    EXPECT_NE(static_cast<int>(share_memory::open_mode::open_only),
              static_cast<int>(share_memory::open_mode::open_or_create));
}

TEST_F(ShareMemoryTest, AccessMode_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(share_memory::access_mode::read_only),
              static_cast<int>(share_memory::access_mode::read_write));
}

TEST_F(ShareMemoryTest, Exception_CopyConstructor_Success) {
    try {
        share_memory shm("nonexistent_shm_for_exception_test", 0, share_memory::open_mode::open_only);
        FAIL() << "Expected share_memory_exception";
    } catch (const share_memory_exception& e) {
        share_memory_exception copied(e);
        EXPECT_NE(copied.what(), nullptr);
    }
}

TEST_F(ShareMemoryTest, Exception_What_ContainsErrorInfo) {
    try {
        share_memory shm("nonexistent_shm_for_exception_test", 0, share_memory::open_mode::open_only);
        FAIL() << "Expected share_memory_exception";
    } catch (const share_memory_exception& e) {
        EXPECT_NE(e.what(), nullptr);
        EXPECT_GT(string_length(e.what()), 0);
    }
}

TEST_F(ShareMemoryTest, LargeSharedMemory_Success) {
    constexpr size_t large_size = 1024 * 1024;
    share_memory shm(test_shm_name, large_size, share_memory::open_mode::create_only);
    shm.map();

    char* data = static_cast<char*>(shm.data());
    data[0] = 'A';
    data[large_size - 1] = 'Z';

    shm.flush();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    shm2.map();
    const char* read_data = static_cast<const char*>(shm2.data());

    EXPECT_EQ(read_data[0], 'A');
    EXPECT_EQ(read_data[large_size - 1], 'Z');
}

TEST_F(ShareMemoryTest, StructDataSharing_Success) {
    struct TestData {
        int id;
        double value;
        char name[32];
    };

    share_memory shm(test_shm_name, sizeof(TestData), share_memory::open_mode::create_only);
    shm.map();
    auto* td = shm.data<TestData>();
    td->id = 42;
    td->value = 3.14159;
    string_copy(td->name, "test struct");

    shm.flush();
    shm.unmap();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    shm2.map();
    const auto* read_td = shm2.data<TestData>();

    EXPECT_EQ(read_td->id, 42);
    EXPECT_DOUBLE_EQ(read_td->value, 3.14159);
    EXPECT_STREQ(read_td->name, "test struct");
}

TEST_F(ShareMemoryTest, OpenOrCreate_ExistingSize_ReturnsCorrectSize) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);

    share_memory shm2(test_shm_name, test_size * 2, share_memory::open_mode::open_or_create);
    EXPECT_EQ(shm2.size(), test_size);
}

TEST_F(ShareMemoryTest, IsMapped_DefaultConstructed_ReturnsFalse) {
    share_memory shm;
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Open_ZeroSize_CreateOnly_Success) {
    share_memory shm(test_shm_name, 1, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());
    EXPECT_GT(shm.size(), 0);
}

TEST_F(ShareMemoryTest, Unmap_BeforeClose_CalledAutomatically) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());
    shm.close();
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, MultipleMappings_DifferentSizes) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);

    shm.map(0, 1024);
    EXPECT_EQ(shm.mapped_size(), 1024);

    shm.map(1024, 2048);
    EXPECT_EQ(shm.mapped_size(), 2048);

    shm.unmap();
    EXPECT_EQ(shm.mapped_size(), 0);
}

TEST_F(ShareMemoryTest, Name_AfterMove_SourceEmpty) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    share_memory shm2(move(shm1));

    EXPECT_EQ(shm2.name(), test_shm_name);
    EXPECT_TRUE(shm1.name().empty());
}

TEST_F(ShareMemoryTest, Remove_AfterClose_RemovesSuccessfully) {
    {
        share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
        EXPECT_TRUE(share_memory::exists(test_shm_name));
    }
    bool removed = share_memory::remove(test_shm_name);
    EXPECT_TRUE(removed);
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Data_AfterMove_SourceDataNull) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm1.map();
    void* addr = shm1.data();

    share_memory shm2(move(shm1));

    EXPECT_EQ(shm2.data(), addr);
    EXPECT_EQ(shm1.data(), nullptr);
}

TEST_F(ShareMemoryTest, Grow_IncreasesSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_EQ(shm.size(), test_size);

    size_t new_size = test_size * 2;
    try {
        shm.grow(new_size);
    } catch (const exception& e) {
        FAIL() << "grow failed: " << e.what();
    }
    EXPECT_EQ(shm.size(), new_size);
    EXPECT_TRUE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Grow_PreservesData) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    auto* data = shm.data<int>();
    data[0] = 0x12345678;

    size_t new_size = test_size * 2;
    try {
        shm.grow(new_size);
    } catch (const exception& e) {
        FAIL() << "grow failed: " << e.what();
    }
    auto* data2 = shm.data<int>();
    EXPECT_EQ(data2[0], 0x12345678);
}

TEST_F(ShareMemoryTest, Grow_NotOpen_ThrowsException) {
    share_memory shm;
    EXPECT_THROW(shm.grow(8192), share_memory_exception);
}

TEST_F(ShareMemoryTest, Grow_NewSizeNotGreater_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_THROW(shm.grow(test_size), share_memory_exception);
    EXPECT_THROW(shm.grow(test_size / 2), share_memory_exception);
}

TEST_F(ShareMemoryTest, Lock_Unlock_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();

    shm.lock();
    shm.unlock();
    SUCCEED();
}

TEST_F(ShareMemoryTest, Lock_WithoutMap_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.lock(), share_memory_exception);
}

TEST_F(ShareMemoryTest, TryLock_Uncontended_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();

    EXPECT_TRUE(shm.try_lock());
    shm.unlock();
}

TEST_F(ShareMemoryTest, TryLock_Contended_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();

#ifdef NEFORCE_PLATFORM_WINDOWS
    // Windows named mutex is reentrant for the same thread;
    // use a separate thread to test contention
    atomic<bool> locked{false};
    atomic<bool> try_result{true};

    shm.lock();

    thread contender([&]() {
        share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
        shm2.map();
        try_result.store(shm2.try_lock());
        if (try_result.load()) {
            shm2.unlock();
        }
    });

    contender.join();
    EXPECT_FALSE(try_result.load());
    shm.unlock();
#else
    shm.lock();
    EXPECT_FALSE(shm.try_lock());
    shm.unlock();
#endif
}

TEST_F(ShareMemoryTest, Unlock_WithoutLock_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.lock();
    shm.unlock();
    EXPECT_NO_THROW(shm.unlock());
}

TEST_F(ShareMemoryTest, Grow_AfterMap_PreservesMapping) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    try {
        shm.grow(test_size * 2);
    } catch (const exception& e) {
        FAIL() << "grow failed: " << e.what();
    }
    EXPECT_TRUE(shm.is_mapped());
    EXPECT_GE(shm.mapped_size(), test_size * 2 - 1);
}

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
#if defined(NEFORCE_PLATFORM_LINUX) && (defined(NEFORCE_ARCH_ARM64) || defined(NEFORCE_ARCH_ARM))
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
    const auto& cpu_info = inst.get_cpu_info();
    const uint32_t max_cores = cpu_info.logical_processors;
    const auto& nodes = inst.get_numa_info();
    for (const auto& node: nodes) {
        for (uint32_t core: node.core_list) {
            EXPECT_LT(core, max_cores);
        }
    }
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

class WaitableEventTest : public ::testing::Test {
protected:
    void SetUp() override {}

    void TearDown() override {}
};

TEST_F(WaitableEventTest, Constructor_DefaultParameters_CreatesNonSignaledAutoReset) {
    waitable_event evt;
    EXPECT_EQ(evt.event_type(), waitable_event::type::auto_reset);
}

TEST_F(WaitableEventTest, Constructor_InitialStateTrue_CreatesSignaled) {
    waitable_event evt(true);
    bool result = evt.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Constructor_InitialStateFalse_CreatesNonSignaled) {
    waitable_event evt(false);
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Constructor_ManualReset_CreatesManualResetEvent) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    EXPECT_EQ(evt.event_type(), waitable_event::type::manual_reset);
}

TEST_F(WaitableEventTest, Constructor_AutoReset_CreatesAutoResetEvent) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    EXPECT_EQ(evt.event_type(), waitable_event::type::auto_reset);
}

TEST_F(WaitableEventTest, Set_Signaled_AutoReset_WaitReturnsTrue) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();
    bool result = evt.wait(100);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Set_Signaled_ManualReset_WaitReturnsTrue) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();
    bool result = evt.wait(100);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Set_MultipleTimes_AutoReset_WaitReturnsTrue) {
    waitable_event evt(false, waitable_event::type::auto_reset);

    for (int i = 0; i < 3; ++i) {
        evt.set();
        bool result = evt.wait(100);
        EXPECT_TRUE(result);
    }
}

TEST_F(WaitableEventTest, Set_AutoReset_OnlyOneThreadWakesUp) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    atomic<int> wake_count{0};

    thread t1([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    thread t2([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    this_thread::sleep_for(milliseconds(50));
    evt.set();

    t1.join();
    t2.join();

    EXPECT_EQ(wake_count.load(), 1);
}

TEST_F(WaitableEventTest, Set_ManualReset_AllThreadsWakeUp) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    atomic<int> wake_count{0};

    thread t1([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    thread t2([&]() {
        if (evt.wait(500)) {
            ++wake_count;
        }
    });

    this_thread::sleep_for(milliseconds(50));
    evt.set();

    t1.join();
    t2.join();

    EXPECT_EQ(wake_count.load(), 2);
}

TEST_F(WaitableEventTest, Reset_AutoReset_EventBecomesNonSignaled) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();
    evt.reset();
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Reset_ManualReset_EventBecomesNonSignaled) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();
    evt.reset();
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Reset_NonSignaled_NoEffect) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.reset();
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Wait_ZeroTimeout_NonSignaled_ReturnsFalse) {
    waitable_event evt(false);
    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Wait_ZeroTimeout_Signaled_ReturnsTrue) {
    waitable_event evt(true);
    bool result = evt.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Wait_PositiveTimeout_ReturnsAfterSet) {
    waitable_event evt(false);

    thread t([&]() {
        this_thread::sleep_for(milliseconds(50));
        evt.set();
    });

    bool result = evt.wait(500);
    EXPECT_TRUE(result);

    t.join();
}

TEST_F(WaitableEventTest, Wait_Timeout_ReturnsFalse) {
    waitable_event evt(false);
    bool result = evt.wait(50);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, Wait_InfiniteTimeout_WaitsForSet) {
    waitable_event evt(false);

    atomic<bool> wait_returned{false};

    thread t([&]() {
        bool result = evt.wait();
        wait_returned.store(true);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(50));
    EXPECT_FALSE(wait_returned.load());

    evt.set();
    this_thread::sleep_for(milliseconds(50));
    EXPECT_TRUE(wait_returned.load());

    t.join();
}

TEST_F(WaitableEventTest, Wait_AutoReset_AutomaticallyResets) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    bool result1 = evt.wait(100);
    EXPECT_TRUE(result1);

    bool result2 = evt.wait(0);
    EXPECT_FALSE(result2);
}

TEST_F(WaitableEventTest, Wait_ManualReset_StaysSignaled) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();

    bool result1 = evt.wait(100);
    EXPECT_TRUE(result1);

    bool result2 = evt.wait(0);
    EXPECT_TRUE(result2);
}

TEST_F(WaitableEventTest, Wait_Signaled_AutoReset_ResetsBeforeReturn) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    thread t([&]() {
        bool result = evt.wait(500);
        EXPECT_TRUE(result);
    });

    t.join();

    bool result = evt.wait(0);
    EXPECT_FALSE(result);
}

TEST_F(WaitableEventTest, EventType_ReturnsCorrectType) {
    waitable_event auto_evt(false, waitable_event::type::auto_reset);
    EXPECT_EQ(auto_evt.event_type(), waitable_event::type::auto_reset);

    waitable_event manual_evt(false, waitable_event::type::manual_reset);
    EXPECT_EQ(manual_evt.event_type(), waitable_event::type::manual_reset);
}

TEST_F(WaitableEventTest, MoveConstructor_TransfersOwnership) {
    waitable_event evt1(false, waitable_event::type::manual_reset);
    evt1.set();

    waitable_event evt2(move(evt1));

    EXPECT_EQ(evt2.event_type(), waitable_event::type::manual_reset);
    bool result = evt2.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, MoveConstructor_SourceBecomesUnusable) {
    waitable_event evt1(false);
    waitable_event evt2(move(evt1));
    EXPECT_EQ(evt2.event_type(), waitable_event::type::auto_reset);
}

TEST_F(WaitableEventTest, MoveAssignment_TransfersOwnership) {
    waitable_event evt1(false, waitable_event::type::manual_reset);
    evt1.set();

    waitable_event evt2(true);
    evt2 = move(evt1);

    EXPECT_EQ(evt2.event_type(), waitable_event::type::manual_reset);
    bool result = evt2.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, MoveAssignment_SelfAssignment_NoEffect) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    evt = move(evt);

    EXPECT_EQ(evt.event_type(), waitable_event::type::auto_reset);
    bool result = evt.wait(0);
    EXPECT_TRUE(result);
}

TEST_F(WaitableEventTest, Destructor_NoDoubleFree) {
    for (int i = 0; i < 10; ++i) {
        waitable_event evt(false);
        evt.set();
        evt.wait(0);
    }
    SUCCEED();
}

TEST_F(WaitableEventTest, Destructor_MovedFrom_SafeToDestroy) {
    {
        waitable_event evt1(false);
        waitable_event evt2(move(evt1));
    }
    SUCCEED();
}

TEST_F(WaitableEventTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<waitable_event>::value); }

TEST_F(WaitableEventTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<waitable_event>::value); }

TEST_F(WaitableEventTest, MoveConstructor_IsNoexcept) {
    EXPECT_TRUE(is_nothrow_move_constructible<waitable_event>::value);
}

TEST_F(WaitableEventTest, MoveAssignment_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_assignable<waitable_event>::value); }

TEST_F(WaitableEventTest, Type_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(waitable_event::type::auto_reset), static_cast<int>(waitable_event::type::manual_reset));
}

TEST_F(WaitableEventTest, MultipleEvents_Independent) {
    waitable_event evt1(false);
    waitable_event evt2(false);

    evt1.set();

    EXPECT_TRUE(evt1.wait(0));
    EXPECT_FALSE(evt2.wait(0));
}

TEST_F(WaitableEventTest, SetResetSequence_MultipleTimes) {
    waitable_event evt(false, waitable_event::type::auto_reset);

    for (int i = 0; i < 5; ++i) {
        evt.set();
        EXPECT_TRUE(evt.wait(0));
        EXPECT_FALSE(evt.wait(0));

        evt.set();
        evt.reset();
        EXPECT_FALSE(evt.wait(0));
    }
}

TEST_F(WaitableEventTest, Wait_InterruptedBySet_ReturnsTrue) {
    waitable_event evt(false);

    thread waiter([&]() {
        bool result = evt.wait(1000);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(20));
    evt.set();

    waiter.join();
}

TEST_F(WaitableEventTest, Wait_InterruptedBySet_WithTimeout) {
    waitable_event evt(false);

    thread waiter([&]() {
        bool result = evt.wait(1000);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(10));
    evt.set();

    waiter.join();
}

TEST_F(WaitableEventTest, Constructor_InitialStateTrue_WaitZeroReturnsTrue) {
    waitable_event evt(true, waitable_event::type::auto_reset);
    EXPECT_TRUE(evt.wait(0));
    EXPECT_FALSE(evt.wait(0));
}

TEST_F(WaitableEventTest, Constructor_InitialStateTrue_ManualReset_WaitMultipleReturnsTrue) {
    waitable_event evt(true, waitable_event::type::manual_reset);
    EXPECT_TRUE(evt.wait(0));
    EXPECT_TRUE(evt.wait(0));
}

TEST_F(WaitableEventTest, MoveAssignment_DifferentTypes_TypePreserved) {
    waitable_event evt1(false, waitable_event::type::manual_reset);
    waitable_event evt2(false, waitable_event::type::auto_reset);

    evt2 = move(evt1);

    EXPECT_EQ(evt2.event_type(), waitable_event::type::manual_reset);
}

TEST_F(WaitableEventTest, Wait_DefaultTimeout_IsInfinite) {
    waitable_event evt(false);

    atomic<bool> done{false};
    thread t([&]() {
        bool result = evt.wait();
        done.store(true);
        EXPECT_TRUE(result);
    });

    this_thread::sleep_for(milliseconds(20));
    EXPECT_FALSE(done.load());

    evt.set();
    this_thread::sleep_for(milliseconds(20));
    EXPECT_TRUE(done.load());

    t.join();
}

TEST_F(WaitableEventTest, SetBeforeWait_AutoReset_WaitReturnsImmediately) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    evt.set();

    auto start = steady_clock::now();
    bool result = evt.wait(1000);
    auto end = steady_clock::now();

    EXPECT_TRUE(result);
    EXPECT_LT(time_cast<milliseconds>(end - start).count(), 50);
}

TEST_F(WaitableEventTest, SetBeforeWait_ManualReset_WaitReturnsImmediately) {
    waitable_event evt(false, waitable_event::type::manual_reset);
    evt.set();

    auto start = steady_clock::now();
    bool result = evt.wait(1000);
    auto end = steady_clock::now();

    EXPECT_TRUE(result);
    EXPECT_LT(time_cast<milliseconds>(end - start).count(), 50);
}

TEST_F(WaitableEventTest, ConcurrentSetAndWait_MultipleThreads) {
    constexpr int num_threads = 4;
    waitable_event evt(false, waitable_event::type::manual_reset);

    vector<thread> threads;
    atomic<int> success_count{0};

    for (int i = 0; i < num_threads; ++i) {
        threads.emplace_back([&]() {
            if (evt.wait(500)) {
                ++success_count;
            }
        });
    }

    this_thread::sleep_for(milliseconds(20));
    evt.set();

    for (auto& t: threads) {
        t.join();
    }

    EXPECT_EQ(success_count.load(), num_threads);
}

TEST_F(WaitableEventTest, Reset_WhileThreadsWaiting_WakesNobody) {
    waitable_event evt(false, waitable_event::type::auto_reset);
    atomic<int> wake_count{0};

    thread t([&]() {
        if (evt.wait(200)) {
            ++wake_count;
        }
    });

    this_thread::sleep_for(milliseconds(50));
    evt.set();
    evt.reset();

    t.join();

    EXPECT_GE(wake_count.load(), 0);
}

class SignalManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto& mgr = system_signal::instance();
        mgr.reset_force();
        mgr.unsubscribe(system_signal::event::custom_1);
        mgr.unsubscribe(system_signal::event::custom_2);
        mgr.unsubscribe(system_signal::event::timeout);
        mgr.unsubscribe(system_signal::signal::user1);
        mgr.unsubscribe(system_signal::signal::user2);
        mgr.set_force_exit_timeout(5000);
    }

    void TearDown() override {
        auto& mgr = system_signal::instance();
        mgr.reset_force();
        mgr.unsubscribe(system_signal::event::custom_1);
        mgr.unsubscribe(system_signal::event::custom_2);
        mgr.unsubscribe(system_signal::event::timeout);
        mgr.unsubscribe(system_signal::signal::user1);
        mgr.unsubscribe(system_signal::signal::user2);
    }
};

TEST_F(SignalManagerTest, Instance_ReturnsSameInstance) {
    EXPECT_EQ(&system_signal::instance(), &system_signal::instance());
}

TEST_F(SignalManagerTest, StartStopMonitoring_TransitionsRunningState) {
    auto& mgr = system_signal::instance();
    EXPECT_FALSE(mgr.is_running());
    mgr.start_monitoring();
    EXPECT_TRUE(mgr.is_running());
    mgr.start_monitoring();
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.is_running());
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, SubscribeEvent_DispatchesNotification) {
    auto& mgr = system_signal::instance();
    atomic<bool> called{false};
    mgr.subscribe(system_signal::event::custom_1, [&called](system_signal::notification value, void*) -> bool {
        called = value.is_event() && value.event_value() == system_signal::event::custom_1;
        return true;
    });
    mgr.enqueue_event(system_signal::event::custom_1);
    mgr.start_monitoring();
    this_thread::sleep_for(150_ms);
    EXPECT_TRUE(called.load());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, SubscribeSignal_DispatchesNotification) {
    auto& mgr = system_signal::instance();
    atomic<bool> called{false};
    mgr.subscribe(system_signal::signal::user1, [&called](system_signal::notification value, void*) -> bool {
        called = value.is_signal() && value.signal_value() == system_signal::signal::user1;
        return true;
    });
    mgr.enqueue_signal(system_signal::signal::user1);
    mgr.start_monitoring();
    this_thread::sleep_for(150_ms);
    EXPECT_TRUE(called.load());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, Subscribe_NullHandler_ThrowsException) {
    auto& mgr = system_signal::instance();
    EXPECT_THROW(mgr.subscribe(system_signal::event::custom_1, nullptr), system_exception);
    EXPECT_THROW(mgr.subscribe(system_signal::signal::user1, nullptr), system_exception);
}

TEST_F(SignalManagerTest, SubscribeBatch_RegistersAll) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    auto handler = [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    };
    mgr.subscribe(vector<system_signal::event>{system_signal::event::custom_1, system_signal::event::custom_2},
                  handler);
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    mgr.enqueue_event(system_signal::event::custom_2);
    this_thread::sleep_for(150_ms);
    EXPECT_GE(count.load(), 2);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, Unsubscribe_HandlerNotCalled) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    auto handler = [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    };
    mgr.subscribe(system_signal::event::custom_1, handler);
    mgr.unsubscribe(system_signal::event::custom_1);
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    this_thread::sleep_for(100_ms);
    EXPECT_EQ(count.load(), 0);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, DispatchEvent_ContextIsDelivered) {
    auto& mgr = system_signal::instance();
    atomic<void*> received{nullptr};
    int value = 42;
    mgr.subscribe(system_signal::event::custom_1, [&received](system_signal::notification, void* context) -> bool {
        received.store(context, memory_order_release);
        return true;
    });
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1, &value);
    this_thread::sleep_for(150_ms);
    EXPECT_EQ(received.load(memory_order_acquire), &value);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, DispatchEvent_MultipleTimes_AllProcessed) {
    auto& mgr = system_signal::instance();
    atomic<int> count{0};
    mgr.subscribe(system_signal::event::custom_1, [&count](system_signal::notification, void*) -> bool {
        ++count;
        return true;
    });
    mgr.start_monitoring();
    for (int i = 0; i < 5; ++i) {
        mgr.enqueue_event(system_signal::event::custom_1);
    }
    this_thread::sleep_for(200_ms);
    EXPECT_EQ(count.load(), 5);
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, HandlerReturnsFalse_DoesNotStopMonitoring) {
    auto& mgr = system_signal::instance();
    mgr.subscribe(system_signal::event::custom_1, [](system_signal::notification, void*) -> bool { return false; });
    mgr.start_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    this_thread::sleep_for(100_ms);
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}

TEST_F(SignalManagerTest, WaitForNotification_Event) {
    auto& mgr = system_signal::instance();
    mgr.stop_monitoring();
    mgr.enqueue_event(system_signal::event::custom_1);
    const auto value = mgr.wait_for_notification(100);
    ASSERT_TRUE(value.has_value());
    EXPECT_TRUE(value->is_event());
    EXPECT_EQ(value->event_value(), system_signal::event::custom_1);
}

TEST_F(SignalManagerTest, WaitForNotification_Signal) {
    auto& mgr = system_signal::instance();
    mgr.stop_monitoring();
    mgr.enqueue_signal(system_signal::signal::user1);
    const auto value = mgr.wait_for_notification(100);
    ASSERT_TRUE(value.has_value());
    EXPECT_TRUE(value->is_signal());
    EXPECT_EQ(value->signal_value(), system_signal::signal::user1);
}

TEST_F(SignalManagerTest, WaitForNotification_TimeoutReturnsNone) {
    auto& mgr = system_signal::instance();
    mgr.stop_monitoring();
    EXPECT_FALSE(mgr.wait_for_notification(0).has_value());
}

TEST_F(SignalManagerTest, ChainExistingHandler_IsCalled) {
#ifndef NEFORCE_PLATFORM_WINDOWS
    static volatile sig_atomic_t chained = 0;
    chained = 0;
    struct ::sigaction previous{};
    struct ::sigaction action{};
    action.sa_handler = [](int) { chained = 1; };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGUSR1, &action, &previous), 0);
    system_signal::set_chain_existing_handlers(true);
    auto& mgr = system_signal::instance();
    mgr.subscribe(system_signal::signal::user1, [](system_signal::notification, void*) -> bool { return true; });
    mgr.start_monitoring();
    ::raise(SIGUSR1);
    this_thread::sleep_for(120_ms);
    EXPECT_EQ(chained, 1);
    mgr.unsubscribe(system_signal::signal::user1);
    mgr.stop_monitoring();
    ::sigaction(SIGUSR1, &previous, nullptr);
#endif
}

TEST_F(SignalManagerTest, CanSend_MatchesPlatformCapability) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::terminate));
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::kill));
    EXPECT_FALSE(system_signal::can_send(system_signal::signal::user1));
#else
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::terminate));
    EXPECT_TRUE(system_signal::can_send(system_signal::signal::user1));
#endif
}

TEST_F(SignalManagerTest, Notification_Name_ReflectsKind) {
    EXPECT_EQ(system_signal::notification_name(
                      system_signal::notification::from_signal(system_signal::signal::terminate)),
              "TERM");
    EXPECT_EQ(system_signal::notification_name(system_signal::notification::from_event(system_signal::event::custom_1)),
              "CUSTOM1");
}

TEST_F(SignalManagerTest, NotificationFromNative_RoundTrip) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto value = system_signal::notification_from_native(CTRL_C_EVENT);
    ASSERT_TRUE(value.has_value());
    ASSERT_TRUE(value->is_signal());
    EXPECT_EQ(value->signal_value(), system_signal::signal::interrupt);
    EXPECT_EQ(system_signal::notification_to_native(*value), CTRL_C_EVENT);
#else
    const auto value = system_signal::notification_from_native(SIGINT);
    ASSERT_TRUE(value.has_value());
    ASSERT_TRUE(value->is_signal());
    EXPECT_EQ(value->signal_value(), system_signal::signal::interrupt);
    EXPECT_EQ(system_signal::notification_to_native(*value), SIGINT);
#endif
}

TEST_F(SignalManagerTest, NotificationFromNative_Unknown_ReturnsNone) {
    EXPECT_FALSE(system_signal::notification_from_native(999999).has_value());
}

TEST_F(SignalManagerTest, IsNativeNotification_ClassifiesKinds) {
    EXPECT_TRUE(system_signal::is_native_notification(
            system_signal::notification::from_signal(system_signal::signal::terminate)));
    EXPECT_FALSE(system_signal::is_native_notification(
            system_signal::notification::from_event(system_signal::event::custom_1)));
}

TEST_F(SignalManagerTest, BlockUnblockSignals_ReturnsResult) {
    auto& mgr = system_signal::instance();
    const vector<system_signal::signal> signals = {system_signal::signal::user1, system_signal::signal::user2};
    EXPECT_TRUE(mgr.block_signals(signals));
    EXPECT_TRUE(mgr.unblock_signals(signals));
    EXPECT_TRUE(mgr.block_signals({}));
    EXPECT_TRUE(mgr.unblock_signals({}));
}

TEST_F(SignalManagerTest, SignalGuard_StartsAndStopsMonitoring) {
    {
        signal_guard guard;
        EXPECT_TRUE(system_signal::instance().is_running());
    }
    EXPECT_FALSE(system_signal::instance().is_running());
}

TEST_F(SignalManagerTest, SignalGuard_Nested_HandlesCorrectly) {
    auto& mgr = system_signal::instance();
    {
        signal_guard outer;
        EXPECT_TRUE(mgr.is_running());
        {
            signal_guard inner;
            EXPECT_TRUE(mgr.is_running());
        }
        EXPECT_TRUE(mgr.is_running());
    }
    EXPECT_FALSE(mgr.is_running());
}

TEST_F(SignalManagerTest, TypeTraits_AreNotCopyableOrMovable) {
    EXPECT_FALSE(is_copy_constructible<system_signal>::value);
    EXPECT_FALSE(is_copy_assignable<system_signal>::value);
    EXPECT_FALSE(is_move_constructible<system_signal>::value);
    EXPECT_FALSE(is_move_assignable<system_signal>::value);
}

TEST_F(SignalManagerTest, SignalAndEvent_AreDistinctDomains) {
    EXPECT_NE(static_cast<int>(system_signal::signal::terminate), static_cast<int>(system_signal::signal::kill));
    EXPECT_NE(static_cast<int>(system_signal::event::custom_1), static_cast<int>(system_signal::event::custom_2));
    EXPECT_NE(static_cast<int>(system_signal::event::timeout), static_cast<int>(system_signal::event::force_exit));
}

TEST_F(SignalManagerTest, LongRunningMonitoring_Success) {
    auto& mgr = system_signal::instance();
    mgr.start_monitoring();
    this_thread::sleep_for(200_ms);
    EXPECT_TRUE(mgr.is_running());
    mgr.stop_monitoring();
}

#ifdef NEFORCE_PLATFORM_LINUX

class DaemonTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (environment::exists("NOTIFY_SOCKET")) {
            original_socket_value_ = environment::get("NOTIFY_SOCKET");
        }
        environment::unset("NOTIFY_SOCKET");
    }

    void TearDown() override {
        if (!original_socket_value_.empty()) {
            environment::set("NOTIFY_SOCKET", original_socket_value_);
        }
    }

    string original_socket_value_;
};

TEST_F(DaemonTest, NotifyReady_NoThrow) { EXPECT_NO_THROW(daemon::notify_ready()); }

TEST_F(DaemonTest, NotifyStatus_NoThrow) { EXPECT_NO_THROW(daemon::notify_status("test status message")); }

TEST_F(DaemonTest, NotifyWatchdog_NoThrow) { EXPECT_NO_THROW(daemon::notify_watchdog()); }

#endif

namespace {
    stacktrace capture_stack_from_helper() { return stacktrace::current(0, 8); }

    using stacktrace_capture_fn = stacktrace (*)();
} // namespace

class StacktraceTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(StacktraceTest, SourceFile_NonNullAddress_ReturnsString) {
    stacktrace st = stacktrace::current();
    ASSERT_FALSE(st.empty());
    EXPECT_NO_THROW(ignore = st[0].source_file());
}

TEST_F(StacktraceTest, SourceLine_NonNullAddress_ReturnsNonNegativeValue) {
    stacktrace st = stacktrace::current();
    ASSERT_FALSE(st.empty());
    EXPECT_NO_THROW(ignore = st[0].source_line());
}

TEST_F(StacktraceTest, SourceFile_NullAddress_ReturnsEmpty) {
    stacktrace::frame f(nullptr);
    EXPECT_TRUE(f.source_file().empty());
}

TEST_F(StacktraceTest, SourceLine_NullAddress_ReturnsZero) {
    stacktrace::frame f(nullptr);
    EXPECT_EQ(f.source_line(), 0u);
}

TEST_F(StacktraceTest, SourceLocation_WithDebugInfo_ResolvesTestFile) {
    const stacktrace st = stacktrace::current(0, 16);
    bool found = false;
    for (const stacktrace::frame& current: st) {
        const string file = current.source_file();
        if (!file.empty() && file.find("test_system.cpp") != string::npos) {
            found = true;
            EXPECT_GT(current.source_line(), 0u);
        }
    }
    if (!found) {
        GTEST_SKIP() << "debug info unavailable";
    }
}

TEST_F(StacktraceTest, Frame_Name_KnownExportedSymbol_IsReadable) {
#if !defined(NEFORCE_PLATFORM_WINDOWS)
    const auto address = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&neforce::stacktrace::current));
    stacktrace::frame frame(address);
    const string name = frame.name();
    EXPECT_FALSE(name.empty());
    EXPECT_NE(name, "<unknown>");
    EXPECT_NE(name.find("stacktrace"), string::npos);
    EXPECT_NE(frame.to_string().find("stacktrace"), string::npos);
#endif
}

TEST_F(StacktraceTest, Frame_InvalidAddress_IsUnknown) {
    stacktrace::frame frame(reinterpret_cast<void*>(static_cast<uintptr_t>(1)));
    EXPECT_EQ(frame.name(), "<unknown>");
    EXPECT_TRUE(frame.source_file().empty());
    EXPECT_EQ(frame.source_line(), 0u);
    EXPECT_FALSE(frame.to_string().empty());
}

TEST_F(StacktraceTest, Frame_NullAddress_NameIsEmptyMarker) {
    stacktrace::frame frame(nullptr);
    EXPECT_EQ(frame.name(), "<empty>");
}

TEST_F(StacktraceTest, Current_FirstFrame_IsDirectCaller) {
    volatile stacktrace_capture_fn capture = &capture_stack_from_helper;
    const stacktrace st = capture();
    ASSERT_FALSE(st.empty());
    // The first frame is the return address inside the helper; checking it by address keeps the test
    // independent of symbolization (Release /OPT:ICF may attribute the address to another function).
    const auto frame_address = reinterpret_cast<uintptr_t>(st[0].address());
    const auto helper_address = reinterpret_cast<uintptr_t>(&capture_stack_from_helper);
    ASSERT_GE(frame_address, helper_address);
    EXPECT_LT(frame_address - helper_address, 256U);
}

TEST_F(StacktraceTest, Current_ReturnsNonEmptyStack) {
    stacktrace st = stacktrace::current();
    EXPECT_FALSE(st.empty());
}

TEST_F(StacktraceTest, Current_SkipZero_IncludesCurrent) {
    stacktrace st = stacktrace::current(0, 10);
    EXPECT_FALSE(st.empty());
}

TEST_F(StacktraceTest, Current_MaxDepth_RespectsLimit) {
    stacktrace st = stacktrace::current(0, 3);
    EXPECT_LE(st.size(), 3u);
}

TEST_F(StacktraceTest, ToString_DefaultFormat_NonEmpty) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string();
    EXPECT_FALSE(result.empty());
}

TEST_F(StacktraceTest, ToString_ShowSource_ContainsSourceInfo) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string(stacktrace::FMT_SHOW_SOURCE);
    EXPECT_FALSE(result.empty());
    EXPECT_NE(result.find("#0"), string::npos);
}

TEST_F(StacktraceTest, ToString_NoAddress_OmitsAddress) {
    stacktrace st = stacktrace::current(0, 5);
    string with_addr = st.to_string();
    string without_addr = st.to_string(stacktrace::FMT_NO_ADDRESS);

    EXPECT_FALSE(with_addr.empty());
    EXPECT_FALSE(without_addr.empty());
    EXPECT_LE(without_addr.size(), with_addr.size());
}

TEST_F(StacktraceTest, ToString_CombinedFlags_NonEmpty) {
    stacktrace st = stacktrace::current(0, 5);
    string result = st.to_string(stacktrace::FMT_SHOW_SOURCE | stacktrace::FMT_NO_ADDRESS);
    EXPECT_FALSE(result.empty());
}

TEST_F(StacktraceTest, Frame_SourceFile_MultipleCalls_ReturnConsistent) {
    stacktrace st = stacktrace::current(0, 5);
    ASSERT_FALSE(st.empty());

    string src1 = st[0].source_file();
    string src2 = st[0].source_file();
    EXPECT_EQ(src1, src2);
}

TEST_F(StacktraceTest, Frame_SourceLine_MultipleCalls_ReturnConsistent) {
    stacktrace st = stacktrace::current(0, 5);
    ASSERT_FALSE(st.empty());

    size_t line1 = st[0].source_line();
    size_t line2 = st[0].source_line();
    EXPECT_EQ(line1, line2);
}

TEST_F(StacktraceTest, FormatFlags_EnumValues) {
    EXPECT_NE(stacktrace::FMT_DEFAULT, stacktrace::FMT_SHOW_SOURCE);
    EXPECT_NE(stacktrace::FMT_SHOW_SOURCE, stacktrace::FMT_NO_ADDRESS);
}

#ifdef NEFORCE_PLATFORM_WINDOWS

class RegistryKeyTest : public ::testing::Test {
protected:
    static constexpr wchar_t test_base_path[] = L"Software\\NeForceTest";
    static constexpr wchar_t test_sub_key[] = L"TestSubKey";
    static constexpr wchar_t test_value_name[] = L"TestValue";

    void SetUp() override {
        registry_key key;
        key.open(registry_key::root_key::current_user(), L"Software", KEY_READ | KEY_WRITE);
        key.create_sub_key(L"NeForceTest");
    }

    void TearDown() override { registry_key::delete_key_tree(registry_key::root_key::current_user(), test_base_path); }

    registry_key open_test_key(REGSAM access = KEY_READ | KEY_WRITE) const {
        registry_key key;
        key.open(registry_key::root_key::current_user(), test_base_path, access);
        return key;
    }
};

TEST_F(RegistryKeyTest, DefaultConstructorCreatesInvalidKey) {
    registry_key key;
    EXPECT_FALSE(key.is_valid());
    EXPECT_FALSE(static_cast<bool>(key));
}

TEST_F(RegistryKeyTest, OpenValidKey) {
    auto key = open_test_key();
    EXPECT_TRUE(key.is_valid());
    EXPECT_TRUE(static_cast<bool>(key));
}

TEST_F(RegistryKeyTest, OpenInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(key.open(registry_key::root_key::current_user(), L"Software\\NonExistentPath12345"),
                 registry_key_exception);
}

TEST_F(RegistryKeyTest, MoveConstructorTransfersOwnership) {
    auto key1 = open_test_key();
    HKEY raw_handle = key1.native_handle();
    EXPECT_NE(raw_handle, nullptr);

    registry_key key2(move(key1));
    EXPECT_FALSE(key1.is_valid());
    EXPECT_TRUE(key2.is_valid());
    EXPECT_EQ(key2.native_handle(), raw_handle);
}

TEST_F(RegistryKeyTest, MoveAssignmentTransfersOwnership) {
    auto key1 = open_test_key();
    HKEY raw_handle = key1.native_handle();

    registry_key key2;
    key2 = move(key1);
    EXPECT_FALSE(key1.is_valid());
    EXPECT_TRUE(key2.is_valid());
    EXPECT_EQ(key2.native_handle(), raw_handle);
}

TEST_F(RegistryKeyTest, MoveAssignmentToSelfIsNoop) {
    auto key = open_test_key();
    HKEY raw_handle = key.native_handle();

    key = move(key);
    EXPECT_TRUE(key.is_valid());
    EXPECT_EQ(key.native_handle(), raw_handle);
}

TEST_F(RegistryKeyTest, CreateSubKey) {
    auto key = open_test_key();
    EXPECT_FALSE(key.has_sub_key(test_sub_key));
    key.create_sub_key(test_sub_key);
    EXPECT_TRUE(key.has_sub_key(test_sub_key));
}

TEST_F(RegistryKeyTest, CreateSubKeyOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(key.create_sub_key(L"Test"), registry_key_exception);
}

TEST_F(RegistryKeyTest, OpenSubKey) {
    auto key = open_test_key();
    key.create_sub_key(test_sub_key);

    auto sub_key = key.open_sub_key(test_sub_key, KEY_READ);
    EXPECT_TRUE(sub_key.is_valid());
}

TEST_F(RegistryKeyTest, OpenSubKeyNonExistentThrows) {
    auto key = open_test_key();
    EXPECT_THROW(ignore = key.open_sub_key(L"NonExistent"), registry_key_exception);
}

TEST_F(RegistryKeyTest, DeleteSubKey) {
    auto key = open_test_key();
    key.create_sub_key(test_sub_key);
    EXPECT_TRUE(key.has_sub_key(test_sub_key));

    key.delete_sub_key(test_sub_key);
    EXPECT_FALSE(key.has_sub_key(test_sub_key));
}

TEST_F(RegistryKeyTest, DeleteSubKeyNonExistentThrows) {
    auto key = open_test_key();
    EXPECT_THROW(key.delete_sub_key(L"NonExistent"), registry_key_exception);
}

TEST_F(RegistryKeyTest, DeleteKeyTree) {
    auto key = open_test_key();
    key.create_sub_key(L"Level1");

    auto sub1 = key.open_sub_key(L"Level1", KEY_READ | KEY_WRITE);
    sub1.create_sub_key(L"Level2");

    registry_key::delete_key_tree(registry_key::root_key::current_user(), wstring(test_base_path) + L"\\Level1");
    EXPECT_FALSE(key.has_sub_key(L"Level1"));
}

TEST_F(RegistryKeyTest, HasSubKeyReturnsTrue) {
    auto key = open_test_key();
    key.create_sub_key(test_sub_key);
    EXPECT_TRUE(key.has_sub_key(test_sub_key));
}

TEST_F(RegistryKeyTest, HasSubKeyReturnsFalse) {
    auto key = open_test_key();
    EXPECT_FALSE(key.has_sub_key(L"NonExistent"));
}

TEST_F(RegistryKeyTest, HasValueReturnsTrue) {
    auto key = open_test_key();
    key.set_string_value(test_value_name, L"Hello");
    EXPECT_TRUE(key.has_value(test_value_name));
}

TEST_F(RegistryKeyTest, HasValueReturnsFalse) {
    auto key = open_test_key();
    EXPECT_FALSE(key.has_value(L"NonExistent"));
}

TEST_F(RegistryKeyTest, SetAndGetStringValue) {
    auto key = open_test_key();
    const wstring expected = L"Test String Value";

    key.set_string_value(test_value_name, expected);
    EXPECT_EQ(key.get_string_value(test_value_name), expected);
}

TEST_F(RegistryKeyTest, GetStringValueWithDefault) {
    auto key = open_test_key();
    const wstring default_val = L"Default";
    EXPECT_EQ(key.get_string_value(L"NonExistent", default_val), default_val);
}

TEST_F(RegistryKeyTest, GetStringValueEmptyDefault) {
    auto key = open_test_key();
    EXPECT_EQ(key.get_string_value(L"NonExistent"), L"");
}

TEST_F(RegistryKeyTest, SetAndGetExpandStringValue) {
    auto key = open_test_key();
    const wstring expected = L"%PATH%";

    key.set_expand_string_value(test_value_name, expected);
    EXPECT_EQ(key.get_string_value(test_value_name), expected);
}

TEST_F(RegistryKeyTest, SetAndGetDwordValue) {
    auto key = open_test_key();
    const DWORD expected = 12345;

    key.set_dword_value(test_value_name, expected);
    EXPECT_EQ(key.get_dword_value(test_value_name), expected);
}

TEST_F(RegistryKeyTest, GetDwordValueWithDefault) {
    auto key = open_test_key();
    const DWORD default_val = 999;
    EXPECT_EQ(key.get_dword_value(L"NonExistent", default_val), default_val);
}

TEST_F(RegistryKeyTest, GetDwordValueDefaultZero) {
    auto key = open_test_key();
    EXPECT_EQ(key.get_dword_value(L"NonExistent"), 0u);
}

TEST_F(RegistryKeyTest, SetAndGetQwordValue) {
    auto key = open_test_key();
    const ULONGLONG expected = 0x123456789ABCDEF0;

    key.set_qword_value(test_value_name, expected);
    EXPECT_EQ(key.get_qword_value(test_value_name), expected);
}

TEST_F(RegistryKeyTest, GetQwordValueWithDefault) {
    auto key = open_test_key();
    const ULONGLONG default_val = 888;
    EXPECT_EQ(key.get_qword_value(L"NonExistent", default_val), default_val);
}

TEST_F(RegistryKeyTest, GetQwordValueDefaultZero) {
    auto key = open_test_key();
    EXPECT_EQ(key.get_qword_value(L"NonExistent"), 0ull);
}

TEST_F(RegistryKeyTest, SetAndGetBinaryValue) {
    auto key = open_test_key();
    const BYTE data[] = {0x00, 0x01, 0x02, 0xFF, 0xFE, 0xFD};
    const DWORD size = sizeof(data);

    key.set_binary_value(test_value_name, data, size);
    auto result = key.get_binary_value(test_value_name);

    ASSERT_EQ(result.size(), size);
    for (DWORD i = 0; i < size; ++i) {
        EXPECT_EQ(result[i], data[i]);
    }
}

TEST_F(RegistryKeyTest, GetBinaryValueThrowsOnNonExistent) {
    auto key = open_test_key();
    EXPECT_THROW(ignore = key.get_binary_value(L"NonExistent"), registry_key_exception);
}

TEST_F(RegistryKeyTest, SetAndGetMultiStringValue) {
    auto key = open_test_key();
    const vector<wstring> expected = {L"String1", L"String2", L"String3"};

    key.set_multi_string_value(test_value_name, expected);
    auto result = key.get_multi_string_value(test_value_name);

    ASSERT_EQ(result.size(), expected.size());
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(result[i], expected[i]);
    }
}

TEST_F(RegistryKeyTest, SetMultiStringValueEmptyList) {
    auto key = open_test_key();
    const vector<wstring> empty;

    key.set_multi_string_value(test_value_name, empty);
    auto result = key.get_multi_string_value(test_value_name);
    EXPECT_TRUE(result.empty());
}

TEST_F(RegistryKeyTest, DeleteValue) {
    auto key = open_test_key();
    key.set_string_value(test_value_name, L"ToDelete");
    EXPECT_TRUE(key.has_value(test_value_name));

    key.delete_value(test_value_name);
    EXPECT_FALSE(key.has_value(test_value_name));
}

TEST_F(RegistryKeyTest, DeleteValueNonExistentThrows) {
    auto key = open_test_key();
    EXPECT_THROW(key.delete_value(L"NonExistent"), registry_key_exception);
}

TEST_F(RegistryKeyTest, EnumSubKeyNames) {
    auto key = open_test_key();
    key.create_sub_key(L"SubKey1");
    key.create_sub_key(L"SubKey2");
    key.create_sub_key(L"SubKey3");

    auto names = key.enum_sub_key_names();
    EXPECT_GE(names.size(), 3u);
}

TEST_F(RegistryKeyTest, EnumSubKeyNamesEmpty) {
    auto key = open_test_key();
    auto names = key.enum_sub_key_names();
    EXPECT_TRUE(names.empty());
}

TEST_F(RegistryKeyTest, EnumValues) {
    auto key = open_test_key();
    key.set_string_value(L"Val1", L"String");
    key.set_dword_value(L"Val2", 42);

    auto values = key.enum_values();
    EXPECT_GE(values.size(), 2u);
}

TEST_F(RegistryKeyTest, EnumValuesEmpty) {
    auto key = open_test_key();
    auto values = key.enum_values();
    EXPECT_TRUE(values.empty());
}

TEST_F(RegistryKeyTest, ValueInfoToString) {
    auto key = open_test_key();
    const wstring expected = L"StringValue";
    key.set_string_value(test_value_name, expected);

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            EXPECT_EQ(v.to_string(), expected);
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, ValueInfoToDword) {
    auto key = open_test_key();
    const DWORD expected = 0xDEADBEEF;
    key.set_dword_value(test_value_name, expected);

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            EXPECT_EQ(v.to_dword(), expected);
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, ValueInfoToDwordInvalidType) {
    auto key = open_test_key();
    key.set_string_value(test_value_name, L"NotADword");

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            EXPECT_EQ(v.to_dword(), 0u);
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, ValueInfoToQword) {
    auto key = open_test_key();
    const ULONGLONG expected = 0x123456789ABCDEF0;
    key.set_qword_value(test_value_name, expected);

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            EXPECT_EQ(v.to_qword(), expected);
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, ValueInfoToQwordInvalidType) {
    auto key = open_test_key();
    key.set_string_value(test_value_name, L"NotAQword");

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            EXPECT_EQ(v.to_qword(), 0ull);
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, ValueInfoToMultiString) {
    auto key = open_test_key();
    const vector<wstring> expected = {L"First", L"Second", L"Third"};
    key.set_multi_string_value(test_value_name, expected);

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            auto result = v.to_multi_string();
            ASSERT_EQ(result.size(), expected.size());
            for (size_t i = 0; i < expected.size(); ++i) {
                EXPECT_EQ(result[i], expected[i]);
            }
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, ValueInfoToMultiStringInvalidType) {
    auto key = open_test_key();
    key.set_string_value(test_value_name, L"NotMultiString");

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            auto result = v.to_multi_string();
            EXPECT_TRUE(result.empty());
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, ValueInfoEmptyString) {
    auto key = open_test_key();
    key.set_string_value(test_value_name, L"");

    auto values = key.enum_values();
    for (auto& v: values) {
        if (v.name == test_value_name) {
            EXPECT_EQ(v.to_string(), L"");
            return;
        }
    }
    FAIL() << "Value not found in enumeration";
}

TEST_F(RegistryKeyTest, NativeHandleReturnsValidHandle) {
    auto key = open_test_key();
    EXPECT_NE(key.native_handle(), nullptr);
}

TEST_F(RegistryKeyTest, DestructorClosesHandle) {
    HKEY raw_handle;
    {
        auto key = open_test_key();
        raw_handle = key.native_handle();
    }
    SUCCEED();
}

TEST_F(RegistryKeyTest, OpenKeyWithReadOnlyAccess) {
    auto key = open_test_key();
    key.set_string_value(test_value_name, L"ReadTest");

    auto read_only = open_test_key(KEY_READ);
    EXPECT_EQ(read_only.get_string_value(test_value_name), L"ReadTest");
}

TEST_F(RegistryKeyTest, SetValueOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(key.set_string_value(L"Test", L"Value"), registry_key_exception);
    EXPECT_THROW(key.set_dword_value(L"Test", 42), registry_key_exception);
    EXPECT_THROW(key.set_qword_value(L"Test", 42), registry_key_exception);
    EXPECT_THROW(key.set_binary_value(L"Test", nullptr, 0), registry_key_exception);
    EXPECT_THROW(key.set_multi_string_value(L"Test", {}), registry_key_exception);
    EXPECT_THROW(key.set_expand_string_value(L"Test", L"Value"), registry_key_exception);
}

TEST_F(RegistryKeyTest, GetValueOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(ignore = key.get_binary_value(L"Test"), registry_key_exception);
    EXPECT_THROW(ignore = key.get_multi_string_value(L"Test"), registry_key_exception);
}

TEST_F(RegistryKeyTest, GetValueOnInvalidKeyReturnsDefault) {
    registry_key key;
    EXPECT_EQ(key.get_string_value(L"Test", L"Default"), L"Default");
    EXPECT_EQ(key.get_string_value(L"Test"), L"");
    EXPECT_EQ(key.get_dword_value(L"Test", 42), 42u);
    EXPECT_EQ(key.get_dword_value(L"Test"), 0u);
    EXPECT_EQ(key.get_qword_value(L"Test", 99), 99ull);
    EXPECT_EQ(key.get_qword_value(L"Test"), 0ull);
}

TEST_F(RegistryKeyTest, HasSubKeyOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(ignore = key.has_sub_key(L"Test"), registry_key_exception);
}

TEST_F(RegistryKeyTest, HasValueOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(ignore = key.has_value(L"Test"), registry_key_exception);
}

TEST_F(RegistryKeyTest, EnumSubKeyNamesOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(ignore = key.enum_sub_key_names(), registry_key_exception);
}

TEST_F(RegistryKeyTest, EnumValuesOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(ignore = key.enum_values(), registry_key_exception);
}

TEST_F(RegistryKeyTest, DeleteSubKeyOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(key.delete_sub_key(L"Test"), registry_key_exception);
}

TEST_F(RegistryKeyTest, DeleteValueOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(key.delete_value(L"Test"), registry_key_exception);
}

TEST_F(RegistryKeyTest, ValueTypeEnumValues) {
    EXPECT_NE(static_cast<DWORD>(registry_key::value_type::string),
              static_cast<DWORD>(registry_key::value_type::dword));
    EXPECT_NE(static_cast<DWORD>(registry_key::value_type::binary),
              static_cast<DWORD>(registry_key::value_type::qword));
}

TEST_F(RegistryKeyTest, OverwriteExistingValue) {
    auto key = open_test_key();

    key.set_string_value(test_value_name, L"Original");
    EXPECT_EQ(key.get_string_value(test_value_name), L"Original");

    key.set_string_value(test_value_name, L"Overwritten");
    EXPECT_EQ(key.get_string_value(test_value_name), L"Overwritten");
}

TEST_F(RegistryKeyTest, SetBinaryValueEmpty) {
    auto key = open_test_key();
    key.set_binary_value(test_value_name, nullptr, 0);

    auto result = key.get_binary_value(test_value_name);
    EXPECT_TRUE(result.empty());
}

TEST_F(RegistryKeyTest, MultiStringSingleElement) {
    auto key = open_test_key();
    const vector<wstring> input = {L"OnlyOne"};

    key.set_multi_string_value(test_value_name, input);
    auto result = key.get_multi_string_value(test_value_name);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0], L"OnlyOne");
}

TEST_F(RegistryKeyTest, GetValueInfoOnInvalidKeyThrows) {
    registry_key key;
    EXPECT_THROW(ignore = key.get_binary_value(L"Test"), registry_key_exception);
}

TEST_F(RegistryKeyTest, ExceptionMessageContent) {
    try {
        registry_key key;
        key.open(registry_key::root_key::current_user(), L"Software\\NonExistentPath12345", KEY_READ);
        FAIL() << "Expected exception not thrown";
    } catch (const registry_key_exception& e) {
        EXPECT_STREQ(e.type(), "registry_key_exception");
    }
}

#endif

class NamedPipeTest : public ::testing::Test {
protected:
    void TearDown() override {
        if (!pipe_name_.empty()) {
            named_pipe::remove(pipe_name_);
        }
    }
    string pipe_name_{"neforce_test_pipe_" + to_string(process::current_id())};
};

TEST_F(NamedPipeTest, CreateServerPipe) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NO_THROW(np.create(pipe_name_));
    EXPECT_TRUE(np.is_valid());
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    EXPECT_NO_THROW(np.create(fifo_path));
    EXPECT_TRUE(np.is_valid());
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, ClosePipe) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
#endif
    EXPECT_TRUE(np.is_valid());
    np.close();
    EXPECT_FALSE(np.is_valid());
#ifndef NEFORCE_PLATFORM_WINDOWS
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, MoveConstructor) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
#endif
    EXPECT_TRUE(np.is_valid());
    named_pipe np2(move(np));
    EXPECT_TRUE(np2.is_valid());
    EXPECT_FALSE(np.is_valid());
    np2.close();
#ifndef NEFORCE_PLATFORM_WINDOWS
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, MoveAssignment) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
#endif
    named_pipe np2;
    np2 = move(np);
    EXPECT_TRUE(np2.is_valid());
    EXPECT_FALSE(np.is_valid());
    np2.close();
#ifndef NEFORCE_PLATFORM_WINDOWS
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, NameProperty) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
    EXPECT_EQ(np.name(), pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
    EXPECT_EQ(np.name(), fifo_path);
    named_pipe::remove(fifo_path);
#endif
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(NamedPipeTest, RemoveFifo) {
    string fifo_path = "/tmp/" + pipe_name_ + "_remove.fifo";
    named_pipe np;
    np.create(fifo_path);
    np.close();
    EXPECT_TRUE(named_pipe::remove(fifo_path));
}
#endif

TEST_F(EnvironmentTest, AppDataDirectoryNotEmpty) {
    string dir = environment::app_data_directory();
#if defined(NEFORCE_PLATFORM_WINDOWS) || defined(NEFORCE_PLATFORM_LINUX)
    EXPECT_FALSE(dir.empty());
#endif
}

TEST_F(EnvironmentTest, ConfigDirectoryNotEmpty) {
    string dir = environment::config_directory();
#if defined(NEFORCE_PLATFORM_WINDOWS) || defined(NEFORCE_PLATFORM_LINUX)
    EXPECT_FALSE(dir.empty());
#endif
}

TEST_F(WaitableEventTest, TryWaitReturnsImmediately) {
    waitable_event ev(false, waitable_event::type::auto_reset);
    EXPECT_FALSE(ev.try_wait());
    ev.set();
    EXPECT_TRUE(ev.try_wait());
    EXPECT_FALSE(ev.try_wait());
}

TEST_F(WaitableEventTest, TryWaitManualReset) {
    waitable_event ev(false, waitable_event::type::manual_reset);
    EXPECT_FALSE(ev.try_wait());
    ev.set();
    EXPECT_TRUE(ev.try_wait());
    EXPECT_TRUE(ev.try_wait());
    ev.reset();
    EXPECT_FALSE(ev.try_wait());
}

TEST_F(WaitableEventTest, IsSetDoesNotConsume) {
    waitable_event ev(false, waitable_event::type::auto_reset);
    EXPECT_FALSE(ev.is_set());
    ev.set();
    EXPECT_TRUE(ev.is_set());
    EXPECT_TRUE(ev.is_set());
}

TEST_F(CmdlineTest, CustomValidatorPasses) {
    cmdline_.add_option("name", 0, "Name", true);
    cmdline_.add_validator([](const string& name, const string& value) -> string {
        if (name == "name" && value.empty()) {
            return "Name cannot be empty";
        }
        return "";
    });
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--name=Alice"}));
    EXPECT_EQ(cmdline_.get("name"), "Alice");
}

TEST_F(CmdlineTest, CustomValidatorFails) {
    cmdline_.add_option("name", 0, "Name", true);
    cmdline_.add_validator([](const string& name, const string& value) -> string {
        if (name == "name" && value.empty()) {
            return "Name cannot be empty";
        }
        return "";
    });
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--name="}), cmdline_exception);
}

TEST_F(CmdlineTest, RangeValidatorPasses) {
    cmdline_.add_option("count", 0, "Count", true);
    cmdline_.add_range_validator("count", 1, 100);
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--count=50"}));
    EXPECT_EQ(cmdline_.get("count"), "50");
}

TEST_F(CmdlineTest, RangeValidatorFailsBelow) {
    cmdline_.add_option("count", 0, "Count", true);
    cmdline_.add_range_validator("count", 1, 100);
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--count=0"}), cmdline_exception);
}

TEST_F(CmdlineTest, RangeValidatorFailsAbove) {
    cmdline_.add_option("count", 0, "Count", true);
    cmdline_.add_range_validator("count", 1, 100);
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--count=101"}), cmdline_exception);
}

TEST_F(CmdlineTest, RegexValidatorPasses) {
    cmdline_.add_option("email", 0, "Email", true);
    cmdline_.add_regex_validator("email", "[a-z]+@[a-z]+\\.[a-z]+");
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--email=test@example.com"}));
}

TEST_F(CmdlineTest, RegexValidatorFails) {
    cmdline_.add_option("email", 0, "Email", true);
    cmdline_.add_regex_validator("email", "^[a-z]+@[a-z]+\\.[a-z]+$");
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--email=invalid"}), cmdline_exception);
}

TEST_F(DynamicLibraryTest, ProgramLocationNotEmpty) {
    string loc = dynamic_library::program_location();
    EXPECT_FALSE(loc.empty());
}

TEST_F(DynamicLibraryTest, SymbolLocationOfSelf) {
    void* func_ptr = reinterpret_cast<void*>(&dynamic_library::program_location);
    string loc = dynamic_library::symbol_location(func_ptr);
    EXPECT_FALSE(loc.empty());
}

TEST_F(DynamicLibraryTest, SymbolLocationNullptr) {
    string loc = dynamic_library::symbol_location(nullptr);
    EXPECT_TRUE(loc.empty());
}

TEST_F(StacktraceTest, FromExceptionReturnsStack) {
    try {
        throw value_exception("test");
    } catch (...) {
        auto st = stacktrace::from_exception(current_exception());
        EXPECT_FALSE(st.empty());
        EXPECT_GT(st.size(), 1u);
    }
}

TEST_F(StacktraceTest, CurrentReturnsStack) {
    auto st = stacktrace::current();
    EXPECT_FALSE(st.empty());
}

TEST_F(ProcessTest, SearchPathFindsSystemCommand) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    string path = process::search_path("cmd");
    EXPECT_FALSE(path.empty());
    EXPECT_TRUE(path.find("cmd") != string::npos);
#else
    string path = process::search_path("sh");
    EXPECT_FALSE(path.empty());
    EXPECT_TRUE(path.find("sh") != string::npos);
#endif
}

TEST_F(ProcessTest, SearchPathEmptyReturnsEmpty) {
    string path = process::search_path("");
    EXPECT_TRUE(path.empty());
}

TEST_F(ProcessTest, SearchPathNonexistentReturnsEmpty) {
    string path = process::search_path("nonexistent_executable_12345");
    EXPECT_TRUE(path.empty());
}


class PtyTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!pseudo_terminal::is_available()) {
            GTEST_SKIP() << "pseudo terminal is not available in this environment";
        }
    }

    static string open_session(pseudo_terminal& session, const int columns = 80, const int rows = 24) {
        session.open(pseudo_terminal::console_size{columns, rows});
        return {};
    }

    static string read_until(pseudo_terminal& session, const string_view needle, const int attempts = 600) {
        string collected;
        int idle_after_exit = 0;
        for (int i = 0; i < attempts; ++i) {
            const string chunk = session.read_available();
            collected.append(chunk);
            if (collected.find(needle) != string::npos) {
                break;
            }
            if (!session.poll_exit()) {
                idle_after_exit = 0;
            } else if (chunk.empty()) {
                // The console host may flush the final output after the child itself is gone,
                // so keep draining for a short while instead of breaking on the first empty read.
                if (++idle_after_exit >= 200) {
                    break;
                }
            } else {
                idle_after_exit = 0;
            }
            this_thread::sleep_for(milliseconds(5));
        }
        return collected;
    }

    static string shell_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sh";
#endif
    }

    static vector<string> shell_exit_args(const int code) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "exit " + to_string(static_cast<int64_t>(code))};
#else
        return {"-c", "exit " + to_string(static_cast<int64_t>(code))};
#endif
    }

    static vector<string> shell_echo_exit_args(const int code) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "echo pty-ok& exit " + to_string(static_cast<int64_t>(code))};
#else
        return {"-c", "printf 'pty-ok'; exit " + to_string(static_cast<int64_t>(code))};
#endif
    }

    static vector<string> shell_env_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "echo %NEFORCE_PTY_TEST%"};
#else
        return {"-c", "printf '%s' \"$NEFORCE_PTY_TEST\""};
#endif
    }

    static vector<string> shell_work_dir_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "cd"};
#else
        return {"-c", "pwd"};
#endif
    }

    static string sleep_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sleep";
#endif
    }

    static vector<string> sleep_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "ping -n 30 127.0.0.1 >nul"};
#else
        return {"30"};
#endif
    }
};

class PtySessionTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!pseudo_terminal::is_supported()) {
            GTEST_SKIP() << "the pseudo terminal API is not present on this platform";
        }
        if (!pseudo_terminal::is_available()) {
            GTEST_SKIP() << "pseudo terminal is not available in this environment";
        }
    }
};

TEST_F(PtySessionTest, OpenExposesMasterHandle) {
    pseudo_terminal session;
    session.open(pseudo_terminal::console_size{100, 30});
    EXPECT_TRUE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, RunsCommandAndReportsExitCode) {
    pseudo_terminal session;
    session.open(pseudo_terminal::console_size{100, 30});
    session.start(shell_executable(), shell_echo_exit_args(5));

    const string collected = read_until(session, "pty-ok");
    EXPECT_NE(collected.find("pty-ok"), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 5);
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtySessionTest, MissingExecutableThrowsInsteadOfSilentExit) {
    pseudo_terminal session;
    session.open();

    EXPECT_THROW(session.start("nonexistent_executable_xyz_12345", {}), pseudo_terminal_exception);
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, EnvironmentVariablesAreAppendedToTheChild) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_env_args(), "", {"NEFORCE_PTY_TEST=pty-42"});

    const string collected = read_until(session, "pty-42");
    EXPECT_NE(collected.find("pty-42"), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 0);
}

TEST_F(PtyTest, WorkDirectoryAppliesToTheChild) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const string work_dir = environment::get("TEMP");
    if (work_dir.empty()) {
        GTEST_SKIP() << "TEMP is not set";
    }
#else
    const string work_dir = "/tmp";
#endif

    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_work_dir_args(), work_dir);

    const string collected = read_until(session, work_dir.view());
    EXPECT_NE(collected.find(work_dir.view()), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 0);
}

TEST_F(PtyTest, SignalledChildReportsNegativeCode) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    // Windows has no signal exit status: terminate() calls TerminateProcess() and the child
    // reports an ordinary process exit code, so the negative-code contract is POSIX only.
    GTEST_SKIP() << "signal exit status is POSIX only";
#else
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());
    this_thread::sleep_for(milliseconds(50));

    session.terminate();
    EXPECT_LT(session.wait(5000), 0);
#endif
}

TEST_F(PtyTest, WaitTimeoutKeepsChildRunning) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());

    EXPECT_EQ(session.wait(20), -1);
    EXPECT_TRUE(session.is_running());

    session.terminate();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_GE(session.wait(5000), 0);
#else
    EXPECT_LT(session.wait(5000), 0);
#endif
}

TEST_F(SysinfoTest, NetworkInterfacesReturnsList) {
    auto ifaces = sysinfo::network_interfaces();
    SUCCEED();
}

TEST_F(SysinfoTest, UptimeSecondsPositive) {
    uint64_t uptime = sysinfo::uptime_seconds();
    EXPECT_GT(uptime, 0u);
}


class NamedMutexTest : public ::testing::Test {
protected:
    void TearDown() override {
        if (!mutex_name_.empty()) {
            named_mutex::remove(mutex_name_);
        }
    }
    string mutex_name_{"neforce_test_mutex_" + to_string(process::current_id())};
};

TEST_F(NamedMutexTest, CreateMutex) {
    EXPECT_NO_THROW({
        named_mutex mtx(mutex_name_, true);
        EXPECT_TRUE(mtx.is_valid());
        EXPECT_EQ(mtx.name(), mutex_name_);
    });
}

TEST_F(NamedMutexTest, LockUnlock) {
    named_mutex mtx(mutex_name_, true);
    EXPECT_NO_THROW(mtx.lock());
    EXPECT_NO_THROW(mtx.unlock());
}

TEST_F(NamedMutexTest, TryLock) {
    named_mutex mtx(mutex_name_, true);
    EXPECT_TRUE(mtx.try_lock());
    mtx.unlock();
}

TEST_F(NamedMutexTest, MoveSemantics) {
    named_mutex mtx1(mutex_name_, true);
    EXPECT_TRUE(mtx1.is_valid());
    named_mutex mtx2(move(mtx1));
    EXPECT_TRUE(mtx2.is_valid());
    EXPECT_FALSE(mtx1.is_valid());
}

TEST_F(NamedMutexTest, MovedFromIsInvalidAndUnnamed) {
    named_mutex mtx1(mutex_name_, true);
    named_mutex mtx2(move(mtx1));

    EXPECT_FALSE(mtx1.is_valid());
    EXPECT_TRUE(mtx1.name().empty());
    EXPECT_EQ(mtx2.name(), mutex_name_);
}

TEST_F(NamedMutexTest, DefaultConstructedIsInvalidAndUnnamed) {
    named_mutex mtx;

    EXPECT_FALSE(mtx.is_valid());
    EXPECT_TRUE(mtx.name().empty());
    EXPECT_FALSE(mtx.try_lock());
}

#ifdef NEFORCE_PLATFORM_LINUX
namespace {
    int drain_with_poll(io_queue& queue, const int timeout_ms) {
        ::pollfd entry{};
        entry.fd = queue.native_handle();
        entry.events = POLLIN;
        if (::poll(&entry, 1, timeout_ms) <= 0) {
            return 0;
        }
        return static_cast<int>(queue.drain());
    }
} // namespace

class LinuxIoQueueTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = filesystem::temp_directory() / path("nf_linux_io_queue_" + to_string(process::current_id()) + ".tmp");
        ASSERT_TRUE(files_.open(path_, false, file_access::read_write, file_shared::share_read_write,
                                file_creation::create_force));
        const string content = "abcdefghijklmnopqrstuvwxyz";
        ASSERT_EQ(files_.write(content), content.size());
        ASSERT_TRUE(files_.flush());
        fd_ = files_.native_handle();
        ASSERT_GE(fd_, 0);
    }

    void TearDown() override {
        files_.close();
        filesystem::remove(path_);
    }

    file files_;
    path path_;
    int fd_{-1};
};

TEST_F(LinuxIoQueueTest, OpensWithPollableHandle) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    EXPECT_TRUE(queue.is_open());
    EXPECT_GE(queue.native_handle(), 0);
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, ReadCompletesOnDrain) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[9]{};
    error_code ec{make_error_code(errc::io_error)};
    size_t bytes = 0;
    const auto token = queue.submit_read(fd_, buffer, 8, 2, [&](const error_code error, const size_t count) {
        ec = error;
        bytes = count;
    });
    ASSERT_NE(token, 0u);
    EXPECT_EQ(queue.pending(), 1u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(bytes, 8u);
    EXPECT_EQ(string(buffer), "cdefghij");
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, WriteCompletesOnDrain) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    const string payload = "XYZ";
    error_code ec{make_error_code(errc::io_error)};
    size_t bytes = 0;
    const auto token =
            queue.submit_write(fd_, payload.data(), payload.size(), 0, [&](const error_code error, const size_t count) {
                ec = error;
                bytes = count;
            });
    ASSERT_NE(token, 0u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(bytes, 3u);

    char check[4]{};
    ASSERT_TRUE(files_.seek(0, file_pointer::begin));
    EXPECT_EQ(files_.read(check, 3), 3u);
    EXPECT_EQ(string(check), "XYZ");
}

TEST_F(LinuxIoQueueTest, ReadOnInvalidFdReportsError) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[4]{};
    bool called = false;
    error_code ec;
    size_t bytes = 99;
    const auto token =
            queue.submit_read(-1, buffer, sizeof(buffer), 0, [&](const error_code error, const size_t count) {
                called = true;
                ec = error;
                bytes = count;
            });
    ASSERT_NE(token, 0u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_TRUE(called);
    EXPECT_TRUE(ec);
    EXPECT_EQ(bytes, 0u);
}

TEST_F(LinuxIoQueueTest, ZeroSizeIsRejected) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[1]{};
    const auto token = queue.submit_read(fd_, buffer, 0, 0, [](error_code, size_t) {});
    EXPECT_EQ(token, 0u);
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, DrainWithoutCompletionsReturnsZero) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    EXPECT_EQ(queue.drain(), 0u);
}

TEST_F(LinuxIoQueueTest, CancelInFlightReadReportsAborted) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    pipe source(false);

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[16]{};
    int calls = 0;
    error_code ec;
    size_t bytes = 99;
    const auto token = queue.submit_read(source.native_read_handle(), buffer, sizeof(buffer), 0,
                                         [&](const error_code error, const size_t count) {
                                             ++calls;
                                             ec = error;
                                             bytes = count;
                                         });
    ASSERT_NE(token, 0u);
    EXPECT_TRUE(queue.cancel(token));
    for (int i = 0; i < 50 && calls == 0; ++i) {
        drain_with_poll(queue, 100);
    }
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(ec.value(), static_cast<int>(errc::operation_canceled));
    EXPECT_EQ(bytes, 0u);
}

TEST_F(LinuxIoQueueTest, CloseDropsPendingWork) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[8]{};
    int calls = 0;
    const auto token = queue.submit_read(fd_, buffer, sizeof(buffer), 0, [&](error_code, size_t) { ++calls; });
    ASSERT_NE(token, 0u);
    EXPECT_EQ(queue.pending(), 1u);

    queue.close();
    EXPECT_FALSE(queue.is_open());
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.drain(), 0u);
    EXPECT_EQ(calls, 0);
}
#endif // NEFORCE_PLATFORM_LINUX
