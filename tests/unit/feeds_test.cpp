#include <doctest/doctest.h>

#include <string>

#include "app/shell/cards.hpp"
#include "app/shell/screens.hpp"
#include "support/shell_harness.hpp"
#include "app/shell/local_feed.hpp"
#include "ui/i18n.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

void open(Shell& shell, app::Tab tab) {
    shell.application->replace(app::makeTab(shell.session, tab));
    shell.frames(10);
}

// the round channels above the Subscriptions tab's videos
std::size_t rounds(Shell& shell) {
    ui::View* row = anyNamed(*shell.application->top(), "channels row");
    return row != nullptr && row->visible ? row->children().size() - 1 : 0;  // without the round All
}

}  // namespace

TEST_CASE("subscriptions and library signed out: an invitation that signs in and comes back") {
    Shell shell;
    open(shell, app::Tab::Subscriptions);
    CHECK(shows(*shell.application, ui::tr("subscriptions.local_empty")));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").empty());
    open(shell, app::Tab::Library);
    CHECK(shows(*shell.application, ui::tr("library.local_empty")));
    shell.press(Action::Down);  // from the tab to the invitation's button
    shell.press(Action::Confirm);
    shell.frames(6 * 60);  // the code, then the first poll gives the tokens
    shell.frames(10);
    CHECK(shell.session.account().signedIn());
    CHECK(shows(*shell.application, "History"));  // back on the library
    CHECK(shows(*shell.application, "Watch later"));
}

TEST_CASE("subscriptions signed in: the feed with the token, more pages") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    const auto browses = shell.youtube.requestsTo("/youtubei/v1/browse");
    REQUIRE_FALSE(browses.empty());
    CHECK(browses[0].body.find("FEsubscriptions") != std::string::npos);
    CHECK(browses[0].authorization == "Bearer demo-access-token");
    REQUIRE(findView<app::VideoCard>(shell.application->root()) != nullptr);
    // the next page, with the token too
    bool more = false;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/browse")) {
        more = more || (request.body.find("\"continuation\"") != std::string::npos &&
                        request.authorization == "Bearer demo-access-token");
    }
    if (!more) {
        auto* grid = findView<ui::Grid>(shell.application->root());
        REQUIRE(grid != nullptr);
        REQUIRE(shell.application->focus().focus(grid));
        for (int i = 0; i < 4; ++i) {
            shell.press(Action::Down);
        }
        for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/browse")) {
            more = more || request.body.find("\"continuation\"") != std::string::npos;
        }
    }
    CHECK(more);
}

TEST_CASE("library signed in: history and watch later rows") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Library);
    CHECK(shows(*shell.application, "History"));
    CHECK(shows(*shell.application, "Watch later"));
    const auto browses = shell.youtube.requestsTo("/youtubei/v1/browse");
    REQUIRE(browses.size() >= 2);
    CHECK(browses[0].body.find("FEhistory") != std::string::npos);
    CHECK(browses[1].body.find("VLWL") != std::string::npos);
}

TEST_CASE("a revoked sign-in on a feed: the tab comes back signed out, with the invitation") {
    Shell shell;
    signIn(shell);
    shell.youtube.failNext("/youtubei/v1/browse", 401);
    shell.youtube.revokeRefreshToken("demo-refresh-token");
    open(shell, app::Tab::Subscriptions);
    shell.frames(5);
    CHECK_FALSE(shell.session.account().signedIn());
    CHECK(shows(*shell.application, ui::tr("subscriptions.local_empty")));
    CHECK(shows(*shell.application, "Sign in"));  // the bar too: no account initial any more
}

TEST_CASE("home signed in: a revoked sign-in brings the home back signed out") {
    Shell shell;
    signIn(shell);
    shell.youtube.failNext("/youtubei/v1/browse", 401);
    shell.youtube.revokeRefreshToken("demo-refresh-token");
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = app::defaultHomeRows({"Cuisine"});
    open(shell, app::Tab::Home);
    shell.frames(5);
    CHECK_FALSE(shell.session.account().signedIn());
    CHECK_FALSE(shows(*shell.application, "For you"));
    CHECK(shows(*shell.application, "Cuisine"));
}

TEST_CASE("Up from the sign-in invitation lands on the current tab") {
    Shell shell;
    open(shell, app::Tab::Library);
    auto* bar = findView<app::NavBar>(shell.application->root());
    REQUIRE(bar != nullptr);
    shell.press(Action::Down);
    REQUIRE(shell.application->focus().focused() != bar->currentTab());
    shell.press(Action::Up);
    CHECK(shell.application->focus().focused() == bar->currentTab());
}

