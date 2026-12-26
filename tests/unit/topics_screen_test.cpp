#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "app/settings.hpp"
#include "app/shell/screens.hpp"
#include "support/shell_harness.hpp"
#include "ui/hints.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

void openTopics(Shell& shell, bool signedIn) {
    if (signedIn) {
        signIn(shell);
    }
    shell.application->push(app::makeTopics(shell.session));
    shell.frames(10);
}

std::vector<ui::ValueRow*> rowsOf(Shell& shell) {
    std::vector<ui::ValueRow*> rows;
    findViews<ui::ValueRow>(shell.application->root(), rows);
    return rows;
}

std::string labelOf(const ui::View& view) {
    std::vector<std::string> labels;
    texts(view, labels);
    return labels.empty() ? std::string() : labels.front();
}

std::vector<std::string> labelsOf(Shell& shell) {
    std::vector<std::string> labels;
    for (const ui::ValueRow* row : rowsOf(shell)) {
        labels.push_back(labelOf(*row));
    }
    return labels;
}

void focusRow(Shell& shell, std::size_t index) {
    const auto rows = rowsOf(shell);
    REQUIRE(index < rows.size());
    REQUIRE(shell.application->focus().focus(rows[index]));
}

// the labels of the buttons of the dialog on top
std::vector<std::string> dialogButtons(Shell& shell) {
    REQUIRE(shell.application->hasModal());
    std::vector<ui::Button*> buttons;
    findViews<ui::Button>(*shell.application->root().children().back(), buttons);
    std::vector<std::string> labels;
    for (const ui::Button* button : buttons) {
        labels.push_back(labelOf(*button));
    }
    return labels;
}

// the hints bar as the application draws it (a screen that can go back): the label of each item, in order
std::vector<std::string> hintLabels(Shell& shell) {
    const ui::View* scope = shell.application->focus().scope();
    REQUIRE(scope != nullptr);
    std::vector<std::string> labels;
    for (const ui::HintItem& item : ui::hintItems(shell.application->focus().actionChain(), ui::navigable(scope),
                                                  true)) {  // the screen opens from Settings
        labels.push_back(item.label);
    }
    return labels;
}

}  // namespace

TEST_CASE("topics: For you, History (Off) and Subscriptions are listed with the topics, in the home's order") {
    Shell shell;
    openTopics(shell, true);
    const auto labels = labelsOf(shell);
    REQUIRE(labels.size() == 8);
    CHECK(labels[0] == "For you");
    CHECK(labels[1] == "History");
    CHECK(labels[2] == "Subscriptions");
    CHECK(labels[3] == "Music");
    const auto rows = rowsOf(shell);
    CHECK(rows[0]->value() == "On");
    CHECK(rows[1]->value() == "Off");
    CHECK(rows[2]->value() == "On");
    CHECK(rows[3]->value().empty());
}

TEST_CASE("topics: signed out, History is the only built-in row listed") {
    Shell shell;
    openTopics(shell, false);
    const auto labels = labelsOf(shell);
    REQUIRE(labels.size() == 6);
    CHECK(labels[0] == "History");
    CHECK(labels[1] == "Music");
}

TEST_CASE("topics: a square grabs a row, Down moves it at once, a cross keeps the new order") {
    Shell shell;
    openTopics(shell, true);
    focusRow(shell, 0);
    CHECK(hintLabels(shell) == std::vector<std::string>{"Navigate", "Select", "Move", "Search", "Back"});
    shell.press(Action::Context);
    REQUIRE(rowsOf(shell)[0]->grabbed());
    CHECK(hintLabels(shell) == std::vector<std::string>{"Move", "Done", "Cancel"});
    shell.press(Action::Down);
    const auto labels = labelsOf(shell);
    CHECK(labels[0] == "History");
    CHECK(labels[1] == "For you");
    CHECK(rowsOf(shell)[1]->grabbed());
    CHECK_FALSE(shell.session.settings().customTopics);  // not saved yet
    shell.press(Action::Confirm);
    for (const ui::ValueRow* row : rowsOf(shell)) {
        CHECK_FALSE(row->grabbed());
    }
    CHECK(shell.session.settings().customTopics);
    const auto saved = app::homeRows(shell.session);
    REQUIRE(saved.size() == 8);
    CHECK(saved[0].kind == app::HomeRowKind::History);
    CHECK(saved[1].kind == app::HomeRowKind::ForYou);
}

TEST_CASE("topics: a circle while moving puts the row back where it was") {
    Shell shell;
    openTopics(shell, true);
    const auto before = labelsOf(shell);
    const auto depth = shell.application->depth();
    focusRow(shell, 0);
    shell.press(Action::Context);
    shell.press(Action::Down);
    shell.press(Action::Down);
    CHECK(labelsOf(shell)[2] == "For you");
    shell.press(Action::Back);
    CHECK(labelsOf(shell) == before);
    CHECK(shell.application->depth() == depth);
    CHECK_FALSE(shell.session.settings().customTopics);
    CHECK(shell.session.settings().homeRows.empty());
    for (const ui::ValueRow* row : rowsOf(shell)) {
        CHECK_FALSE(row->grabbed());
    }
    CHECK(rowsOf(shell)[0] == shell.application->focus().focused());  // the focus is on it again
    CHECK(hintLabels(shell) == std::vector<std::string>{"Navigate", "Select", "Move", "Search", "Back"});
}

