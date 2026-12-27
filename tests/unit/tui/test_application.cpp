#include <NeForce/tui/application.hpp>
#include <NeForce/tui/headless.hpp>
#include <helper/tui.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <fcntl.h>
#    include <unistd.h>
#endif
using namespace test;
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct app_probe {
        int setup_calls = 0;
        int animation_calls = 0;
        int child_animation_calls = 0;
        milliseconds last_delta{-1};
        int nested_run = -1;
        bool shortcuts_present = false;
        bool selection_has = true;
        string selection_text_value = "unset";
        bool copy_ok = true;
        bool check_nested_run = false;
        bool schedule_quit = true;
        bool use_static_request_quit = false;
        int exit_code = 0;
        bool request_quit_result = false;
        bool handled_animation = false;
        bool suspend_first = false;
        bool suspended_during = false;
        bool suspend_second = true;
        bool suspend_direct_while_suspended = false;
        bool resume_first = false;
        bool suspended_after = true;
        bool resume_second = true;
        bool quit_requested = false;
        bool first_ctrl_c = false;
        bool second_ctrl_c = false;
        bool redraw_ok = false;
        bool dispatch_redraw_first = false;
        bool schedule_second = false;
        bool pending_after_first = false;
        int quit_hint_calls = 0;
        bool last_hint = false;
        int quit_hint_true_calls = 0;
    };

    struct quit_timer_root : component_base {
        application* app;
        app_probe* probe;

        quit_timer_root(application* a, app_probe* p) :
        app(a),
        probe(p) {}

        void setup() override {
            ++probe->setup_calls;
            probe->shortcuts_present = app->shortcuts() != nullptr;
            probe->selection_has = application::has_selection();
            probe->selection_text_value = application::selection_text();
            probe->copy_ok = application::copy_selection();
            if (probe->check_nested_run) {
                probe->nested_run = app->run();
            }
            if (probe->schedule_quit && ctx_ != nullptr) {
                ctx_->schedule_timer(0, [this] {
                    if (probe->use_static_request_quit) {
                        probe->request_quit_result = application::request_quit(probe->exit_code);
                    } else {
                        app->quit(probe->exit_code);
                    }
                });
            }
        }

        element render() override { return element::text("app"); }
    };

    struct anim_child : component_base {
        app_probe* probe;

        explicit anim_child(app_probe* p) :
        probe(p) {}

        element render() override { return element::text("c"); }

        void on_animation(milliseconds) override { ++probe->child_animation_calls; }
    };

    struct animation_root : component_base {
        application* app;
        app_probe* probe;

        animation_root(application* a, app_probe* p) :
        app(a),
        probe(p) {
            add_child(make_unique<anim_child>(p));
        }

        element render() override { return element::text("anim"); }

        void on_animation(const milliseconds delta) override {
            ++probe->animation_calls;
            probe->last_delta = delta;
            if (probe->handled_animation) {
                return;
            }
            probe->handled_animation = true;
            probe->suspend_first = application::suspend_current();
            probe->suspended_during = app->suspended();
            probe->suspend_second = application::suspend_current();
            app->suspend();
            probe->suspend_direct_while_suspended = app->suspended();
            probe->resume_first = application::resume_current();
            probe->suspended_after = app->suspended();
            app->resume();
            probe->resume_second = application::resume_current();
            probe->quit_requested = application::request_quit(probe->exit_code);
        }
    };

    struct shortcut_root : component_base {
        application* app;
        app_probe* probe;

        shortcut_root(application* a, app_probe* p) :
        app(a),
        probe(p) {}

        element render() override { return element::text("shortcut"); }

        void setup() override {
            ++probe->setup_calls;
            probe->shortcuts_present = app->shortcuts() != nullptr;
            if (probe->dispatch_redraw_first) {
                probe->redraw_ok = app->shortcuts()->dispatch(make_char(U'l', key_modifier::ctrl));
            }
            probe->first_ctrl_c = app->shortcuts()->dispatch(make_char(U'c', key_modifier::ctrl));
            probe->pending_after_first = app->quit_pending();
            if (probe->schedule_second && ctx_ != nullptr) {
                ctx_->schedule_timer(0, [this] {
                    probe->second_ctrl_c = app->shortcuts()->dispatch(make_char(U'c', key_modifier::ctrl));
                });
            }
        }
    };

