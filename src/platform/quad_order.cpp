#include "platform/quad_order.hpp"

namespace playtube::platform {

namespace {

bool near(std::uint32_t pixel, bool red, bool green, bool blue) {
    const auto channel = [pixel](int shift, bool lit) {
        const std::uint32_t value = (pixel >> shift) & 0xFF;
        return lit ? value >= 200 : value <= 55;
    };
    return channel(24, red) && channel(16, green) && channel(8, blue);
}

}  // namespace

bool showsTestPicture(const Quadrants& read) {
    return near(read.topLeft, true, false, false) && near(read.topRight, false, true, false) &&
           near(read.bottomLeft, false, false, true) && near(read.bottomRight, true, true, true);
}

}  // namespace playtube::platform
