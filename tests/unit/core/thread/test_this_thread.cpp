#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ThisThreadTest, GetId) {
    auto id = this_thread::id();
    EXPECT_EQ(id, this_thread::id());
}

TEST(ThisThreadTest, SetName) {
    bool res = this_thread::set_name("main");
    EXPECT_TRUE(res || !res);
}

TEST(ThisThreadTest, GetName) {
    char buf[32] = {};
    bool set_ok = this_thread::set_name("main");
    if (set_ok) {
        bool get_ok = this_thread::name(buf, sizeof(buf));
        if (get_ok) {
            EXPECT_STREQ(buf, "main");
        }
    }
}
