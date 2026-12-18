#include <doctest/doctest.h>

#include "platform/input.hpp"

using playtube::platform::Action;
using playtube::platform::KeyRepeat;

TEST_CASE("action names round-trip") {
    for (int i = 0; i < playtube::platform::kActionCount; ++i) {
        const auto action = static_cast<Action>(i);
        CHECK(playtube::platform::actionFromName(playtube::platform::actionName(action)) == action);
    }
    CHECK_FALSE(playtube::platform::actionFromName("Jump").has_value());
    CHECK_FALSE(playtube::platform::actionFromName("").has_value());
}

TEST_CASE("a held direction repeats after the delay, then at the interval") {
    KeyRepeat repeat;
    repeat.press(Action::Down, 0);
    CHECK_FALSE(repeat.poll(KeyRepeat::kDelayMs - 1).has_value());
    CHECK(repeat.poll(KeyRepeat::kDelayMs) == Action::Down);
    CHECK_FALSE(repeat.poll(KeyRepeat::kDelayMs + KeyRepeat::kIntervalMs - 1).has_value());
    CHECK(repeat.poll(KeyRepeat::kDelayMs + KeyRepeat::kIntervalMs) == Action::Down);
    repeat.release(Action::Down);
    CHECK_FALSE(repeat.poll(1000).has_value());
}

TEST_CASE("buttons never repeat") {
    KeyRepeat repeat;
    repeat.press(Action::Confirm, 0);
    CHECK_FALSE(repeat.poll(5000).has_value());
}

TEST_CASE("the last pressed direction wins and a long frame does not burst") {
    KeyRepeat repeat;
    repeat.press(Action::Left, 0);
    repeat.press(Action::Right, 100);
    CHECK_FALSE(repeat.poll(100 + KeyRepeat::kDelayMs - 1).has_value());
    CHECK(repeat.poll(100 + KeyRepeat::kDelayMs) == Action::Right);
    repeat.release(Action::Left);
    CHECK(repeat.poll(2000) == Action::Right);
    CHECK_FALSE(repeat.poll(2001).has_value());
}

// the seek buttons of the player go faster held (issue #24, after 1.7.1's first build): they repeat like a direction
TEST_CASE("L1, R1, L2 and R2 held repeat like a direction; the other buttons do not") {
    for (const Action action : {Action::L1, Action::R1, Action::L2, Action::R2}) {
        KeyRepeat repeat;
        repeat.press(action, 0);
        CHECK_FALSE(repeat.poll(KeyRepeat::kDelayMs - 1).has_value());
        CHECK(repeat.poll(KeyRepeat::kDelayMs) == action);
        repeat.release(action);
        CHECK_FALSE(repeat.poll(2000).has_value());
    }
    KeyRepeat repeat;
    repeat.press(Action::Confirm, 0);
    CHECK_FALSE(repeat.poll(1000).has_value());
}
