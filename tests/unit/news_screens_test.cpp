#include <doctest/doctest.h>

#include <chrono>
#include <fstream>
#include <thread>
#include <string>
#include <vector>

#include "app/local_library.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/video_pages.hpp"
#include "support/shell_harness.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

// a profile that saw nothing yet (not a first run: what the feed shows is new)
std::string freshNews(Shell& shell, const std::string& name = "news.json") {
    const std::string path = shell.dir.path + "/" + name;
    std::ofstream(path, std::ios::trunc) << R"({"version":1,"seen":[]})";
    shell.session.setNewsFile(path);
    return path;
}

void openTab(Shell& shell, app::Tab tab) {
    shell.application->replace(app::makeTab(shell.session, tab));
    shell.frames(10);
}

bool tabDot(Shell& shell, const std::string& name) {
    std::vector<app::NavTab*> tabs;
    findViews<app::NavTab>(*shell.application->top(), tabs);
    for (app::NavTab* tab : tabs) {
        std::vector<std::string> all;
        texts(*tab, all);
        if (!all.empty() && all.front() == name) {
            return tab->badge && tab->badge();
        }
    }
    FAIL("no tab " << name);
    return false;
}

// the dots shown on the screen's cards
int cardDots(Shell& shell) {
    int count = 0;
    std::vector<ui::View*> pending{shell.application->top()};
    while (!pending.empty()) {
        ui::View* view = pending.back();
        pending.pop_back();
        if (!view->visible) {
            continue;
        }
        if (view->name == "new dot") {
            ++count;
        }
        for (const auto& child : view->children()) {
            pending.push_back(child.get());
        }
    }
    return count;
}

}  // namespace

TEST_CASE("news: the Subscriptions tab gets a dot when the home's feed has a video not seen; opening it marks them") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    openTab(shell, app::Tab::Home);
    CHECK(tabDot(shell, "Subscriptions"));
    CHECK(tabDot(shell, "Channels"));  // the fixture's feed marks one channel
    openTab(shell, app::Tab::Subscriptions);
    CHECK(cardDots(shell) > 0);          // the videos new at this visit
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
    openTab(shell, app::Tab::Home);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
    openTab(shell, app::Tab::Subscriptions);
    CHECK(cardDots(shell) == 0);  // seen at the last visit
}

TEST_CASE("news: signed out, the followed channels' feeds read at start give the dot; the tab then asks nothing") {
    Shell shell;
    app::LocalChannel followed;
    followed.id = "UCSJ4gkVC6NrvII8umztf0Ow";
    followed.name = "Lofi Girl";
    REQUIRE(shell.session.library().follow(followed));
    freshNews(shell);
    shell.session.refreshLocalNews();
    shell.frames(10);
    const std::size_t asked = shell.youtube.requestsTo("/feeds/videos.xml").size();
    CHECK(asked == 1);
    openTab(shell, app::Tab::Home);
    CHECK(tabDot(shell, "Subscriptions"));
    openTab(shell, app::Tab::Subscriptions);
    CHECK(shell.youtube.requestsTo("/feeds/videos.xml").size() == asked);  // kept 15 minutes: nothing asked
    CHECK(cardDots(shell) > 0);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
}

TEST_CASE("news: signed in, the Channels tab's card of a channel YouTube marks has a dot") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    openTab(shell, app::Tab::Channels);
    CHECK(cardDots(shell) == 1);  // the fixture marks one of the channels
}

TEST_CASE("news: each profile its own seen videos; nothing new at a profile's first run") {
    Shell shell;
    signIn(shell);
    const std::string first = freshNews(shell, "a.json");
    openTab(shell, app::Tab::Subscriptions);  // all seen now in a.json
    shell.session.setNewsFile(shell.dir.path + "/b.json");  // another profile, never run
    openTab(shell, app::Tab::Home);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
    shell.session.setNewsFile(first);
    openTab(shell, app::Tab::Home);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
}

TEST_CASE("news: nothing is asked while a video plays") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    openTab(shell, app::Tab::Home);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    const std::size_t browses = shell.youtube.requestsTo("/youtubei/v1/browse").size();
    const std::size_t feeds = shell.youtube.requestsTo("/feeds/videos.xml").size();
    shell.frames(600);  // 10 s of frames
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").size() == browses);
    CHECK(shell.youtube.requestsTo("/feeds/videos.xml").size() == feeds);
}

TEST_CASE("news: a sign-out drops the account's dots; signing in again does not mark all its videos new") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    openTab(shell, app::Tab::Home);
    REQUIRE(tabDot(shell, "Subscriptions"));
    REQUIRE(tabDot(shell, "Channels"));
    shell.session.account().forget();  // signed out (Settings, or a refused sign-in)
    openTab(shell, app::Tab::Home);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
    CHECK_FALSE(tabDot(shell, "Channels"));
    signIn(shell);
    openTab(shell, app::Tab::Home);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));  // what the account shows now is taken as seen
}

TEST_CASE("news: a video opened while the followed channels' feeds are read stops the reading") {
    Shell shell;
    for (const char* id : {"UCaaaaaaaaaaaaaaaaaaaaa1", "UCaaaaaaaaaaaaaaaaaaaaa2", "UCaaaaaaaaaaaaaaaaaaaaa3",
                           "UCaaaaaaaaaaaaaaaaaaaaa4", "UCaaaaaaaaaaaaaaaaaaaaa5"}) {
        app::LocalChannel followed;
        followed.id = id;
        followed.name = id;
        REQUIRE(shell.session.library().follow(followed));
    }
    freshNews(shell);
    shell.youtube.holdFeeds(true);
    shell.session.synchronous = false;
    shell.session.refreshLocalNews();
    for (int i = 0; i < 200 && shell.youtube.requestsTo("/feeds/videos.xml").size() < 2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(shell.youtube.requestsTo("/feeds/videos.xml").size() == 2);  // two at a time, both held
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    app::openVideo(shell.session, "dQw4w9WgXcQ");  // a video: nothing more is asked
    shell.youtube.holdFeeds(false);
    for (int i = 0; i < 50; ++i) {
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(shell.youtube.requestsTo("/feeds/videos.xml").size() == 2);
    shell.session.synchronous = true;
}

TEST_CASE("news: with the Shorts hidden, a new Short lights no dot (no card of it would have one)") {
    Shell shell;
    freshNews(shell);
    youtube::Video video;
    video.id = "shortAAAAAA";
    video.title = "A Short";
    video.channelId = "UCSJ4gkVC6NrvII8umztf0Ow";
    video.channelName = "Lofi Girl";
    video.isShort = true;
    youtube::VideoPage page;
    page.items.push_back(video);
    shell.session.settings().shorts = false;
    shell.session.noteSubscriptionsFeed(page, false);
    CHECK_FALSE(shell.session.news().subscriptionsHaveNew());
    CHECK_FALSE(shell.session.news().channelsHaveNew());
    shell.session.settings().shorts = true;  // shown: the same Short is new
    shell.session.noteSubscriptionsFeed(page, false);
    CHECK(shell.session.news().subscriptionsHaveNew());
}

TEST_CASE("news: the home's feed read as Playtube closes (no application left) is not noted") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    const app::First feed = app::subscriptionsFeed(shell.session);
    shell.application.reset();
    shell.session.synchronous = false;  // as in the app: only tests note inline
    REQUIRE(feed(core::CancelToken{}).ok());
    CHECK_FALSE(shell.session.news().subscriptionsHaveNew());
    shell.session.synchronous = true;
}
