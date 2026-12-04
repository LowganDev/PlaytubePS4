#pragma once

#include <SDL.h>

#include <optional>
#include <string>

#include "platform/input.hpp"

namespace playtube::platform {

struct Event {
    enum class Type { ActionDown, ActionUp, Quit, Text, EditDelete };
    Type type = Type::Quit;
    Action action = Action::Confirm;  // ActionDown / ActionUp
    std::string text;                 // Text (UTF-8)
};

Event actionEvent(Event::Type type, Action action);

// SDL event -> Playtube event. Stateful for the analog triggers (press past 16000, release under 8000) and for the
// left stick, which presses Up / Down / Left / Right as the d-pad does: a direction is pressed past half the
// stick's range and released under a third; near a diagonal the direction held stays until the other axis is
// clearly the stronger (no diagonals, no flicker); after a let-go nothing is pressed before the stick has been near
// the centre. The right stick does nothing. System key repeat is ignored: KeyRepeat does it the same way on every device.
class EventTranslator {
public:
    std::optional<Event> translate(const SDL_Event& event);
    // One SDL event can give two events (the stick swept from one direction to another: a release, then a press):
    // the second waits here, to be taken right after translate().
    std::optional<Event> pending();

private:
    std::optional<Event> trigger(bool& down, Action action, int value);
    std::optional<Event> stick();

    int stickX_ = 0;
    int stickY_ = 0;
    std::optional<Action> stickHeld_;
    bool stickArmed_ = true;  // false from a let-go until the stick has been near the centre
    std::optional<Event> pending_;

    bool l2Down_ = false;
    bool r2Down_ = false;
    bool textMode_ = false;

public:
    // while a text field is edited on Linux: typing gives Text, Backspace gives EditDelete, letter keys no actions
    void setTextMode(bool on) { textMode_ = on; }
};

}  // namespace playtube::platform