#ifdef NEFORCE_PLATFORM_POSIX
    struct app_stdio_guard {
        int saved_in = -1;
        int saved_out = -1;
        int write_fd = -1;
        int null_fd = -1;
        bool restored = false;

        app_stdio_guard() {
            int fds[2];
            if (::pipe(fds) == 0) {
                saved_in = ::dup(STDIN_FILENO);
                if (saved_in >= 0) {
                    ::dup2(fds[0], STDIN_FILENO);
                }
                ::close(fds[0]);
                write_fd = fds[1];
            }
            saved_out = ::dup(STDOUT_FILENO);
            null_fd = ::open("/dev/null", O_WRONLY);
            if (saved_out >= 0 && null_fd >= 0) {
                ::dup2(null_fd, STDOUT_FILENO);
            }
        }

        ~app_stdio_guard() { restore(); }

        void restore() {
            if (restored) {
                return;
            }
            restored = true;
            if (saved_out >= 0) {
                ::dup2(saved_out, STDOUT_FILENO);
                ::close(saved_out);
            }
            if (null_fd >= 0) {
                ::close(null_fd);
            }
            if (saved_in >= 0) {
                ::dup2(saved_in, STDIN_FILENO);
                ::close(saved_in);
            }
            if (write_fd >= 0) {
                ::close(write_fd);
            }
        }
    };
#endif
} // namespace


TEST(TuiApplicationTest, SuspendAndResumeAreSafeWithoutRunning) {
    application app;
    EXPECT_FALSE(app.suspended());
    EXPECT_NO_THROW(app.suspend());
    EXPECT_FALSE(app.suspended());
    EXPECT_NO_THROW(app.resume());
    EXPECT_FALSE(app.suspended());
}

TEST(TuiApplicationTest, RunWithoutComponentIsRejected) {
    application app;
    EXPECT_EQ(app.run(), 1);
}

TEST(TuiApplicationTest, FluentConfigurationAndStaticHelpersWithoutSession) {
    application app;
    EXPECT_EQ(&app.with_theme(light_theme), &app);
    EXPECT_EQ(&app.with_fps(0), &app);
    EXPECT_EQ(&app.with_title("title"), &app);
    EXPECT_EQ(&app.with_two_stage_quit(false), &app);
    EXPECT_EQ(&app.on_quit_hint([](bool) {}), &app);
    EXPECT_EQ(app.shortcuts(), nullptr);
    EXPECT_FALSE(application::suspend_current());
    EXPECT_FALSE(application::resume_current());
    EXPECT_FALSE(application::request_quit(3));
    EXPECT_FALSE(application::has_selection());
    EXPECT_TRUE(application::selection_text().empty());
    EXPECT_FALSE(application::copy_selection());
}

TEST(TuiApplicationTest, StaticHelpersDelegateToActiveReconciler) {
    fixed_root holder;
    holder.content = element::text("hello");
    headless app(&holder, 10, 2);
    app.render();
    EXPECT_FALSE(application::has_selection());
    EXPECT_TRUE(application::selection_text().empty());
    EXPECT_FALSE(application::copy_selection());
}

TEST(TuiApplicationTest, RunZeroFpsTimerQuitAndNestedRunRejected) {
#ifdef NEFORCE_PLATFORM_POSIX
    app_stdio_guard guard;
    app_probe probe;
    probe.exit_code = 7;
    probe.check_nested_run = true;
    probe.use_static_request_quit = true;
    application app;
    app.with_theme(light_theme).with_fps(0).with_title("probe").with_component<quit_timer_root>(&app, &probe);
    const int code = app.run();
    guard.restore();
    EXPECT_EQ(code, 7);
    EXPECT_EQ(probe.setup_calls, 1);
    EXPECT_EQ(probe.nested_run, 1);
    EXPECT_TRUE(probe.request_quit_result);
    EXPECT_TRUE(probe.shortcuts_present);
    EXPECT_FALSE(probe.selection_has);
    EXPECT_TRUE(probe.selection_text_value.empty());
    EXPECT_FALSE(probe.copy_ok);
    EXPECT_FALSE(app.suspended());
#else
    GTEST_SKIP() << "stdin redirection requires POSIX";
#endif
}

