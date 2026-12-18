#include "app/shell/segment_bar.hpp"

#include <nanovg.h>

#include <algorithm>
#include <utility>

#include "app/shell/chrome.hpp"
#include "ui/draw.hpp"

namespace playtube::app {

namespace {

constexpr float kTrack = 6;           // the track's thickness
constexpr float kTrackSelected = 10;  // selected (the timeline has the focus)
constexpr float kHead = 21;           // the round head at the position
constexpr float kHeadSelected = 24;
constexpr float kProgressHeight = 24;
const ui::Color kPlayedColor{0xFF, 0x00, 0x33, 0xFF};   // YouTube red: the part played and the head
const ui::Color kSegmentColor{0xF5, 0xC5, 0x18, 0xFF};  // SponsorBlock
const ui::Color kGapColor{0x07, 0x07, 0x08, 0xFF};      // the chapters' gaps (the shade's colour)

}  // namespace

SegmentBar::SegmentBar() {
    name = "timeline";
    height = ui::SizeSpec::fixed(kProgressHeight);
    focusable = true;
    drawsOwnFocus = true;  // thicker, its head larger: no frame around it
}

void SegmentBar::set(double position, double duration, const std::vector<youtube::Segment>& segments,
                     double loadedUntil) {
    // The position moves at every frame, the bar's head a pixel every second or so: drawn again only when the head
    // moves (a redraw is the whole bar with its shade, 21 ms on the console while a video decodes).
    const int pixel = progressPixel(position, duration, frame.width);
    // the loaded part by steps of 8 px: it grows all the time, and a redraw is the whole bar
    const int loadedPixel = loadedUntil > 0 ? progressPixel(loadedUntil, duration, frame.width) / 8 * 8 : 0;
    const bool same = duration == duration_ && segments.size() == segments_.size() && loadedPixel == loadedPixel_;
    position_ = position;
    loadedUntil_ = loadedUntil;
    if (same && pixel == pixel_ && pixel >= 0) {
        return;
    }
    pixel_ = pixel;
    loadedPixel_ = loadedPixel;
    duration_ = duration;
    segments_ = segments;
    markDirty();
}

void SegmentBar::setChapters(std::vector<double> starts) {
    chapters_ = std::move(starts);
    markDirty();
}

void SegmentBar::onFocusChanged(bool focused) {
    if (selected_ != focused) {
        selected_ = focused;
        markDirty();
    }
}

void SegmentBar::draw(NVGcontext* vg) const {
    const float track = selected_ ? kTrackSelected : kTrack;
    const float top = (frame.height - track) / 2;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, 0, top, frame.width, track, track / 2);
    nvgFillColor(vg, nvgRGBA(0xFF, 0xFF, 0xFF, 0x47));  // 28 %
    nvgFill(vg);
    if (duration_ <= 0) {
        return;
    }
    const auto at = [this](double seconds) {
        return static_cast<float>(std::min(1.0, std::max(0.0, seconds / duration_))) * frame.width;
    };
    for (const youtube::Segment& segment : segments_) {
        nvgBeginPath(vg);
        nvgRect(vg, at(segment.start), top, std::max(2.0f, at(segment.end) - at(segment.start)), track);
        nvgFillColor(vg, ui::nvgColor(kSegmentColor));
        nvgFill(vg);
    }
    const float played = at(position_);
    if (loadedPixel_ > static_cast<int>(played)) {  // what is loaded ahead of the position: a lighter track
        nvgBeginPath(vg);
        nvgRoundedRect(vg, played, top, static_cast<float>(loadedPixel_) - played, track, track / 2);
        nvgFillColor(vg, nvgRGBA(0xFF, 0xFF, 0xFF, 0x73));  // 45 % over the track's 28 %
        nvgFill(vg);
    }
    nvgBeginPath(vg);
    nvgRoundedRect(vg, 0, top, played, track, track / 2);
    nvgFillColor(vg, ui::nvgColor(kPlayedColor));
    nvgFill(vg);
    // chapters: a dark gap where each one begins (the bar reads as parts, as on YouTube)
    for (double start : chapters_) {
        if (start <= 0 || start >= duration_) {
            continue;
        }
        nvgBeginPath(vg);
        nvgRect(vg, at(start) - 2, top, 4, track);
        nvgFillColor(vg, ui::nvgColor(kGapColor));
        nvgFill(vg);
    }
    nvgBeginPath(vg);
    nvgCircle(vg, played, frame.height / 2, (selected_ ? kHeadSelected : kHead) / 2);
    nvgFillColor(vg, ui::nvgColor(kPlayedColor));
    nvgFill(vg);
}

}  // namespace playtube::app
