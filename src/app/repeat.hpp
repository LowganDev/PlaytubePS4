#pragma once

#include <cstddef>
#include <optional>

namespace playtube::app {

// The player's repeat button: off, then endless, then once (what plays is played once more, then it is off again).
enum class RepeatMode { Off, Endless, Once };

// What a press of the button does: Off, Endless, Once, Off.
RepeatMode nextRepeatMode(RepeatMode mode);

// At the end of item `index` of a list of `size` (1: a lone video): the item to play next when a repeat is on
// (index + 1, or 0 after the last); nullopt when the player goes on as usual (Off, or the end of what Once repeats).
// Once plays what plays (the whole list, or the lone video) once more: after the last item it starts again with
// `replaying` set and the mode kept (the button keeps its "1"); at the end of that replay the mode goes Off. The
// caller clears `replaying` when the button is pressed.
std::optional<std::size_t> repeatNext(RepeatMode& mode, bool& replaying, std::size_t index, std::size_t size);

}  // namespace playtube::app
