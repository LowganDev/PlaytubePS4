#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "app/settings.hpp"
#include "app/shell/screens.hpp"
#include "support/shell_harness.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

// the Settings tab, then the page of the category `card`
void openSettings(Shell& shell, const std::string& card) {
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    shell.frames(10);
    openSettingsPage(shell, card);
}

void typeInEditor(Shell& shell, const std::string& text) {
    REQUIRE(shell.application->hasModal());
    Event event;
    event.type = Event::Type::Text;
    event.text = text;
    shell.application->handle(event);
    shell.press(Action::Confirm);
    shell.frames(3);
}

}  // namespace

TEST_CASE("settings: maximum quality and SponsorBlock, kept in settings.json") {
    Shell shell;
    openSettings(shell, "Playback");
    CHECK(shows(*shell.application, "1080p"));
    pressAnywhere(shell, "Maximum playback quality");
    REQUIRE(shell.application->hasModal());
    shell.press(Action::Up);  // from 1080p to 720p
    shell.press(Action::Confirm);
    CHECK(shell.session.settings().maxHeight == 720);
    CHECK(shows(*shell.application, "720p"));
    openSettings(shell, "SponsorBlock");
    pressAnywhere(shell, "SponsorBlock");
    CHECK_FALSE(shell.session.settings().sponsorBlock);
    CHECK(app::loadSettings(shell.dir.path + "/settings.json").maxHeight == 720);
}

TEST_CASE("settings: SponsorBlock categories switch on and off, in their order") {
    Shell shell;
    openSettings(shell, "SponsorBlock");
    pressAnywhere(shell, "Segments to skip");
    pressAnywhere(shell, "Intros");
    CHECK(shell.session.settings().sponsorCategories ==
          std::vector<std::string>{"sponsor", "selfpromo", "interaction", "intro"});
    pressAnywhere(shell, "Sponsors");
    CHECK(shell.session.settings().sponsorCategories == std::vector<std::string>{"selfpromo", "interaction", "intro"});
}

TEST_CASE("settings: home topics moved, removed, added, reset (signed out)") {
    Shell shell;
    openSettings(shell, "Home and videos");
    pressAnywhere(shell, "Home topics");
    CHECK(shows(*shell.application, "Music"));
    pressAnywhere(shell, "Music");
    REQUIRE(shell.application->hasModal());
    pressInDialog(shell, "Move");
    shell.press(Action::Down);
    shell.press(Action::Confirm);
    CHECK(shell.session.settings().customTopics);
    {
        const auto topics = app::topicsOf(shell.session.settings().homeRows);
        REQUIRE(topics.size() == 5);
        CHECK(topics[0] == "Video games");
        CHECK(topics[1] == "Music");
        CHECK(shell.session.settings().homeRows.size() == 8);  // the three built-in rows stay in their places
    }
    {
        std::vector<std::string> labels;
        texts(*shell.application->focus().focused(), labels);
        REQUIRE_FALSE(labels.empty());
        CHECK(labels.front() == "Music");  // the moved topic keeps the focus
    }
    pressAnywhere(shell, "Science");
    pressAnywhere(shell, "Remove");
    CHECK(app::topicsOf(shell.session.settings().homeRows).size() == 4);
    pressAnywhere(shell, "Add a topic");
    typeInEditor(shell, "Cooking");
    CHECK(app::topicsOf(shell.session.settings().homeRows).back() == "Cooking");
    CHECK(shows(*shell.application, "Cooking"));
    pressAnywhere(shell, "Restore the default topics");
    CHECK_FALSE(shell.session.settings().customTopics);
    CHECK(app::homeTopics(shell.session).front() == "Music");
}

TEST_CASE("settings: an Invidious address must be https") {
    Shell shell;
    openSettings(shell, "Playback");
    pressAnywhere(shell, "Invidious instance");
    typeInEditor(shell, "http://plain.example");
    CHECK(shell.session.settings().invidious.empty());
    pressAnywhere(shell, "Invidious instance");
    typeInEditor(shell, "https://inv.example/");
    CHECK(shell.session.settings().invidious == "https://inv.example");
    CHECK(shows(*shell.application, "https://inv.example"));
}

TEST_CASE("settings: the account, and signing out forgets it (and revokes it in the installed app)") {
    Shell shell;
    signIn(shell);
    openSettings(shell, "Account and history");
    CHECK(shows(*shell.application, "YouTube account"));
    CHECK(shows(*shell.application, "D\xC3\xA9mo"));
    pressAnywhere(shell, "Sign out");
    REQUIRE(shell.application->hasModal());
    shell.press(Action::Confirm);  // the dialog's "Sign out"
    shell.frames(5);
    CHECK_FALSE(shell.session.account().signedIn());
    const auto revoked = shell.youtube.requestsTo("/revoke");
#ifdef PLAYTUBE_DEV
    CHECK(revoked.empty());  // the development app shares the installed app's sign-in: never revoked from here
#else
    REQUIRE(revoked.size() == 1);
    CHECK(revoked[0].body.find("demo-refresh-token") != std::string::npos);
#endif
    CHECK_FALSE(shows(*shell.application, "YouTube account"));
    // back on Account and history, as it is signed out; Back: the cards
    CHECK(shell.application->depth() == 2);
    CHECK(shows(*shell.application, "History on this console (without an account)"));
    shell.press(Action::Back);
    CHECK(shell.application->depth() == 1);
}

TEST_CASE("settings: signing in from Account and history comes back to that page, signed in") {
    Shell shell;
    openSettings(shell, "Account and history");
    pressAnywhere(shell, "Sign in");
    shell.frames(7 * 60);  // the first poll (5 s) brings the tokens
    REQUIRE(shell.session.account().signedIn());
    shell.frames(5);
    CHECK(shell.application->depth() == 2);
    CHECK(shows(*shell.application, "YouTube account"));
    shell.press(Action::Back);
    CHECK(shell.application->depth() == 1);
}

TEST_CASE("settings: adding a topic already there changes nothing, not even the defaults") {
    Shell shell;
    openSettings(shell, "Home and videos");
    pressAnywhere(shell, "Home topics");
    pressAnywhere(shell, "Add a topic");
    typeInEditor(shell, "Music");
    CHECK_FALSE(shell.session.settings().customTopics);
    CHECK(shell.session.settings().homeRows.empty());
}
