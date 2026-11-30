#include <doctest/doctest.h>

#include "platform/quad_order.hpp"

using playtube::platform::Quadrants;
using playtube::platform::showsTestPicture;

TEST_CASE("the test picture is recognised whole and upright, with a tolerance on the colours") {
    CHECK(showsTestPicture({0xFF0000FF, 0x00FF00FF, 0x0000FFFF, 0xFFFFFFFF}));
    CHECK(showsTestPicture({0xF80404FF, 0x02F903FF, 0x0305F7FF, 0xFAFBF9FF}));
}

TEST_CASE("a test picture drawn elsewhere, upside down or not at all is refused") {
    CHECK_FALSE(showsTestPicture({0x000000FF, 0x000000FF, 0x000000FF, 0x000000FF}));  // nothing drawn
    CHECK_FALSE(showsTestPicture({0x0000FFFF, 0xFFFFFFFF, 0xFF0000FF, 0x00FF00FF}));  // upside down
    // the quad in the top right quarter only, its picture half the size in that quarter's bottom right: the top
    // right quadrant shows the picture's edge colour, the three others the cleared screen
    CHECK_FALSE(showsTestPicture({0x000000FF, 0xFF0000FF, 0x000000FF, 0x000000FF}));
    CHECK_FALSE(showsTestPicture({0xFF0000FF, 0xFF0000FF, 0xFF0000FF, 0xFF0000FF}));  // one colour everywhere
}
