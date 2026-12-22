#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/cmdline.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <gtest/gtest.h>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <unistd.h>
#endif
using namespace neforce;

namespace {
    struct temporary_config_file {
        string path_;
        static int next_id() {
            static int id = 0;
            return ++id;
        }

        temporary_config_file(const string& extension, const string& content) {
            path_ = environment::temp_directory() + "/neforce_cmdline_cfg_" +
                    to_string(static_cast<int64_t>(process::current_id())) + "_" +
                    to_string(static_cast<int64_t>(next_id())) + extension;
            file output(path(path_), false, file_access::write, file_shared::share_read_write,
                        file_creation::create_force);
            if (output.is_opened()) {
                output.write(content);
                output.flush();
                output.close();
            }
        }

        ~temporary_config_file() {
            if (!path_.empty()) {
                filesystem::remove(path(path_));
            }
        }
    };
} // namespace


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

TEST_F(CmdlineTest, AddDependency_NotPresent_Ignored) {
    cmdline_.add_option("alpha", 0, "Alpha");
    cmdline_.add_option("beta", 0, "Beta");
    cmdline_.add_dependency("alpha", "beta");

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program"}));
    EXPECT_FALSE(cmdline_.has("alpha"));
    EXPECT_FALSE(cmdline_.has("beta"));
}

TEST_F(CmdlineTest, AddConflict_NeitherPresent_Ignored) {
    cmdline_.add_option("verbose", 'v', "Enable verbose output");
    cmdline_.add_option("quiet", 'q', "Enable quiet mode");
    cmdline_.add_conflict("verbose", "quiet");
    cmdline_.set_conflict_behavior(cmdline::conflict_behavior::error);

    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program"}));
    EXPECT_FALSE(cmdline_.has("verbose"));
    EXPECT_FALSE(cmdline_.has("quiet"));
}

TEST_F(CmdlineTest, ManyDependenciesAndConflictsKeepValidation) {
    string first_trigger;
    string first_required;
    string first_conflict;
    for (int i = 0; i < 8; ++i) {
        const string suffix = to_string(static_cast<int64_t>(i));
        const string trigger = "dependency_trigger_option_" + suffix;
        const string required = "dependency_required_option_" + suffix;
        const string conflict = "dependency_conflict_option_" + suffix;
        if (i == 0) {
            first_trigger = trigger;
            first_required = required;
            first_conflict = conflict;
        }
        cmdline_.add_option(trigger, 0, "Trigger");
        cmdline_.add_option(required, 0, "Required");
        cmdline_.add_option(conflict, 0, "Conflict");
        cmdline_.add_dependency(trigger, required);
        cmdline_.add_conflict(trigger, conflict);
    }
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program"}));
    string trigger_arg = "--";
    trigger_arg += first_trigger;
    string required_arg = "--";
    required_arg += first_required;
    string conflict_arg = "--";
    conflict_arg += first_conflict;
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", trigger_arg, conflict_arg}), cmdline_exception);
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", trigger_arg, required_arg, conflict_arg}), cmdline_exception);
}

