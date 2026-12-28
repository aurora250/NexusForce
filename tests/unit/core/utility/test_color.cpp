#include <NeForce/core/utility/color.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    bool color_equal(const color& c1, const color& c2) {
        return c1.R() == c2.R() && c1.G() == c2.G() && c1.B() == c2.B() && c1.A() == c2.A();
    }
} // namespace


TEST(ColorTest, DefaultConstructor) {
    color c;
    EXPECT_EQ(c.R(), 0);
    EXPECT_EQ(c.G(), 0);
    EXPECT_EQ(c.B(), 0);
    EXPECT_EQ(c.A(), 255);
    EXPECT_TRUE(c.is_opaque());
    EXPECT_FALSE(c.is_transparent());
}

TEST(ColorTest, GrayConstructor) {
    color c(128);
    EXPECT_EQ(c.R(), 128);
    EXPECT_EQ(c.G(), 128);
    EXPECT_EQ(c.B(), 128);
    EXPECT_EQ(c.A(), 255);
}

TEST(ColorTest, GrayWithAlphaConstructor) {
    color c(200, 100);
    EXPECT_EQ(c.R(), 200);
    EXPECT_EQ(c.G(), 200);
    EXPECT_EQ(c.B(), 200);
    EXPECT_EQ(c.A(), 100);
}

TEST(ColorTest, RGBConstructor) {
    color c(10, 20, 30);
    EXPECT_EQ(c.R(), 10);
    EXPECT_EQ(c.G(), 20);
    EXPECT_EQ(c.B(), 30);
    EXPECT_EQ(c.A(), 255);
}

TEST(ColorTest, RGBAConstructor) {
    color c(5, 15, 25, 200);
    EXPECT_EQ(c.R(), 5);
    EXPECT_EQ(c.G(), 15);
    EXPECT_EQ(c.B(), 25);
    EXPECT_EQ(c.A(), 200);
}

TEST(ColorTest, ClampingOnConstruction) {
    color c(-10, 300, 128, -5);
    EXPECT_EQ(c.R(), 0);
    EXPECT_EQ(c.G(), 255);
    EXPECT_EQ(c.B(), 128);
    EXPECT_EQ(c.A(), 0);
}

TEST(ColorTest, HexStringConstructor6Digit) {
    color c(string_view("FF8000"));
    EXPECT_EQ(c.R(), 255);
    EXPECT_EQ(c.G(), 128);
    EXPECT_EQ(c.B(), 0);
    EXPECT_EQ(c.A(), 255);
}

TEST(ColorTest, HexStringConstructor8Digit) {
    color c(string_view("102030CC"));
    EXPECT_EQ(c.R(), 16);
    EXPECT_EQ(c.G(), 32);
    EXPECT_EQ(c.B(), 48);
    EXPECT_EQ(c.A(), 204);
}

TEST(ColorTest, HexStringConstructorWithHash) {
    color c("#ABCDEF01");
    EXPECT_EQ(c.R(), 0xAB);
    EXPECT_EQ(c.G(), 0xCD);
    EXPECT_EQ(c.B(), 0xEF);
    EXPECT_EQ(c.A(), 0x01);
}

TEST(ColorTest, InvalidHexStringThrows) {
    EXPECT_THROW(color(string_view("ZZZ")), value_exception);
    EXPECT_THROW(color(string_view("12345")), value_exception);
}

TEST(ColorTest, CopyConstructor) {
    color c1(1, 2, 3, 4);
    color c2(c1);
    EXPECT_TRUE(color_equal(c2, c1));
}

TEST(ColorTest, MoveConstructor) {
    color c1(50, 60, 70, 80);
    color c2(move(c1));
    EXPECT_EQ(c2.R(), 50);
    EXPECT_EQ(c2.G(), 60);
    EXPECT_EQ(c2.B(), 70);
    EXPECT_EQ(c2.A(), 80);
    EXPECT_EQ(c1.R(), 0);
    EXPECT_EQ(c1.G(), 0);
    EXPECT_EQ(c1.B(), 0);
    EXPECT_EQ(c1.A(), 255);
}

TEST(ColorTest, MoveAssignment) {
    color c1(11, 22, 33, 44);
    color c2(99, 88, 77, 66);
    c2 = move(c1);
    EXPECT_EQ(c2.R(), 11);
    EXPECT_EQ(c2.A(), 44);
    c2 = move(c2);
    EXPECT_EQ(c2.R(), 11);
}

TEST(ColorTest, Accessors) {
    color c(10, 20, 30, 40);
    EXPECT_EQ(c.R(), 10);
    EXPECT_EQ(c.G(), 20);
    EXPECT_EQ(c.B(), 30);
    EXPECT_EQ(c.A(), 40);
}

