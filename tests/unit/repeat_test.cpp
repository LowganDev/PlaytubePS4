#include <doctest/doctest.h>

#include "app/repeat.hpp"

using namespace playtube::app;

TEST_CASE("repeat: the button goes Off, endless, once, Off") {
    CHECK(nextRepeatMode(RepeatMode::Off) == RepeatMode::Endless);
    CHECK(nextRepeatMode(RepeatMode::Endless) == RepeatMode::Once);
    CHECK(nextRepeatMode(RepeatMode::Once) == RepeatMode::Off);
}

TEST_CASE("repeat: endless goes on through the list and back to its first") {
    RepeatMode mode = RepeatMode::Endless;
    bool replaying = false;
    CHECK(repeatNext(mode, replaying, 0, 3) == 1);
    CHECK(repeatNext(mode, replaying, 1, 3) == 2);
    CHECK(repeatNext(mode, replaying, 2, 3) == 0);
    CHECK(mode == RepeatMode::Endless);
    CHECK_FALSE(replaying);
}

TEST_CASE("repeat: once plays the list again, whole, a single time, then it is off") {
    RepeatMode mode = RepeatMode::Once;
    bool replaying = false;
    CHECK(repeatNext(mode, replaying, 0, 3) == 1);  // still on its way to the end
    CHECK(repeatNext(mode, replaying, 1, 3) == 2);
    CHECK_FALSE(replaying);
    CHECK(repeatNext(mode, replaying, 2, 3) == 0);  // the replay begins: the button stays on "once"
    CHECK(mode == RepeatMode::Once);
    CHECK(replaying);
    CHECK(repeatNext(mode, replaying, 0, 3) == 1);  // and goes on through the list
    CHECK(repeatNext(mode, replaying, 1, 3) == 2);
    CHECK(mode == RepeatMode::Once);
    CHECK_FALSE(repeatNext(mode, replaying, 2, 3).has_value());  // its end: off, the player ends as usual
    CHECK(mode == RepeatMode::Off);
    CHECK_FALSE(replaying);
}

TEST_CASE("repeat: a lone video starts again") {
    RepeatMode mode = RepeatMode::Endless;
    bool replaying = false;
    CHECK(repeatNext(mode, replaying, 0, 1) == 0);
    CHECK(mode == RepeatMode::Endless);
    mode = RepeatMode::Once;
    CHECK(repeatNext(mode, replaying, 0, 1) == 0);
    CHECK(mode == RepeatMode::Once);
    CHECK(replaying);
    CHECK_FALSE(repeatNext(mode, replaying, 0, 1).has_value());
    CHECK(mode == RepeatMode::Off);
    CHECK_FALSE(replaying);
}

TEST_CASE("repeat: off lets the player go on as usual") {
    RepeatMode mode = RepeatMode::Off;
    bool replaying = false;
    CHECK_FALSE(repeatNext(mode, replaying, 0, 3).has_value());
    CHECK_FALSE(repeatNext(mode, replaying, 2, 3).has_value());
    CHECK_FALSE(repeatNext(mode, replaying, 0, 1).has_value());
    CHECK(mode == RepeatMode::Off);
}
