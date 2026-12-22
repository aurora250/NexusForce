#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <unistd.h>
#    include <fcntl.h>
#endif
using namespace neforce;

namespace {
    struct env_snapshot {
        string name;
        bool existed;
        string value;

        explicit env_snapshot(const string& var_name) :
        name(var_name),
        existed(environment::exists(var_name)) {
            if (existed) {
                value = environment::get(var_name);
            }
        }

        ~env_snapshot() {
            if (existed) {
                environment::set(name, value);
            } else {
                environment::unset(name);
            }
        }
    };
} // namespace


class EnvironmentTest : public ::testing::Test {
protected:
    static constexpr string_view test_var_name = "NEFORCE_TEST_ENV_VAR_12345";
    static constexpr string_view test_var_value = "test_value_67890";
    static constexpr string_view test_var_value_alt = "test_value_alt_11111";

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

TEST_F(EnvironmentTest, AllEnvs_RecordsVariableWithEmptyValue) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "Windows removes variables whose value is empty";
#else
    environment::set(test_var_name, "");
    auto env_map = environment::all_envs();
    EXPECT_TRUE(env_map.count(test_var_name) > 0);
    EXPECT_TRUE(env_map[test_var_name].empty());
#endif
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
    EXPECT_EQ(paths.size(), 1u);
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

TEST_F(EnvironmentTest, CurrentDirectoryThrowsWhenDirectoryWasRemoved) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX directory removal semantics are required";
#else
    const string original_cwd = environment::current_directory();
    const string directory = environment::temp_directory() + "/neforce_env_cwd_" +
                             to_string(static_cast<int64_t>(process::current_id())) + "_" +
                             to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_milli().count()));
    ASSERT_TRUE(filesystem::create_directories(path(directory)));
    ASSERT_EQ(::chdir(directory.data()), 0);
    const bool removed = filesystem::remove_directory(path(directory));
    EXPECT_TRUE(removed);
    EXPECT_THROW(static_cast<void>(environment::current_directory()), system_exception);
    ASSERT_EQ(::chdir(original_cwd.data()), 0);
    EXPECT_EQ(environment::current_directory(), original_cwd);
#endif
}

TEST_F(EnvironmentTest, CurrentUserFallsBackToUsernameAndEmptyWhenUnset) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(environment::current_user().empty());
#else
    env_snapshot user("USER");
    env_snapshot username("USERNAME");
    environment::unset("USER");
    environment::set("USERNAME", "fallback_user");
    EXPECT_EQ(environment::current_user(), "fallback_user");
    environment::unset("USERNAME");
    EXPECT_TRUE(environment::current_user().empty());
    environment::set("USER", "primary_user");
    EXPECT_EQ(environment::current_user(), "primary_user");
#endif
}

TEST_F(EnvironmentTest, TempAndHomeDirectoryUseEnvironmentFallbacks) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(environment::temp_directory().empty());
#else
    env_snapshot tmpdir("TMPDIR");
    env_snapshot temp("TEMP");
    env_snapshot tmp("TMP");
    env_snapshot home("HOME");
    environment::unset("TMPDIR");
    environment::unset("TEMP");
    environment::unset("TMP");
    EXPECT_EQ(environment::temp_directory(), "/tmp");
    environment::set("TMP", "/custom/tmp");
    EXPECT_EQ(environment::temp_directory(), "/custom/tmp");
    environment::set("TEMP", "/custom/temp");
    EXPECT_EQ(environment::temp_directory(), "/custom/temp");
    environment::set("TMPDIR", "/custom/tmpdir");
    EXPECT_EQ(environment::temp_directory(), "/custom/tmpdir");

    environment::unset("HOME");
    EXPECT_TRUE(environment::home_directory().empty());
    environment::set("HOME", "/custom/home");
    EXPECT_EQ(environment::home_directory(), "/custom/home");
#endif
}

TEST_F(EnvironmentTest, AppAndConfigDirectoriesRespectXdgAndHome) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "XDG and HOME environment variables are POSIX only";
#else
    env_snapshot data_home("XDG_DATA_HOME");
    env_snapshot config_home("XDG_CONFIG_HOME");
    env_snapshot home("HOME");
    environment::set("HOME", "/custom/home");

    environment::set("XDG_DATA_HOME", "/custom/data");
    EXPECT_EQ(environment::app_data_directory(), "/custom/data");
    environment::set("XDG_DATA_HOME", "");
    EXPECT_EQ(environment::app_data_directory(), "/custom/home/.local/share");
    environment::set("HOME", "");
    EXPECT_TRUE(environment::app_data_directory().empty());

    environment::set("HOME", "/custom/home");
    environment::set("XDG_CONFIG_HOME", "/custom/config");
    EXPECT_EQ(environment::config_directory(), "/custom/config");
    environment::set("XDG_CONFIG_HOME", "");
    EXPECT_EQ(environment::config_directory(), "/custom/home/.config");
    environment::set("HOME", "");
    EXPECT_TRUE(environment::config_directory().empty());
#endif
}
