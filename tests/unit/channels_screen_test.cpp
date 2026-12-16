#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "app/shell/screens.hpp"
#include "support/shell_harness.hpp"
#include "ui/i18n.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

void open(Shell& shell, app::Tab tab) {
    shell.application->replace(app::makeTab(shell.session, tab));
    shell.frames(10);
}

// where `text` comes among the texts shown (-1: not shown)
int place(Shell& shell, const std::string& text) {
    std::vector<std::string> all;
    texts(shell.application->root(), all);
    const auto found = std::find(all.begin(), all.end(), text);
    return found == all.end() ? -1 : static_cast<int>(found - all.begin());
}

}  // namespace

TEST_CASE("channels signed in: the subscribed channels and their subscribers, those with the newest videos first") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Channels);
    bool asked = false;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/browse")) {
        asked = asked || (request.body.find("FEchannels") != std::string::npos &&
                          request.authorization == "Bearer demo-access-token");
    }
    CHECK(asked);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").size() == 2);  // the channels and the feed, no more
    CHECK(shows(*shell.application, "Lofi Girl"));
    CHECK(shows(*shell.application, "15,8 M d'abonn\xC3\xA9s"));
    // the feed's newest videos are Chaîne 2's, 3's and 4's: before Lofi Girl, first in YouTube's list
    REQUIRE(place(shell, "Cha\xC3\xAEne 2") >= 0);
    CHECK(place(shell, "Cha\xC3\xAEne 2") < place(shell, "Cha\xC3\xAEne 3"));
    CHECK(place(shell, "Cha\xC3\xAEne 4") < place(shell, "Lofi Girl"));
    // the first card has the focus; a press opens the channel's page
    const std::size_t before = shell.youtube.requestsTo("/youtubei/v1/browse").size();
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.application->depth() == 2);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").size() > before);
}

TEST_CASE("channels signed out: the channels followed on the console, or the invitation to sign in") {
    Shell shell;
    open(shell, app::Tab::Channels);
    CHECK(shows(*shell.application, ui::tr("subscriptions.local_empty")));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").empty());
    app::LocalChannel followed;
    followed.id = "UCSJ4gkVC6NrvII8umztf0Ow";
    followed.name = "Lofi Girl";
    REQUIRE(shell.session.library().follow(followed));
    open(shell, app::Tab::Channels);
    CHECK(shows(*shell.application, "Lofi Girl"));
    CHECK(shows(*shell.application, "L"));  // no picture of it on the console: its initial in the circle
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").empty());  // the console's own list: no one is asked
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.application->depth() == 2);
}

TEST_CASE("channels: L1 and R1 go through the tabs, Channels between Subscriptions and Library") {
    Shell shell;
    open(shell, app::Tab::Subscriptions);
    shell.press(Action::R1);
    shell.frames(5);
    CHECK(shows(*shell.application, ui::tr("shell.tab.channels")));
    CHECK(shows(*shell.application, ui::tr("subscriptions.local_empty")));  // the Channels tab, signed out
    shell.press(Action::R1);
    shell.frames(5);
    CHECK(shows(*shell.application, ui::tr("library.local_empty")));
}