TEST(TuiApplicationTest, RunQuitBeforeLoopKeepsExitCode) {
#ifdef NEFORCE_PLATFORM_POSIX
    app_stdio_guard guard;
    app_probe probe;
    probe.schedule_quit = false;
    application app;
    app.with_fps(60).with_component<quit_timer_root>(&app, &probe);
    app.quit(42);
    const int code = app.run();
    guard.restore();
    EXPECT_EQ(code, 42);
    EXPECT_EQ(probe.setup_calls, 1);
#else
    GTEST_SKIP() << "stdin redirection requires POSIX";
#endif
}

TEST(TuiApplicationTest, FrameTickDrivesAnimationAndSuspendResume) {
#ifdef NEFORCE_PLATFORM_POSIX
    app_stdio_guard guard;
    app_probe probe;
    probe.exit_code = 9;
    application app;
    app.with_fps(1000000).with_component<animation_root>(&app, &probe);
    const int code = app.run();
    guard.restore();
    EXPECT_EQ(code, 9);
    EXPECT_GE(probe.animation_calls, 1);
    EXPECT_GE(probe.child_animation_calls, 1);
    EXPECT_EQ(probe.last_delta, milliseconds{1});
    EXPECT_TRUE(probe.suspend_first);
    EXPECT_TRUE(probe.suspended_during);
    EXPECT_FALSE(probe.suspend_second);
    EXPECT_TRUE(probe.suspend_direct_while_suspended);
    EXPECT_TRUE(probe.resume_first);
    EXPECT_FALSE(probe.suspended_after);
    EXPECT_FALSE(probe.resume_second);
    EXPECT_TRUE(probe.quit_requested);
    EXPECT_FALSE(app.suspended());
#else
    GTEST_SKIP() << "stdin redirection requires POSIX";
#endif
}

TEST(TuiApplicationTest, TwoStageQuitRequiresConfirmation) {
#ifdef NEFORCE_PLATFORM_POSIX
    app_stdio_guard guard;
    app_probe probe;
    probe.schedule_second = true;
    application app;
    app.with_fps(0)
            .with_two_stage_quit(true)
            .on_quit_hint([&](const bool pending) {
                ++probe.quit_hint_calls;
                probe.last_hint = pending;
                if (pending) {
                    ++probe.quit_hint_true_calls;
                }
            })
            .with_component<shortcut_root>(&app, &probe);
    const int code = app.run();
    guard.restore();
    EXPECT_EQ(code, 130);
    EXPECT_TRUE(probe.shortcuts_present);
    EXPECT_TRUE(probe.first_ctrl_c);
    EXPECT_TRUE(probe.second_ctrl_c);
    EXPECT_TRUE(probe.pending_after_first);
    EXPECT_TRUE(app.quit_pending());
    EXPECT_EQ(probe.quit_hint_calls, 1);
    EXPECT_EQ(probe.quit_hint_true_calls, 1);
    EXPECT_TRUE(probe.last_hint);
#else
    GTEST_SKIP() << "stdin redirection requires POSIX";
#endif
}

TEST(TuiApplicationTest, SingleStageQuitAndRedrawShortcut) {
#ifdef NEFORCE_PLATFORM_POSIX
    app_stdio_guard guard;
    app_probe probe;
    probe.dispatch_redraw_first = true;
    probe.schedule_second = false;
    application app;
    app.with_fps(0).with_two_stage_quit(false).with_component<shortcut_root>(&app, &probe);
    const int code = app.run();
    guard.restore();
    EXPECT_EQ(code, 130);
    EXPECT_TRUE(probe.shortcuts_present);
    EXPECT_TRUE(probe.redraw_ok);
    EXPECT_TRUE(probe.first_ctrl_c);
    EXPECT_FALSE(probe.pending_after_first);
    EXPECT_FALSE(app.quit_pending());
    EXPECT_EQ(probe.quit_hint_calls, 0);
#else
    GTEST_SKIP() << "stdin redirection requires POSIX";
#endif
}