TEST(ColorTest, SetR) {
    color c;
    c.setR(128);
    EXPECT_EQ(c.R(), 128);
    c.setR(300);
    EXPECT_EQ(c.R(), 255);
    c.setR(-1);
    EXPECT_EQ(c.R(), 0);
}

TEST(ColorTest, SetG) {
    color c;
    c.setG(90);
    EXPECT_EQ(c.G(), 90);
    c.setG(-10);
    EXPECT_EQ(c.G(), 0);
}

TEST(ColorTest, SetB) {
    color c;
    c.setB(200);
    EXPECT_EQ(c.B(), 200);
    c.setB(256);
    EXPECT_EQ(c.B(), 255);
}

TEST(ColorTest, SetA) {
    color c;
    c.setA(150);
    EXPECT_EQ(c.A(), 150);
    c.setA(255);
    EXPECT_EQ(c.A(), 255);
    c.setA(0);
    EXPECT_EQ(c.A(), 0);
}

TEST(ColorTest, SetColorRGB) {
    color c;
    c.set_color(1, 2, 3);
    EXPECT_EQ(c.R(), 1);
    EXPECT_EQ(c.G(), 2);
    EXPECT_EQ(c.B(), 3);
    EXPECT_EQ(c.A(), 255);
}

TEST(ColorTest, SetColorRGBA) {
    color c;
    c.set_color(5, 6, 7, 8);
    EXPECT_EQ(c.R(), 5);
    EXPECT_EQ(c.G(), 6);
    EXPECT_EQ(c.B(), 7);
    EXPECT_EQ(c.A(), 8);
}

TEST(ColorTest, SetGray) {
    color c;
    c.set_gray(77);
    EXPECT_EQ(c.R(), 77);
    EXPECT_EQ(c.G(), 77);
    EXPECT_EQ(c.B(), 77);
    EXPECT_EQ(c.A(), 255);
    c.set_gray(22, 33);
    EXPECT_EQ(c.R(), 22);
    EXPECT_EQ(c.A(), 33);
}

TEST(ColorTest, SetOpacity) {
    color c;
    c.set_opacity(0.5);
    EXPECT_EQ(c.A(), 128);
    c.set_opacity(1.0);
    EXPECT_EQ(c.A(), 255);
    c.set_opacity(0.0);
    EXPECT_EQ(c.A(), 0);
    c.set_opacity(1.5);
    EXPECT_EQ(c.A(), 255);
    c.set_opacity(-0.1);
    EXPECT_EQ(c.A(), 0);
}

TEST(ColorTest, OpacityProperty) {
    color c(0, 0, 0, 200);
    EXPECT_NEAR(c.opacity(), 200 / 255.0, 0.01);
}

TEST(ColorTest, TransparentOpaque) {
    EXPECT_FALSE(color().is_transparent());
    EXPECT_TRUE(color().is_opaque());
    color clear(0, 0, 0, 0);
    EXPECT_TRUE(clear.is_transparent());
    EXPECT_FALSE(clear.is_opaque());
}

TEST(ColorTest, NamedColors) {
    EXPECT_TRUE(color_equal(color::black(), color(0, 0, 0, 255)));
    EXPECT_TRUE(color_equal(color::white(), color(255, 255, 255, 255)));
    EXPECT_TRUE(color_equal(color::gray(), color(128, 128, 128, 255)));
    EXPECT_TRUE(color_equal(color::red(), color(255, 0, 0, 255)));
    EXPECT_TRUE(color_equal(color::green(), color(0, 255, 0, 255)));
    EXPECT_TRUE(color_equal(color::blue(), color(0, 0, 255, 255)));
    EXPECT_TRUE(color_equal(color::yellow(), color(255, 255, 0, 255)));
    EXPECT_TRUE(color_equal(color::magenta(), color(255, 0, 255, 255)));
    EXPECT_TRUE(color_equal(color::cyan(), color(0, 255, 255, 255)));
    EXPECT_TRUE(color_equal(color::transparent(), color(0, 0, 0, 0)));
}

TEST(ColorTest, Lerp) {
    color from(0, 0, 0, 255);
    color to(100, 200, 50, 100);
    auto mid = color::lerp(from, to, 0.5);
    EXPECT_EQ(mid.R(), 50);
    EXPECT_EQ(mid.G(), 100);
    EXPECT_EQ(mid.B(), 25);
    EXPECT_EQ(mid.A(), 178);

    auto zero = color::lerp(from, to, 0.0);
    EXPECT_TRUE(color_equal(zero, from));

    auto one = color::lerp(from, to, 1.0);
    EXPECT_TRUE(color_equal(one, to));

    auto over = color::lerp(from, to, 2.0);
    EXPECT_TRUE(color_equal(over, to));
}

