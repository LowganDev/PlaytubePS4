#include <doctest/doctest.h>

#include <string>

#include "ui/qr_view.hpp"

using playtube::ui::QrView;

TEST_CASE("QR code: a link of 1200 characters fits, in at most 125 modules a side") {
    const QrView code("https://github.com/LowganDev/PlaytubePS4/issues/new?title=x&body=" + std::string(1136, 'a'), 400);
    REQUIRE(code.valid());
    CHECK(code.modules() >= 21);
    CHECK(code.modules() <= 125);
    // the three finder patterns: dark corners, and the light ring inside them
    CHECK(code.dark(0, 0));
    CHECK(code.dark(code.modules() - 1, 0));
    CHECK(code.dark(0, code.modules() - 1));
    CHECK_FALSE(code.dark(1, 1));
    CHECK(code.dark(3, 3));
    CHECK_FALSE(code.dark(-1, 0));
    CHECK_FALSE(code.dark(0, code.modules()));
}

TEST_CASE("QR code: a crash report's link (about 560 characters) is at most 85 modules a side") {
    const QrView code("https://github.com/LowganDev/PlaytubePS4/issues/new?title=x&body=" + std::string(496, 'a'), 400);
    REQUIRE(code.valid());
    CHECK(code.modules() <= 85);
}

TEST_CASE("QR code: a short text is the smallest code") {
    const QrView code("HELLO", 200);
    REQUIRE(code.valid());
    CHECK(code.modules() == 21);
}

TEST_CASE("QR code: a text too long for any QR code is not valid") {
    const QrView code(std::string(4000, 'a'), 400);
    CHECK_FALSE(code.valid());
    CHECK(code.modules() == 0);
    CHECK_FALSE(code.dark(0, 0));
}
