#include "ui/qr_view.hpp"

#include <nanovg.h>

#include <stdexcept>

#include <qrcodegen.hpp>

namespace playtube::ui {

namespace {
constexpr int kQuiet = 4;  // light modules around the code
}

QrView::QrView(const std::string& text, float side) {
    name = "qr code";
    width = SizeSpec::fixed(side);
    height = SizeSpec::fixed(side);
    try {
        const qrcodegen::QrCode code = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::LOW);
        modules_ = code.getSize();
        dark_.resize(static_cast<std::size_t>(modules_) * static_cast<std::size_t>(modules_));
        for (int y = 0; y < modules_; ++y) {
            for (int x = 0; x < modules_; ++x) {
                dark_[static_cast<std::size_t>(y * modules_ + x)] = code.getModule(x, y);
            }
        }
    } catch (const std::length_error&) {  // more than a QR code holds
        modules_ = 0;
        dark_.clear();
    }
}

bool QrView::dark(int x, int y) const {
    return x >= 0 && y >= 0 && x < modules_ && y < modules_ && dark_[static_cast<std::size_t>(y * modules_ + x)];
}

void QrView::draw(NVGcontext* vg) const {
    if (!valid()) {
        return;
    }
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, frame.width, frame.height);
    nvgFillColor(vg, nvgRGB(255, 255, 255));
    nvgFill(vg);
    const float module = frame.width / static_cast<float>(modules_ + 2 * kQuiet);
    nvgBeginPath(vg);
    for (int y = 0; y < modules_; ++y) {
        for (int x = 0; x < modules_; ++x) {
            if (!dark(x, y)) {
                continue;
            }
            int end = x;  // one rectangle for a run of dark modules
            while (dark(end + 1, y)) {
                ++end;
            }
            nvgRect(vg, static_cast<float>(x + kQuiet) * module, static_cast<float>(y + kQuiet) * module,
                    static_cast<float>(end - x + 1) * module, module);
            x = end;
        }
    }
    nvgFillColor(vg, nvgRGB(0, 0, 0));
    nvgFill(vg);
}

}  // namespace playtube::ui
