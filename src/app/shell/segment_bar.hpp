#pragma once

#include <vector>

#include "ui/view.hpp"
#include "youtube/models.hpp"

namespace playtube::app {

// The player's progress bar: a thin track, the part played and its round head in red, what is loaded ahead lighter,
// the SponsorBlock segments in yellow, a gap where each chapter begins. It can take the focus (the timeline level,
// between the video and the icons): selected, its track is thicker and its head larger.
class SegmentBar : public ui::View {
public:
    SegmentBar();
    // `loadedUntil`: the video is read up to there (0: not shown)
    void set(double position, double duration, const std::vector<youtube::Segment>& segments, double loadedUntil = 0);
    // where chapters begin: a gap in the bar at each (none at 0)
    void setChapters(std::vector<double> starts);
    bool selected() const { return selected_; }
    double loadedUntil() const { return loadedUntil_; }  // for tests
    double position() const { return position_; }        // for tests

    void onFocusChanged(bool focused) override;
    void draw(NVGcontext* vg) const override;

private:
    double position_ = -1;
    double duration_ = 0;
    int pixel_ = -1;  // where the head was drawn
    double loadedUntil_ = 0;
    int loadedPixel_ = 0;  // where the loaded part ends
    bool selected_ = false;
    std::vector<youtube::Segment> segments_;
    std::vector<double> chapters_;
};

}  // namespace playtube::app
