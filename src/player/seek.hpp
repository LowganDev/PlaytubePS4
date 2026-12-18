#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace playtube::player {

// Seek presses add up while they come; the seek happens once, 300 ms after the last press. Targets stay within
// [0, duration - 1 s].
class SeekAccumulator {
public:
    void press(double deltaSeconds, std::int64_t nowMs, double position, double duration);
    // The target to seek to, once it is time (then forgotten).
    std::optional<double> due(std::int64_t nowMs);
    double target() const { return target_; }
    bool pending() const { return pending_; }

private:
    bool pending_ = false;
    double target_ = 0;
    std::int64_t lastPressMs_ = 0;
};

// Seconds per ← / → press: 2, then 10 once the button has been held for 2 s, 30 after 4 s, 60 after 6 s (fine enough
// to find a moment, quick across a long video).
double seekStep(std::int64_t heldMs);
// Seconds per L1 / R1 press: 10, then 30 once held for 2 s, 60 after 4 s, 120 after 6 s. L2 / R2 go by chapter.
double jumpStep(std::int64_t heldMs);

// The step of a seek button pressed again and again (held, the platform repeats it): a press of the same button
// within kGapMs of its last one goes on with the hold, and the step grows with the hold's length.
class SeekHold {
public:
    static constexpr std::int64_t kGapMs = 300;

    // `button`: which one (another one starts a new hold); `steps`: seekStep or jumpStep.
    double press(int button, std::int64_t nowMs, double (*steps)(std::int64_t));

private:
    int button_ = 0;
    std::int64_t lastMs_ = 0;
    std::int64_t startMs_ = 0;
};

// Chapters (their starts, in order, the first at 0): the one at `seconds` (-1 with none), and where L2 / R2 go
// from `seconds`: the next one, or back to the start of this one (the previous one within its first 3 s). -1 when
// there is nowhere to go.
int chapterAt(const std::vector<double>& starts, double seconds);
double chapterTarget(const std::vector<double>& starts, double seconds, int direction);

}  // namespace playtube::player
