#include <doctest/doctest.h>

#include <SDL.h>

#include <cstdio>

#include "platform/events.hpp"

using playtube::platform::Action;
using playtube::platform::Event;
using playtube::platform::EventTranslator;

namespace {

SDL_Event key(Uint32 type, SDL_Keycode sym, Uint8 repeat = 0) {
    SDL_Event e{};
    e.type = type;
    e.key.keysym.sym = sym;
    e.key.repeat = repeat;
    return e;
}

SDL_Event button(Uint32 type, Uint8 b) {
    SDL_Event e{};
    e.type = type;
    e.cbutton.button = b;
    return e;
}

SDL_Event axis(Uint8 a, Sint16 value) {
    SDL_Event e{};
    e.type = SDL_CONTROLLERAXISMOTION;
    e.caxis.axis = a;
    e.caxis.value = value;
    return e;
}

}  // namespace

TEST_CASE("keyboard keys map to actions") {
    EventTranslator t;
    auto down = t.translate(key(SDL_KEYDOWN, SDLK_DOWN));
    REQUIRE(down.has_value());
    CHECK(down->type == Event::Type::ActionDown);
    CHECK(down->action == Action::Down);
    auto up = t.translate(key(SDL_KEYUP, SDLK_RETURN));
    REQUIRE(up.has_value());
    CHECK(up->type == Event::Type::ActionUp);
    CHECK(up->action == Action::Confirm);
    CHECK(t.translate(key(SDL_KEYDOWN, SDLK_ESCAPE))->action == Action::Back);
    CHECK(t.translate(key(SDL_KEYDOWN, SDLK_BACKSPACE))->action == Action::Back);
}

TEST_CASE("system key repeat and unknown keys are ignored") {
    EventTranslator t;
    CHECK_FALSE(t.translate(key(SDL_KEYDOWN, SDLK_DOWN, 1)).has_value());
    CHECK_FALSE(t.translate(key(SDL_KEYDOWN, SDLK_F7)).has_value());
}

TEST_CASE("controller buttons map to actions") {
    EventTranslator t;
    CHECK(t.translate(button(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_A))->action == Action::Confirm);
    CHECK(t.translate(button(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_B))->action == Action::Back);
    CHECK(t.translate(button(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT))->action == Action::Left);
    CHECK(t.translate(button(SDL_CONTROLLERBUTTONUP, SDL_CONTROLLER_BUTTON_START))->type == Event::Type::ActionUp);
    CHECK_FALSE(t.translate(button(SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLER_BUTTON_GUIDE)).has_value());
}

// the console's driver gives the touchpad click as the button that SDL calls Back
TEST_CASE("the touchpad click is the touchpad, as the pad button and as Back") {
    EventTranslator t;
    for (const auto pad : {SDL_CONTROLLER_BUTTON_TOUCHPAD, SDL_CONTROLLER_BUTTON_BACK}) {
        const auto b = static_cast<Uint8>(pad);
        CAPTURE(static_cast<int>(b));
        const auto down = t.translate(button(SDL_CONTROLLERBUTTONDOWN, b));
        REQUIRE(down.has_value());
        CHECK(down->type == Event::Type::ActionDown);
        CHECK(down->action == Action::Touchpad);
        const auto up = t.translate(button(SDL_CONTROLLERBUTTONUP, b));
        REQUIRE(up.has_value());
        CHECK(up->type == Event::Type::ActionUp);
        CHECK(up->action == Action::Touchpad);
    }
}

TEST_CASE("triggers press once past the threshold and release below it") {
    EventTranslator t;
    auto pressed = t.translate(axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 20000));
    REQUIRE(pressed.has_value());
    CHECK(pressed->action == Action::L2);
    CHECK(pressed->type == Event::Type::ActionDown);
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 30000)).has_value());
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 12000)).has_value());
    auto released = t.translate(axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1000));
    REQUIRE(released.has_value());
    CHECK(released->type == Event::Type::ActionUp);
}

TEST_CASE("the left stick presses a direction past half its range and releases it under a third") {
    EventTranslator t;
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 16383)).has_value());
    auto pressed = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 16385));
    REQUIRE(pressed.has_value());
    CHECK(pressed->type == Event::Type::ActionDown);
    CHECK(pressed->action == Action::Right);
    CHECK_FALSE(t.pending().has_value());
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 32767)).has_value());  // still held: one press
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 12000)).has_value());  // between the two thresholds
    auto released = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 10900));
    REQUIRE(released.has_value());
    CHECK(released->type == Event::Type::ActionUp);
    CHECK(released->action == Action::Right);
}