TEST(ColorTest, BlendOpaqueOverOpaque) {
    color fg(100, 0, 0, 255);
    color bg(0, 100, 0, 255);
    auto result = fg.blend(bg);
    EXPECT_TRUE(color_equal(result, fg));
}

TEST(ColorTest, BlendTransparentFg) {
    color fg(0, 0, 0, 0);
    color bg(10, 20, 30, 255);
    EXPECT_TRUE(color_equal(fg.blend(bg), bg));
}

TEST(ColorTest, BlendHalfTransparent) {
    color fg(255, 0, 0, 128);
    color bg(0, 255, 0, 255);
    auto res = fg.blend(bg);
    EXPECT_EQ(res.R(), 128);
    EXPECT_EQ(res.G(), 127);
    EXPECT_EQ(res.B(), 0);
    EXPECT_EQ(res.A(), 255);
}

TEST(ColorTest, Addition) {
    color c1(10, 20, 30, 40);
    color c2(5, 5, 5, 5);
    auto sum = c1 + c2;
    EXPECT_EQ(sum.R(), 15);
    EXPECT_EQ(sum.G(), 25);
    EXPECT_EQ(sum.B(), 35);
    EXPECT_EQ(sum.A(), 45);
}

TEST(ColorTest, Subtraction) {
    color c1(50, 60, 70, 80);
    color c2(10, 20, 30, 40);
    auto diff = c1 - c2;
    EXPECT_EQ(diff.R(), 40);
    EXPECT_EQ(diff.G(), 40);
    EXPECT_EQ(diff.B(), 40);
    EXPECT_EQ(diff.A(), 40);
}

TEST(ColorTest, MultiplyByDouble) {
    color c(100, 100, 100, 200);
    auto scaled = c * 0.5;
    EXPECT_EQ(scaled.R(), 50);
    EXPECT_EQ(scaled.G(), 50);
    EXPECT_EQ(scaled.B(), 50);
    EXPECT_EQ(scaled.A(), 100);
}

TEST(ColorTest, MultiplyByInt) {
    color c(10, 20, 30, 40);
    auto scaled = c * 2;
    EXPECT_EQ(scaled.R(), 20);
    EXPECT_EQ(scaled.G(), 40);
    EXPECT_EQ(scaled.B(), 60);
    EXPECT_EQ(scaled.A(), 80);
}

TEST(ColorTest, ScalarColorMultiply) {
    color c(10, 20, 30, 40);
    auto r1 = 0.5 * c;
    auto r2 = 3 * c;
    EXPECT_TRUE(color_equal(r1, c * 0.5));
    EXPECT_TRUE(color_equal(r2, c * 3));
}

TEST(ColorTest, AddAssign) {
    color c(1, 2, 3, 4);
    c += color(1, 1, 1, 1);
    EXPECT_EQ(c.R(), 2);
    c += color(254, 254, 254, 254);
    EXPECT_EQ(c.R(), 255);
}

TEST(ColorTest, SubAssign) {
    color c(100, 100, 100, 100);
    c -= color(50, 60, 70, 80);
    EXPECT_EQ(c.R(), 50);
    c -= color(100, 0, 0, 0);
    EXPECT_EQ(c.R(), 0);
}

TEST(ColorTest, MulAssign) {
    color c(200, 100, 50, 128);
    c *= 0.5;
    EXPECT_EQ(c.R(), 100);
    EXPECT_EQ(c.A(), 64);
}

TEST(ColorTest, Equality) {
    color a(10, 20, 30, 40);
    color b(10, 20, 30, 40);
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a != b);
    color c(10, 20, 30, 41);
    EXPECT_FALSE(a == c);
}

TEST(ColorTest, LessThan) {
    color a(1, 2, 3, 4);
    color b(1, 2, 3, 5);
    EXPECT_TRUE(a < b);
    color c(1, 2, 4, 0);
    EXPECT_TRUE(a < c);
    color d(1, 3, 2, 0);
    EXPECT_TRUE(a < d);
    color e(2, 1, 1, 1);
    EXPECT_TRUE(a < e);
}

TEST(ColorTest, GrayValue) {
    color red(255, 0, 0);
    double expected_red = 0.299 * 255 + 0.587 * 0 + 0.114 * 0;
    EXPECT_NEAR(red.gray_value(), expected_red, 0.01);

    color white(255, 255, 255);
    EXPECT_NEAR(white.gray_value(), 255.0, 0.01);
}

