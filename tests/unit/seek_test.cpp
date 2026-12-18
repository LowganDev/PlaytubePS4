#include <doctest/doctest.h>

#include "player/seek.hpp"

using playtube::player::jumpStep;
using playtube::player::SeekHold;
using playtube::player::seekStep;

// issue #24: Left / Right fine enough to find a moment, faster the longer they are held
TEST_CASE("seek: Left / Right move 2 s a press, then 10, 30 and 60 s once held 2, 4 and 6 s") {
    CHECK(seekStep(0) == 2);
    CHECK(seekStep(1999) == 2);
    CHECK(seekStep(2000) == 10);
    CHECK(seekStep(3999) == 10);
    CHECK(seekStep(4000) == 30);
    CHECK(seekStep(6000) == 60);
    CHECK(seekStep(60000) == 60);
}

// L1 / R1 held: the 10 s jumps repeat and grow, as ← / → do from 2 s
TEST_CASE("seek: L1 / R1 move 10 s a press, then 30, 60 and 120 s once held 2, 4 and 6 s") {
    CHECK(jumpStep(0) == 10);
    CHECK(jumpStep(1999) == 10);
    CHECK(jumpStep(2000) == 30);
    CHECK(jumpStep(4000) == 60);
    CHECK(jumpStep(6000) == 120);
}

TEST_CASE("seek: a button pressed again within 300 ms goes on with its hold; another button or a pause starts over") {
    SeekHold hold;
    CHECK(hold.press(1, 1000, seekStep) == 2);
    for (std::int64_t t = 1080; t < 3000; t += 80) {  // held: the platform repeats it every 80 ms
        hold.press(1, t, seekStep);
    }
    CHECK(hold.press(1, 3040, seekStep) == 10);  // held for 2 s
    CHECK(hold.press(2, 3120, jumpStep) == 10);  // another button: a new hold
    CHECK(hold.press(2, 3500, jumpStep) == 10);  // let go 380 ms: a new press
    CHECK(hold.press(-1, 3560, seekStep) == 2);
}