TEST_CASE("without an account: a channel is followed on the console and its videos fill the Subscriptions tab") {
    Shell shell;
    shell.session.setLibraryFile(shell.dir.path + "/library.json");
    app::openChannel(shell.session, "UCSJ4gkVC6NrvII8umztf0Ow");
    shell.frames(10);
    CHECK(shows(*shell.application, "Lofi Girl"));
    pressAnywhere(shell, "Subscribe");
    CHECK(shell.session.library().follows("UCSJ4gkVC6NrvII8umztf0Ow"));
    CHECK(shows(*shell.application, "Subscribed"));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/subscription/subscribe").empty());  // nothing sent: no account
    CHECK(app::LocalLibrary(shell.dir.path + "/library.json").channels().size() == 1);  // saved at once

    open(shell, app::Tab::Subscriptions);
    CHECK(rounds(shell) == 1);
    CHECK(showsSomewhere(*shell.application, "christmas lofi"));
    const auto feeds = shell.youtube.requestsTo("/feeds/videos.xml");
    REQUIRE(feeds.size() == 1);
    CHECK(feeds[0].target == "/feeds/videos.xml?channel_id=UCSJ4gkVC6NrvII8umztf0Ow");
    CHECK(feeds[0].authorization.empty());
    open(shell, app::Tab::Subscriptions);  // back on the tab soon after: nothing is asked again
    CHECK(shell.youtube.requestsTo("/feeds/videos.xml").size() == 1);
    // the channel's round opens its page, where it can be dropped
    REQUIRE(shell.application->focus().focus(anyNamed(*shell.application->top(), "channels row")));
    shell.press(Action::Right);  // past the round All
    shell.press(Action::Confirm);
    shell.frames(10);
    pressAnywhere(shell, "Subscribed");
    CHECK_FALSE(shell.session.library().follows("UCSJ4gkVC6NrvII8umztf0Ow"));
    CHECK(shows(*shell.application, "Subscribe"));
}

TEST_CASE("without an account: a channel whose feed fails is left out; when none answers the tab says so") {
    Shell shell;
    shell.session.followLocally({"UCgone0000000000000000aa", "Gone", ""}, true);
    shell.session.followLocally({"UCSJ4gkVC6NrvII8umztf0Ow", "Lofi Girl", ""}, true);
    open(shell, app::Tab::Subscriptions);
    CHECK(rounds(shell) == 2);
    CHECK(showsSomewhere(*shell.application, "christmas lofi"));
    shell.session.followLocally({"UCSJ4gkVC6NrvII8umztf0Ow", "", ""}, false);
    open(shell, app::Tab::Subscriptions);
    CHECK_FALSE(showsSomewhere(*shell.application, "christmas lofi"));
    CHECK(findView<app::VideoCard>(shell.application->root()) == nullptr);
    CHECK(findPressable(shell.application->root(), ui::tr("ui.retry")) != nullptr);
}

TEST_CASE("without an account: the videos watched are listed in the Library; not when signed in or turned off") {
    Shell shell;
    youtube::Video video;
    video.id = "jfKfPfyJRdk";
    video.title = "lofi hip hop radio";
    video.channelName = "Lofi Girl";
    shell.session.rememberWatched(video);
    open(shell, app::Tab::Library);
    CHECK(shows(*shell.application, "History"));
    CHECK(showsSomewhere(*shell.application, "lofi hip hop radio"));
    CHECK_FALSE(shows(*shell.application, "Watch later"));  // the account's: not without one
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").empty());

    shell.session.settings().localHistory = false;
    video.id = "aaaaaaaaaaa";
    shell.session.rememberWatched(video);
    CHECK(shell.session.library().watched().size() == 1);
    shell.session.settings().localHistory = true;
    signIn(shell);
    video.id = "bbbbbbbbbbb";
    shell.session.rememberWatched(video);  // signed in: YouTube's own history holds it
    CHECK(shell.session.library().watched().size() == 1);
}