TEST(ColorTest, ToString) {
    color c(0x12, 0x34, 0x56, 0x78);
    EXPECT_EQ(c.to_string(), "12345678");
    color c2(0, 0, 0, 255);
    EXPECT_EQ(c2.to_string(), "000000FF");
}

TEST(ColorTest, ParseValid) {
    auto c = color::parse("AABBCC");
    EXPECT_EQ(c.R(), 0xAA);
    EXPECT_EQ(c.G(), 0xBB);
    EXPECT_EQ(c.B(), 0xCC);
    EXPECT_EQ(c.A(), 255);
}

TEST(ColorTest, ParseWithHash) {
    auto c = color::parse("#aabbccdd");
    EXPECT_EQ(c.R(), 0xAA);
    EXPECT_EQ(c.A(), 0xDD);
}

TEST(ColorTest, ParseInvalidThrows) {
    EXPECT_THROW(color::parse("12345"), value_exception);
    EXPECT_THROW(color::parse("GGGGGG"), value_exception);
}

TEST(ColorTest, ToAnsi256Black) {
    color black = color::black();
    EXPECT_EQ(black.to_ansi_256(), 16);
}

TEST(ColorTest, ToAnsi256White) {
    color white = color::white();
    EXPECT_EQ(white.to_ansi_256(), 231);
}

TEST(ColorTest, ToAnsi256PureRed) {
    color red = color::red();
    int idx = red.to_ansi_256();
    EXPECT_EQ(idx, 196);
}

TEST(ColorTest, ToAnsi256Green) {
    color green(0, 255, 0);
    int idx = green.to_ansi_256();
    EXPECT_EQ(idx, 46);
}

TEST(ColorTest, ToAnsi256Gray) {
    color gray(100, 100, 100);
    int idx = gray.to_ansi_256();
    EXPECT_EQ(idx, 241);
}

TEST(ColorTest, ToAnsiBasicRed) {
    color red = color::red();
    EXPECT_EQ(red.to_ansi_basic(false), 31);
    EXPECT_EQ(red.to_ansi_basic(true), 41);
}

TEST(ColorTest, ToAnsiBasicGray) {
    color dark(0, 0, 0);
    EXPECT_EQ(dark.to_ansi_basic(false), 30);
    color medium(128, 128, 128);
    EXPECT_EQ(medium.to_ansi_basic(false), 37);
}

TEST(ColorTest, ToAnsiForeground) {
    color red = color::red();
    auto fg = red.to_ansi_foreground(true);
    EXPECT_EQ(fg.value(), 4046);
    auto fg_basic = red.to_ansi_foreground(false);
    EXPECT_EQ(fg_basic.value(), 31);
}

TEST(ColorTest, ToAnsiBackground) {
    color red = color::red();
    auto bg = red.to_ansi_background(true);
    EXPECT_EQ(bg.value(), 5046);
    auto bg_basic = red.to_ansi_background(false);
    EXPECT_EQ(bg_basic.value(), 41);
}

TEST(ColorTest, ToInteger32) {
    color c(255, 0, 0);
    EXPECT_EQ(c.to_integer32(true).value(), 196);
    EXPECT_EQ(c.to_integer32(false).value(), 31);
}

TEST(ColorTest, ToPremultiplied) {
    color c(100, 100, 100, 100);
    auto pm = c.to_premultiplied();
    EXPECT_NEAR(pm.R(), 39, 1);
    EXPECT_NEAR(pm.G(), 39, 1);
    EXPECT_NEAR(pm.B(), 39, 1);
    EXPECT_EQ(pm.A(), 100);
}

TEST(ColorTest, FromPremultiplied) {
    color pm(39, 39, 39, 100);
    auto straight = pm.from_premultiplied();
    EXPECT_NEAR(straight.R(), 99, 1);
    EXPECT_NEAR(straight.G(), 99, 1);
    EXPECT_NEAR(straight.B(), 99, 1);
    EXPECT_EQ(straight.A(), 100);
}

TEST(ColorTest, PremultipliedRoundTrip) {
    color original(200, 150, 50, 200);
    auto pm = original.to_premultiplied();
    auto back = pm.from_premultiplied();
    EXPECT_TRUE(color_equal(back, original));
}

TEST(ColorTest, Hash) {
    color c1(10, 20, 30, 40);
    color c2(10, 20, 30, 40);
    EXPECT_EQ(c1.to_hash(), c2.to_hash());
    color c3(10, 20, 30, 41);
    EXPECT_NE(c1.to_hash(), c3.to_hash());
}

