#include <NeForce/core/system/cmdline.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