TEST_CASE("topics: while a row is grabbed, other keys do nothing") {
    Shell shell;
    openTopics(shell, true);
    const auto before = labelsOf(shell);
    const auto depth = shell.application->depth();
    focusRow(shell, 0);
    shell.press(Action::Context);
    for (Action action : {Action::L1, Action::R1, Action::Options, Action::Left, Action::Right, Action::Up,
                          Action::Context, Action::L2, Action::R2, Action::Menu, Action::Touchpad}) {
        shell.press(action);
    }
    CHECK(shell.application->depth() == depth);
    CHECK(labelsOf(shell) == before);
    CHECK(rowsOf(shell)[0]->grabbed());
    CHECK(shell.application->focus().focused() == rowsOf(shell)[0]);
}

TEST_CASE("topics: a built-in row is turned on or off, never removed") {
    Shell shell;
    openTopics(shell, true);
    focusRow(shell, 1);  // History
    shell.press(Action::Confirm);
    CHECK(dialogButtons(shell) == std::vector<std::string>{"Move", "Turn on", "Cancel"});
    pressInDialog(shell, "Turn on");
    CHECK(rowsOf(shell)[1]->value() == "On");
    CHECK(shell.session.settings().customTopics);
    CHECK(app::homeRows(shell.session)[1].on);
    CHECK(rowsOf(shell).size() == 8);
    focusRow(shell, 1);
    shell.press(Action::Confirm);
    CHECK(dialogButtons(shell) == std::vector<std::string>{"Move", "Turn off", "Cancel"});
}

TEST_CASE("topics: a cross on a topic offers Move and Remove") {
    Shell shell;
    openTopics(shell, true);
    focusRow(shell, 3);  // Music
    shell.press(Action::Confirm);
    CHECK(dialogButtons(shell) == std::vector<std::string>{"Move", "Remove", "Cancel"});
    pressInDialog(shell, "Move");
    shell.frames(3);
    REQUIRE(rowsOf(shell)[3]->grabbed());
    shell.press(Action::Up);
    CHECK(labelsOf(shell)[2] == "Music");
    CHECK(rowsOf(shell)[2]->grabbed());
}

TEST_CASE("topics: signed out, a moved row goes past its listed neighbour, the others keeping their order") {
    Shell shell;
    openTopics(shell, false);
    focusRow(shell, 0);  // History
    shell.press(Action::Context);
    shell.press(Action::Down);
    shell.press(Action::Confirm);
    CHECK(labelsOf(shell)[0] == "Music");
    CHECK(labelsOf(shell)[1] == "History");
    const auto saved = app::homeRows(shell.session);
    REQUIRE(saved.size() == 8);
    // signed in again, For you and Subscriptions are still above Music, as before the move
    CHECK(saved[0].kind == app::HomeRowKind::ForYou);
    CHECK(saved[1].kind == app::HomeRowKind::Subscriptions);
    CHECK(saved[2].kind == app::HomeRowKind::Topic);
    CHECK(saved[2].topic == "Music");
    CHECK(saved[3].kind == app::HomeRowKind::History);
    focusRow(shell, 1);  // and back up: just above Music, the hidden rows staying where they are
    shell.press(Action::Context);
    shell.press(Action::Up);
    shell.press(Action::Confirm);
    const auto back = app::homeRows(shell.session);
    REQUIRE(back.size() == 8);
    CHECK(back[0].kind == app::HomeRowKind::ForYou);
    CHECK(back[1].kind == app::HomeRowKind::Subscriptions);
    CHECK(back[2].kind == app::HomeRowKind::History);
    CHECK(back[3].topic == "Music");
}

TEST_CASE("topics: reset puts back the default rows and topics") {
    Shell shell;
    openTopics(shell, true);
    focusRow(shell, 0);
    shell.press(Action::Context);
    shell.press(Action::Down);
    shell.press(Action::Confirm);
    focusRow(shell, 1);  // For you, now second: remove nothing, turn it off
    shell.press(Action::Confirm);
    pressInDialog(shell, "Turn off");
    REQUIRE(labelsOf(shell)[1] == "For you");
    pressAnywhere(shell, "Restore the default topics");
    CHECK_FALSE(shell.session.settings().customTopics);
    const auto labels = labelsOf(shell);
    CHECK(labels[0] == "For you");
    CHECK(labels[1] == "History");
    CHECK(rowsOf(shell)[0]->value() == "On");
    CHECK(rowsOf(shell)[1]->value() == "Off");
}