TEST(ColorTest, Swap) {
    color a(1, 2, 3, 4);
    color b(5, 6, 7, 8);
    a.swap(b);
    EXPECT_EQ(a.R(), 5);
    EXPECT_EQ(b.R(), 1);
    EXPECT_EQ(a.A(), 8);
    EXPECT_EQ(b.A(), 4);
}

TEST(ColorTest, ANSIConversionCoversEveryColorFamilyAndGrayBoundary) {
    EXPECT_EQ(color(200, 150, 150).to_ansi_basic(false), 37);
    EXPECT_EQ(color(150, 200, 150).to_ansi_basic(false), 37);
    EXPECT_EQ(color(150, 150, 200).to_ansi_basic(false), 37);
    EXPECT_EQ(color(200, 200, 100).to_ansi_basic(false), 33);
    EXPECT_EQ(color(200, 100, 200).to_ansi_basic(false), 35);
    EXPECT_EQ(color(100, 200, 200).to_ansi_basic(false), 36);
    EXPECT_EQ(color(64).to_ansi_basic(false), 37);
    EXPECT_EQ(color(192).to_ansi_basic(false), 37);
    EXPECT_EQ(color(255).to_ansi_basic(false), 37);
    EXPECT_EQ(color(200, 200, 100).to_ansi_basic(true), 43);
    EXPECT_EQ(color(200, 100, 200).to_ansi_basic(true), 45);
    EXPECT_EQ(color(100, 200, 200).to_ansi_basic(true), 46);

    EXPECT_EQ(color(4).to_ansi_256(), 16);
    EXPECT_EQ(color(8, 8, 8).to_ansi_256(), 232);
    EXPECT_EQ(color(115, 0, 0).to_ansi_256(), 52);
    EXPECT_EQ(color(250).to_ansi_256(), 231);
    EXPECT_EQ(color(248).to_ansi_256(), 255);
    EXPECT_EQ(color(220, 128, 200).to_ansi_basic(false), 31);
    EXPECT_EQ(color(220, 200, 128).to_ansi_basic(false), 31);
    EXPECT_EQ(color(128, 220, 200).to_ansi_basic(false), 32);
    EXPECT_EQ(color(200, 220, 128).to_ansi_basic(false), 32);
    EXPECT_EQ(color(128, 200, 220).to_ansi_basic(false), 34);
    EXPECT_EQ(color(200, 128, 220).to_ansi_basic(false), 34);
    EXPECT_FALSE(color(1, 2, 3, 4) < color(1, 2, 3, 4));
    EXPECT_EQ(color(0, 0, 0, 0).from_premultiplied().A(), 0);
    const color from(0, 0, 0, 255);
    const color to(100, 200, 50, 100);
    EXPECT_TRUE(color_equal(color::lerp(from, to, -1.0), from));
}

TEST(ColorTest, StringConstructorsAndParseWithoutHashCoverBothLengths) {
    color from_string(string("112233"));
    EXPECT_EQ(from_string.R(), 0x11);
    EXPECT_EQ(from_string.G(), 0x22);
    EXPECT_EQ(from_string.B(), 0x33);
    EXPECT_EQ(from_string.A(), 255);
    color from_c_string("11223344");
    EXPECT_EQ(from_c_string.R(), 0x11);
    EXPECT_EQ(from_c_string.A(), 0x44);
    color from_view(string_view("55667788"));
    EXPECT_EQ(from_view.R(), 0x55);
    EXPECT_EQ(from_view.A(), 0x88);
}

TEST(ColorTest, EqualityAndAnsiGuardsCoverComponentShortCircuit) {
    const color base(1, 2, 3, 4);
    EXPECT_FALSE(base == color(2, 2, 3, 4));
    EXPECT_FALSE(base == color(1, 3, 3, 4));
    EXPECT_FALSE(base == color(1, 2, 4, 4));
    EXPECT_EQ(color(0, 0, 1).to_ansi_256(), 16);
    EXPECT_EQ(color(255, 255, 254).to_ansi_256(), 231);
}

TEST(ColorTest, ToAnsiBasicTieChannelsCoverRemainingClassificationBranches) {
    color red_green(200, 200, 100);
    EXPECT_EQ(red_green.to_ansi_basic(false), 33);
    EXPECT_EQ(red_green.to_ansi_basic(true), 43);
    color red_blue(200, 100, 200);
    EXPECT_EQ(red_blue.to_ansi_basic(false), 35);
    EXPECT_EQ(red_blue.to_ansi_basic(true), 45);
    color green_blue(100, 200, 200);
    EXPECT_EQ(green_blue.to_ansi_basic(false), 36);
    EXPECT_EQ(green_blue.to_ansi_basic(true), 46);
}
