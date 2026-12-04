#pragma once

#include <string>
#include <vector>

#include "ui/view.hpp"

namespace playtube::ui {

// A QR code of `text` (error correction: low, a screen has no stains or tears, and the modules come larger), `side` wide and high: dark modules on a white square with the
// four-module quiet zone the readers need, whatever the theme. Draws nothing when the text does not fit a QR code.
class QrView : public View {
public:
    QrView(const std::string& text, float side);
    bool valid() const { return modules_ > 0; }
    int modules() const { return modules_; }  // a side, without the quiet zone
    bool dark(int x, int y) const;            // out of range: false
    void draw(NVGcontext* vg) const override;

private:
    int modules_ = 0;
    std::vector<bool> dark_;
};

}  // namespace playtube::ui