TEST_CASE("signing in with channels followed on the console asks what to do with them") {
    Shell shell;
    shell.session.followLocally({"UCSJ4gkVC6NrvII8umztf0Ow", "Lofi Girl", ""}, true);
    shell.session.followLocally({"UCaaaaaaaaaaaaaaaaaaaaaa", "Another", ""}, true);
    app::offerLocalSubscriptions(shell.session);  // signed out: nothing
    CHECK_FALSE(shell.application->hasModal());
    signIn(shell);
    open(shell, app::Tab::Home);
    app::offerLocalSubscriptions(shell.session);
    shell.frames(5);
    REQUIRE(shell.application->hasModal());
    CHECK(showsSomewhere(*shell.application, "without an account: 2."));
    pressAnywhere(shell, "Add to my account");
    const auto sent = shell.youtube.requestsTo("/youtubei/v1/subscription/subscribe");
    REQUIRE(sent.size() == 2);
    CHECK(sent[0].authorization == "Bearer demo-access-token");
    CHECK(sent[0].body.find("UCaaaaaaaaaaaaaaaaaaaaaa") != std::string::npos);
    CHECK(shell.application->toastText() == "Channels added to your subscriptions: 2 of 2.");
    CHECK(shell.session.library().channels().size() == 2);  // they stay on the console

    Shell keep;
    keep.session.followLocally({"UCSJ4gkVC6NrvII8umztf0Ow", "Lofi Girl", ""}, true);
    signIn(keep);
    open(keep, app::Tab::Home);
    app::offerLocalSubscriptions(keep.session);
    keep.frames(5);
    pressAnywhere(keep, "Keep them on the console only");
    CHECK_FALSE(keep.application->hasModal());
    CHECK(keep.youtube.requestsTo("/youtubei/v1/subscription/subscribe").empty());
}

TEST_CASE("the feeds of several channels become one list, newest first, each with how long ago") {
    Shell shell;  // (the English texts)
    std::vector<youtube::FeedVideo> videos(4);
    videos[0].video.id = "old00000000";
    videos[0].published = 1000;
    videos[1].video.id = "new00000000";
    videos[1].published = 1000000;
    videos[2].video.id = "mid00000000";
    videos[2].published = 500000;
    videos[3].video.id = "new00000000";  // the same video from two feeds: once
    videos[3].published = 1000000;
    const youtube::VideoPage page = app::mergedFeed(videos, 1000000 + 3 * 86400, 10);
    REQUIRE(page.items.size() == 3);
    CHECK(page.items[0].id == "new00000000");
    CHECK(page.items[0].publishedText == "3 days ago");
    CHECK(page.items[2].id == "old00000000");
    CHECK(app::mergedFeed(videos, 2000000, 2).items.size() == 2);
    CHECK(app::agoText(-5).empty());
    CHECK(app::agoText(30) == "just now");
    CHECK(app::agoText(60) == "1 minute ago");
    CHECK(app::agoText(2 * 3600 + 5) == "2 hours ago");
    CHECK(app::agoText(8 * 86400) == "1 week ago");
    CHECK(app::agoText(70 * 86400) == "2 months ago");
    CHECK(app::agoText(800 * 86400) == "2 years ago");
}

TEST_CASE("signing in from the setup with channels followed: the question shows over the setup, and is asked once") {
    Shell shell;
    shell.session.setLibraryFile(shell.dir.path + "/library.json");
    shell.session.followLocally({"UCSJ4gkVC6NrvII8umztf0Ow", "Lofi Girl", ""}, true);
    shell.application->replace(app::makeSetup(shell.session));
    shell.frames(10);
    pressAnywhere(shell, "Continue");
    shell.frames(5);
    pressAnywhere(shell, "Google account");
    shell.frames(6 * 60);  // the code, then the first poll gives the tokens
    shell.frames(10);
    REQUIRE(shell.session.account().signedIn());
    REQUIRE(shell.application->hasModal());  // still there after the setup's page came back
    CHECK(showsSomewhere(*shell.application, "without an account: 1."));
    pressAnywhere(shell, "Keep them on the console only");
    CHECK_FALSE(shell.application->hasModal());
    CHECK(showsSomewhere(*shell.application, "You are signed in."));
    CHECK(showsSomewhere(*shell.application, "Step 2 of 4"));
    // not asked again at the next sign-in, and that is kept across a restart…
    app::offerLocalSubscriptions(shell.session);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(app::LocalLibrary(shell.dir.path + "/library.json").offered());
    // …until another channel is followed
    shell.session.library().follow({"UCaaaaaaaaaaaaaaaaaaaaaa", "Another", ""});
    app::offerLocalSubscriptions(shell.session);
    shell.frames(5);
    CHECK(shell.application->hasModal());
}

TEST_CASE("without an account: a visit of the tab asks 40 channels at most, and what was read is kept") {
    Shell shell;
    for (int i = 0; i < 45; ++i) {
        char id[32];
        std::snprintf(id, sizeof(id), "UC%022d", i);
        shell.session.library().follow({id, "c", ""});
    }
    open(shell, app::Tab::Subscriptions);
    CHECK(shell.youtube.requestsTo("/feeds/videos.xml").size() == 40);
    open(shell, app::Tab::Subscriptions);  // the five left, not the forty again
    CHECK(shell.youtube.requestsTo("/feeds/videos.xml").size() == 45);
    open(shell, app::Tab::Subscriptions);
    CHECK(shell.youtube.requestsTo("/feeds/videos.xml").size() == 45);
}