TEST_F(CmdlineTest, ManyPositionalArgumentsReuseStorage) {
    const string long_argument = string(40, 'p');
    cmdline without_marker;
    without_marker.parse(vector<string>{"program", long_argument, "two", "three", "four", "five", "six"});
    const auto& before = without_marker.positional_args();
    ASSERT_EQ(before.size(), 6u);
    EXPECT_EQ(before[0], long_argument);
    EXPECT_EQ(before[3], "four");
    EXPECT_EQ(before[5], "six");

    cmdline with_marker;
    with_marker.parse(vector<string>{"program", "--", long_argument, "two", "three", "four", "five", "six"});
    const auto& after = with_marker.positional_args();
    ASSERT_EQ(after.size(), 6u);
    EXPECT_EQ(after[0], long_argument);
    EXPECT_EQ(after[3], "four");
    EXPECT_EQ(after[5], "six");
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

TEST_F(CmdlineTest, AddOption_EmptyLongNameFallsBackToShortName) {
    cmdline_.add_option("", 'x', "Short only fallback");
    cmdline_.parse(vector<string>{"program", "-x"});
    EXPECT_TRUE(cmdline_.has("x"));
    EXPECT_EQ(cmdline_.count("x"), 1u);
    EXPECT_EQ(cmdline_.get("x"), "1");
}

TEST_F(CmdlineTest, PrintHelp_LongNamePaddingAndFlags) {
    cmdline_.add_option("this_is_a_very_long_option_name_over_thirty_characters", 0, "Long option description", true,
                        true, "default-long");
    cmdline_.add_option("short", 's', "Short description", false, true);
    EXPECT_NO_THROW(cmdline_.print_help());
}

TEST_F(CmdlineTest, AddDependency_WarningAndIgnoreBehaviors) {
    cmdline_.add_option("alpha", 0, "Alpha");
    cmdline_.add_option("beta", 0, "Beta");
    cmdline_.add_dependency("alpha", "beta");
    cmdline_.set_conflict_behavior(cmdline::conflict_behavior::warning);
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--alpha"}));
    EXPECT_TRUE(cmdline_.has("alpha"));
    EXPECT_FALSE(cmdline_.has("beta"));

    cmdline_.set_conflict_behavior(cmdline::conflict_behavior::ignore);
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--alpha"}));
}

TEST_F(CmdlineTest, ValidatorsRejectUnknownOptions) {
    EXPECT_THROW(cmdline_.add_range_validator("missing", 0, 10), cmdline_exception);
    EXPECT_THROW(cmdline_.add_regex_validator("missing", "[a-z]+"), cmdline_exception);
}

TEST_F(CmdlineTest, RangeValidatorAcceptsExactBoundaryValues) {
    cmdline_.add_option("count", 0, "Count", true);
    cmdline_.add_range_validator("count", 1, 10);
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--count=1"}));
    EXPECT_EQ(cmdline_.get("count"), "1");
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--count=10"}));
    EXPECT_EQ(cmdline_.get("count"), "10");
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--count=0"}), cmdline_exception);
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--count=11"}), cmdline_exception);
}

TEST_F(CmdlineTest, RangeValidatorHandlesOtherOptionsAndInvalidValues) {
    cmdline_.add_option("count", 0, "Count", true);
    cmdline_.add_option("name", 0, "Name", true);
    cmdline_.add_range_validator("count", 1, 10);
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--name=ignored"}));
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--count=abc"}), cmdline_exception);
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--count=11"}), cmdline_exception);
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--count=10"}));
    EXPECT_EQ(cmdline_.get("count"), "10");
}

TEST_F(CmdlineTest, ValidatorsSupportLongOptionNames) {
    const string range_name = "long_range_validator_option_name";
    const string regex_name = "long_regex_validator_option_name";
    cmdline_.add_option(range_name, 0, "Range", true);
    cmdline_.add_option(regex_name, 0, "Regex", true);
    cmdline_.add_range_validator(range_name, 1, 5);
    cmdline_.add_regex_validator(regex_name, "[a-z]+");
    string range_arg = "--";
    range_arg += range_name;
    range_arg += "=3";
    string regex_arg = "--";
    regex_arg += regex_name;
    regex_arg += "=abc";
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", range_arg, regex_arg}));
    EXPECT_EQ(cmdline_.get(range_name), "3");
    EXPECT_EQ(cmdline_.get(regex_name), "abc");
}

TEST_F(CmdlineTest, RegexValidatorReportsMatchLimitAsValidationFailure) {
    cmdline_.add_option("payload", 0, "Payload", true);
    cmdline_.add_regex_validator("payload", "^(a+)+ab$");
    string argument = "--payload=";
    argument += string(40, 'a');
    argument += "ba";
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", argument}), cmdline_exception);
}

TEST_F(CmdlineTest, RegexValidatorHandlesOtherOptionsAndInvalidValues) {
    cmdline_.add_option("email", 0, "Email", true);
    cmdline_.add_option("name", 0, "Name", true);
    cmdline_.add_regex_validator("email", "[a-z]+");
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--name=123"}));
    EXPECT_THROW(cmdline_.parse(vector<string>{"program", "--email=123"}), cmdline_exception);
    EXPECT_NO_THROW(cmdline_.parse(vector<string>{"program", "--email=abc"}));
    EXPECT_EQ(cmdline_.get("email"), "abc");
}

TEST_F(CmdlineTest, LoadConfigIniSectionsAndGlobalSection) {
    temporary_config_file config(".ini", "global_key = gv\n[sec]\nkey = value\nnum = 42\n");
    cmdline_.add_option("key", 0, "Key", true);
    cmdline_.add_option("num", 0, "Number", true);
    cmdline_.add_option("global_key", 0, "Global", true);
    cmdline_.add_option("absent", 0, "Absent", true);
    cmdline_.load_config(config.path_, "sec");
    EXPECT_EQ(cmdline_.get("key"), "value");
    EXPECT_EQ(cmdline_.get("num"), "42");
    EXPECT_FALSE(cmdline_.has("global_key"));
    EXPECT_FALSE(cmdline_.has("absent"));

    cmdline global_only;
    global_only.add_option("global_key", 0, "Global", true);
    global_only.add_option("key", 0, "Key", true);
    global_only.load_config(config.path_, "");
    EXPECT_EQ(global_only.get("global_key"), "gv");
    EXPECT_FALSE(global_only.has("key"));

    cmdline missing_section;
    missing_section.add_option("key", 0, "Key", true);
    missing_section.load_config(config.path_, "no_such_section");
    EXPECT_FALSE(missing_section.has("key"));
}

TEST_F(CmdlineTest, LoadConfigJsonSupportsSectionsAndQuotedStrings) {
    temporary_config_file config(".json", "{\"key\":\"text\",\"num\":42,\"nested\":{\"inner\":\"deep\"},"
                                          "\"flag\":true}");
    cmdline root;
    root.add_option("key", 0, "Key", true);
    root.add_option("num", 0, "Num", true);
    root.add_option("flag", 0, "Flag", true);
    root.load_config(config.path_, "");
    EXPECT_EQ(root.get("key"), "text");
    EXPECT_EQ(root.get("num"), "42");
    EXPECT_EQ(root.get("flag"), "true");

    cmdline nested;
    nested.add_option("inner", 0, "Inner", true);
    nested.load_config(config.path_, "nested");
    EXPECT_EQ(nested.get("inner"), "deep");

    cmdline precedence;
    precedence.add_option("key", 0, "Key", true);
    precedence.parse(vector<string>{"program", "--key=cli"});
    precedence.load_config(config.path_, "");
    EXPECT_EQ(precedence.get("key"), "cli");
}

TEST_F(CmdlineTest, LoadConfigTomlSupportsSectionsAndRoot) {
    temporary_config_file config(".toml", "key = \"text\"\nnum = 42\n[sec]\ninner = \"deep\"\n");
    cmdline root;
    root.add_option("key", 0, "Key", true);
    root.add_option("num", 0, "Num", true);
    root.load_config(config.path_, "");
    EXPECT_EQ(root.get("key"), "text");
    EXPECT_EQ(root.get("num"), "42");

    cmdline section;
    section.add_option("inner", 0, "Inner", true);
    section.load_config(config.path_, "sec");
    EXPECT_EQ(section.get("inner"), "deep");

    cmdline missing_section;
    missing_section.add_option("key", 0, "Key", true);
    missing_section.load_config(config.path_, "missing");
    EXPECT_EQ(missing_section.get("key"), "text");
}

TEST_F(CmdlineTest, LoadConfigYamlSupportsYamlAndYmlExtensions) {
    temporary_config_file yaml_config(".yaml", "key: text\nnum: 42\nsec:\n  inner: deep\n");
    temporary_config_file yml_config(".yml", "key: plain\n");
    cmdline root;
    root.add_option("key", 0, "Key", true);
    root.add_option("num", 0, "Num", true);
    root.load_config(yaml_config.path_, "");
    EXPECT_EQ(root.get("key"), "text");
    EXPECT_EQ(root.get("num"), "42");

    cmdline section;
    section.add_option("inner", 0, "Inner", true);
    section.load_config(yaml_config.path_, "sec");
    EXPECT_EQ(section.get("inner"), "deep");

    cmdline yml;
    yml.add_option("key", 0, "Key", true);
    yml.load_config(yml_config.path_, "");
    EXPECT_EQ(yml.get("key"), "plain");
}

TEST_F(CmdlineTest, LoadConfigJsonEmptyQuotedValueStripsQuotes) {
    temporary_config_file config(".json", "{\"empty\":\"\",\"single\":1,\"other\":\"x\"}");
    cmdline root;
    root.add_option("empty", 0, "Empty", true);
    root.add_option("single", 0, "Single", true);
    root.add_option("other", 0, "Other", true);
    root.load_config(config.path_, "");
    EXPECT_TRUE(root.has("empty"));
    EXPECT_EQ(root.get("empty"), "");
    EXPECT_EQ(root.get("single"), "1");
    EXPECT_EQ(root.get("other"), "x");

    cmdline missing_section;
    missing_section.add_option("empty", 0, "Empty", true);
    missing_section.load_config(config.path_, "no_such_section");
    EXPECT_TRUE(missing_section.has("empty"));
    EXPECT_EQ(missing_section.get("empty"), "");

    temporary_config_file empty_config(".json", "{}");
    cmdline empty_root;
    empty_root.add_option("empty", 0, "Empty", true);
    empty_root.load_config(empty_config.path_, "");
    EXPECT_FALSE(empty_root.has("empty"));
}

TEST_F(CmdlineTest, LoadConfigTomlEmptyQuotedValueStripsQuotes) {
    temporary_config_file config(".toml", "empty = \"\"\nsingle = 1\nother = \"x\"\nscalar = \"value\"\n");
    cmdline root;
    root.add_option("empty", 0, "Empty", true);
    root.add_option("single", 0, "Single", true);
    root.add_option("other", 0, "Other", true);
    root.load_config(config.path_, "");
    EXPECT_TRUE(root.has("empty"));
    EXPECT_EQ(root.get("empty"), "");
    EXPECT_EQ(root.get("single"), "1");
    EXPECT_EQ(root.get("other"), "x");

    cmdline scalar_section;
    scalar_section.add_option("scalar", 0, "Scalar", true);
    scalar_section.load_config(config.path_, "scalar");
    EXPECT_FALSE(scalar_section.has("scalar"));
}

TEST_F(CmdlineTest, LoadConfigYamlEmptyQuotedValueStripsQuotes) {
    temporary_config_file config(".yaml", "empty: \"\"\nsingle: 1\nother: x\nscalar: value\n");
    cmdline root;
    root.add_option("empty", 0, "Empty", true);
    root.add_option("single", 0, "Single", true);
    root.add_option("other", 0, "Other", true);
    root.load_config(config.path_, "");
    EXPECT_TRUE(root.has("empty"));
    EXPECT_EQ(root.get("empty"), "");
    EXPECT_EQ(root.get("single"), "1");
    EXPECT_EQ(root.get("other"), "x");

    cmdline missing_section;
    missing_section.add_option("empty", 0, "Empty", true);
    missing_section.load_config(config.path_, "no_such_section");
    EXPECT_TRUE(missing_section.has("empty"));
    EXPECT_EQ(missing_section.get("empty"), "");

    cmdline scalar_section;
    scalar_section.add_option("scalar", 0, "Scalar", true);
    scalar_section.load_config(config.path_, "scalar");
    EXPECT_FALSE(scalar_section.has("scalar"));

    temporary_config_file sequence_config(".yaml", "- first\n- second\n");
    cmdline sequence_root;
    sequence_root.add_option("item", 0, "Item", true);
    sequence_root.load_config(sequence_config.path_, "section");
    EXPECT_FALSE(sequence_root.has("item"));
}

TEST_F(CmdlineTest, LoadConfigEnvLoadsVariables) {
    temporary_config_file config(".env", "FIRST=alpha\nSECOND=beta\n");
    cmdline_.add_option("FIRST", 0, "First", true);
    cmdline_.add_option("SECOND", 0, "Second", true);
    cmdline_.load_config(config.path_, "");
    EXPECT_EQ(cmdline_.get("FIRST"), "alpha");
    EXPECT_EQ(cmdline_.get("SECOND"), "beta");
}

TEST_F(CmdlineTest, LoadConfigRejectsMissingAndUnsupportedFiles) {
    temporary_config_file config(".txt", "key=value\n");
    EXPECT_THROW(cmdline_.load_config(config.path_, ""), cmdline_exception);
    EXPECT_THROW(cmdline_.load_config(environment::temp_directory() + "/neforce_missing_cmdline_config_xyz.toml", ""),
                 cmdline_exception);
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(CmdlineTest, PrintHelpOptionAtThirtyCharactersWrapsDescription) {
    const string option_name = "abcdefghijklmnopqrstuv";
    cmdline_.add_option(option_name, 0, "MarkerDescription");
    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);
    const int saved_stdout = ::dup(STDOUT_FILENO);
    ASSERT_GE(saved_stdout, 0);
    ASSERT_EQ(::dup2(fds[1], STDOUT_FILENO), STDOUT_FILENO);
    ::close(fds[1]);
    cmdline_.print_help();
    EXPECT_EQ(::dup2(saved_stdout, STDOUT_FILENO), STDOUT_FILENO);
    ::close(saved_stdout);
    string output;
    char buffer[128];
    ssize_t count = 0;
    while ((count = ::read(fds[0], buffer, sizeof(buffer))) > 0) {
        output.append(buffer, static_cast<size_t>(count));
    }
    ::close(fds[0]);
    const string wrapped = option_name + "\n" + string(30, ' ') + "MarkerDescription";
    const string unwrapped = option_name + "MarkerDescription";
    EXPECT_NE(output.view().find(wrapped.view()), string_view::npos) << output.data();
    EXPECT_EQ(output.view().find(unwrapped.view()), string_view::npos) << output.data();
}
#endif

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(CmdlineTest, ParseOsArgsReadsCurrentProcessCommandLine) {
    cmdline parsed;
    try {
        parsed.parse_os_args();
    } catch (const cmdline_exception&) {
    }
    EXPECT_FALSE(parsed.program_name().empty());
}

TEST_F(CmdlineTest, ParseOsArgsDoesNotAppendPhantomPositional) {
    cmdline parsed;
    parsed.add_option("gtest_filter", 0, "GTest filter", true);
    parsed.add_option("gtest_output", 0, "GTest output", true);
    try {
        parsed.parse_os_args();
    } catch (const cmdline_exception&) {
        GTEST_SKIP() << "unrecognized test runner arguments";
    }
    EXPECT_FALSE(parsed.program_name().empty());
    EXPECT_TRUE(parsed.positional_args().empty());
}

TEST_F(CmdlineTest, ParseOsArgsReadsSpawnedChildCommandLines) {
    const string executable = path::current_executable_path().str();
    if (executable.size() > 3000) {
        GTEST_SKIP() << "executable path is too long for the command line boundary checks";
    }
    const string filter = "CmdlineOsArgsChildTest.ParsesSpawnedCommandLine";

    process short_child;
    short_child.set_env("GTEST_FILTER", filter);
    short_child.set_env("GTEST_OUTPUT", "");
    short_child.set_env("NEFORCE_CMDLINE_CHILD_MODE", "short");
    short_child.set_capture_stdout(true);
    short_child.start(executable, {"alpha", "beta", "", "gamma"});
    EXPECT_EQ(short_child.wait(-1), 0);
    EXPECT_NE(short_child.stdout_output().view().find("[  PASSED  ]"), string_view::npos)
            << short_child.stdout_output().data();

    process truncated_child;
    truncated_child.set_env("GTEST_FILTER", filter);
    truncated_child.set_env("GTEST_OUTPUT", "");
    truncated_child.set_env("NEFORCE_CMDLINE_CHILD_MODE", "truncated");
    truncated_child.set_capture_stdout(true);
    truncated_child.start(executable, {"alpha", "beta", string(5000, 'x')});
    EXPECT_EQ(truncated_child.wait(-1), 0);
    EXPECT_NE(truncated_child.stdout_output().view().find("[  PASSED  ]"), string_view::npos)
            << truncated_child.stdout_output().data();
}

TEST(CmdlineOsArgsChildTest, ParsesSpawnedCommandLine) {
    const string mode = environment::get("NEFORCE_CMDLINE_CHILD_MODE");
    if (mode.empty()) {
        GTEST_SKIP() << "only runs in a spawned child process";
    }
    cmdline parsed;
    parsed.parse_os_args();
    EXPECT_FALSE(parsed.program_name().empty());
    const auto& positional = parsed.positional_args();
    ASSERT_EQ(positional.size(), 3u);
    EXPECT_EQ(positional[0], "alpha");
    EXPECT_EQ(positional[1], "beta");
    if (mode == "truncated") {
        ASSERT_FALSE(positional[2].empty());
        EXPECT_EQ(positional[2][0], 'x');
        EXPECT_LT(positional[2].size(), 5000u);
    } else {
        EXPECT_EQ(positional[2], "gamma");
    }
}
#endif
