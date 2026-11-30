#pragma once

#include <cstdint>

namespace playtube::platform {

// What a presenter reads back at the centre of the screen's four quadrants (0xRRGGBBAA) after drawing its 2 x 2
// test picture over the whole screen: red and green on the top row, blue and white on the bottom row.
struct Quadrants {
    std::uint32_t topLeft = 0;
    std::uint32_t topRight = 0;
    std::uint32_t bottomLeft = 0;
    std::uint32_t bottomRight = 0;
};

// Whether the test picture came out whole and upright (each quadrant its colour, within a tolerance).
bool showsTestPicture(const Quadrants& read);

}  // namespace playtube::platform
