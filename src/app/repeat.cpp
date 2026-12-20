#include "app/repeat.hpp"

namespace playtube::app {

RepeatMode nextRepeatMode(RepeatMode mode) {
    switch (mode) {
    case RepeatMode::Off:
        return RepeatMode::Endless;
    case RepeatMode::Endless:
        return RepeatMode::Once;
    case RepeatMode::Once:
        break;
    }
    return RepeatMode::Off;
}

std::optional<std::size_t> repeatNext(RepeatMode& mode, bool& replaying, std::size_t index, std::size_t size) {
    if (mode == RepeatMode::Off || size == 0) {
        return std::nullopt;
    }
    if (index + 1 < size) {
        return index + 1;
    }
    if (mode == RepeatMode::Once) {
        if (replaying) {  // the replay is over
            mode = RepeatMode::Off;
            replaying = false;
            return std::nullopt;
        }
        replaying = true;
    }
    return 0;
}

}  // namespace playtube::app