TEST_CASE("the left stick: the stronger axis wins, and a turn releases one direction before pressing the other") {
    EventTranslator t;
    REQUIRE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 30000)).has_value());       // Right held
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, 20000)).has_value());   // X is stronger: no diagonal
    auto first = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 11500));               // turned: Y clearly the stronger
    REQUIRE(first.has_value());
    CHECK(first->type == Event::Type::ActionUp);
    CHECK(first->action == Action::Right);
    auto second = t.pending();
    REQUIRE(second.has_value());
    CHECK(second->type == Event::Type::ActionDown);
    CHECK(second->action == Action::Down);
    CHECK_FALSE(t.pending().has_value());
    auto last = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, 0));
    REQUIRE(last.has_value());
    CHECK(last->type == Event::Type::ActionUp);
    CHECK(last->action == Action::Down);
}

TEST_CASE("the left stick: resting off centre presses nothing, up is the negative Y, left the negative X") {
    EventTranslator t;
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 6000)).has_value());
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, -6000)).has_value());
    auto up = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, -30000));
    REQUIRE(up.has_value());
    CHECK(up->action == Action::Up);
    REQUIRE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, 0)).has_value());
    auto left = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, -32768));
    REQUIRE(left.has_value());
    CHECK(left->type == Event::Type::ActionDown);
    CHECK(left->action == Action::Left);
}

TEST_CASE("the right stick does nothing") {
    EventTranslator t;
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_RIGHTX, 32767)).has_value());
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_RIGHTY, -32768)).has_value());
    CHECK_FALSE(t.pending().has_value());
}

TEST_CASE("quit and device events") {
    EventTranslator t;
    SDL_Event quit{};
    quit.type = SDL_QUIT;
    CHECK(t.translate(quit)->type == Event::Type::Quit);
    SDL_Event added{};
    added.type = SDL_CONTROLLERDEVICEADDED;
    CHECK_FALSE(t.translate(added).has_value());
    SDL_Event removed{};
    removed.type = SDL_CONTROLLERDEVICEREMOVED;
    CHECK_FALSE(t.translate(removed).has_value());
}

TEST_CASE("text mode turns typing into text events and backspace into deletion") {
    EventTranslator t;
    SDL_Event typed{};
    typed.type = SDL_TEXTINPUT;
    std::snprintf(typed.text.text, sizeof(typed.text.text), "%s", "\xC3\xA9");
    CHECK_FALSE(t.translate(typed).has_value());
    t.setTextMode(true);
    const auto text = t.translate(typed);
    REQUIRE(text.has_value());
    CHECK(text->type == Event::Type::Text);
    CHECK(text->text == "\xC3\xA9");
    CHECK(t.translate(key(SDL_KEYDOWN, SDLK_BACKSPACE))->type == Event::Type::EditDelete);
    CHECK(t.translate(key(SDL_KEYDOWN, SDLK_ESCAPE))->action == Action::Back);
    CHECK_FALSE(t.translate(key(SDL_KEYDOWN, SDLK_t)).has_value());  // letters are text, not actions
    t.setTextMode(false);
    CHECK(t.translate(key(SDL_KEYDOWN, SDLK_BACKSPACE))->action == Action::Back);
}

TEST_CASE("the left stick near a diagonal keeps its direction until the other axis is clearly the stronger") {
    EventTranslator t;
    REQUIRE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 20000)).has_value());  // Right
    for (const int y : {19990, 20010, 25000, 28000, 19000}) {                    // Y wavers around X: nothing
        CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, static_cast<Sint16>(y))).has_value());
        CHECK_FALSE(t.pending().has_value());
    }
    auto released = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, 28300));          // more than a quarter of the range above X
    REQUIRE(released.has_value());
    CHECK(released->type == Event::Type::ActionUp);
    CHECK(released->action == Action::Right);
    auto pressed = t.pending();
    REQUIRE(pressed.has_value());
    CHECK(pressed->type == Event::Type::ActionDown);
    CHECK(pressed->action == Action::Down);
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 28000)).has_value());  // and back: Down stays
}

TEST_CASE("the left stick let go from a diagonal presses nothing on its way back") {
    EventTranslator t;
    REQUIRE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, 23000)).has_value());      // Down (Y came first)
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 24000)).has_value());
    auto up = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTY, 0));                     // Y back first, X still out
    REQUIRE(up.has_value());
    CHECK(up->type == Event::Type::ActionUp);
    CHECK(up->action == Action::Down);
    CHECK_FALSE(t.pending().has_value());                                         // no Right on the way back
    CHECK_FALSE(t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 0)).has_value());
    auto again = t.translate(axis(SDL_CONTROLLER_AXIS_LEFTX, 30000));              // a new push presses
    REQUIRE(again.has_value());
    CHECK(again->action == Action::Right);
}
