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
    std::ofstream(path, std::ios::trunc) << R"({"version":1,"seen":[],"channelSeen":[]})";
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

// the dots shown under `root` (the screen's cards, else its own)
int cardDots(Shell& shell, ui::View* root = nullptr) {
    int count = 0;
    std::vector<ui::View*> pending{root != nullptr ? root : shell.application->top()};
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

// the dots of the Subscriptions tab's channels
int rowDots(Shell& shell) {
    ui::View* row = anyNamed(*shell.application->top(), "channels row");
    return row != nullptr && row->visible ? cardDots(shell, row) : 0;
}

}  // namespace

TEST_CASE("news: the Subscriptions tab gets a dot when the home's feed has a video not seen; opening it marks them") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    openTab(shell, app::Tab::Home);
    CHECK(tabDot(shell, "Subscriptions"));
    openTab(shell, app::Tab::Subscriptions);
    CHECK(cardDots(shell) > rowDots(shell));  // the videos new at this visit
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
    openTab(shell, app::Tab::Home);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
    openTab(shell, app::Tab::Subscriptions);
    CHECK(cardDots(shell) == rowDots(shell));  // the videos were seen at the last visit (the channels' dots stay)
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
    CHECK(cardDots(shell) > rowDots(shell));
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
}

TEST_CASE("news: a new video opened from the Subscriptions tab has no dot when Back brings the tab again") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    openTab(shell, app::Tab::Home);
    openTab(shell, app::Tab::Subscriptions);
    const int before = cardDots(shell);
    REQUIRE(before > 0);
    auto* card = findView<app::VideoCard>(*shell.application->top());
    REQUIRE(card != nullptr);
    REQUIRE(shell.application->focus().focus(card));
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 1);
    CHECK(cardDots(shell) == before - 1);
}

TEST_CASE("news: a video opened from the home counts as seen for the Subscriptions tab's dot") {
    Shell shell;
    signIn(shell);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    std::string seen;
    for (int i = 1; i <= 13; ++i) {
        if (i != 3) {
            seen += std::string(seen.empty() ? "" : ",") + "\"demoVideo" + (i < 10 ? "0" : "") + std::to_string(i) +
                    "\"";
        }
    }
    const std::string path = shell.dir.path + "/news.json";
    std::ofstream(path, std::ios::trunc) << "{\"version\":1,\"seen\":[" << seen << "],\"channelSeen\":[]}";
    shell.session.setNewsFile(path);
    openTab(shell, app::Tab::Home);
    REQUIRE(tabDot(shell, "Subscriptions"));
    std::vector<app::VideoCard*> cards;
    findViews<app::VideoCard>(*shell.application->top(), cards);
    app::VideoCard* target = nullptr;
    for (app::VideoCard* card : cards) {
        std::vector<std::string> all;
        texts(*card, all);
        for (const std::string& text : all) {
            target = text == "Vid\xC3\xA9o 3" ? card : target;
        }
    }
    REQUIRE(target != nullptr);
    REQUIRE(shell.application->focus().focus(target));
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    shell.press(Action::Back);
    shell.frames(10);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
}

TEST_CASE("subscriptions: a channel's dot goes once its page was opened, redrawn on Back with no request") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    openTab(shell, app::Tab::Subscriptions);
    CHECK(rowDots(shell) == 3);  // Chaîne 2, 3 and 4 have videos in the feed; Lofi Girl and the fifth have none
    ui::View* row = anyNamed(*shell.application->top(), "channels row");
    REQUIRE(row != nullptr);
    REQUIRE(shell.application->focus().focus(row));
    shell.press(Action::Right);  // past the round All
    for (int i = 0; i < 12 && rowDots(shell) > 0; ++i) {
        ui::View* round = shell.application->focus().focused();
        REQUIRE(row->isAncestorOf(round));
        shell.press(Action::Confirm);  // the focused channel's page
        shell.frames(10);
        REQUIRE(shell.application->depth() == 2);
        const std::size_t browses = shell.youtube.requestsTo("/youtubei/v1/browse").size();
        shell.press(Action::Back);
        shell.frames(10);
        CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").size() == browses);  // the screen asks nothing
        CHECK(shell.application->focus().focused() == round);  // the focus stays on the channel
        shell.press(Action::Right);
        shell.frames(3);
    }
    CHECK(rowDots(shell) == 0);
    CHECK(cardDots(shell) > 0);  // the videos keep theirs (opening a channel is not a visit of the tab)
}

TEST_CASE("news: opening the Subscriptions tab leaves the channels' dots as they are") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    openTab(shell, app::Tab::Subscriptions);
    openTab(shell, app::Tab::Subscriptions);
    CHECK(cardDots(shell) == rowDots(shell));  // the videos were seen at the first visit
    CHECK(rowDots(shell) == 3);
}

TEST_CASE("news: signed out, a followed channel's dot goes once its page was opened") {
    Shell shell;
    app::LocalChannel followed;
    followed.id = "UCSJ4gkVC6NrvII8umztf0Ow";
    followed.name = "Lofi Girl";
    REQUIRE(shell.session.library().follow(followed));
    freshNews(shell);
    shell.session.refreshLocalNews();
    shell.frames(10);
    openTab(shell, app::Tab::Subscriptions);
    REQUIRE(rowDots(shell) == 1);
    ui::View* row = anyNamed(*shell.application->top(), "channels row");
    REQUIRE(row != nullptr);
    REQUIRE(shell.application->focus().focus(row));
    shell.press(Action::Right);  // past the round All
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(rowDots(shell) == 0);
}

TEST_CASE("subscriptions: every channel's page has the dots of the row; \"Mark all as seen\" takes them all, for good") {
    Shell shell;
    signIn(shell);
    const std::string file = freshNews(shell);
    openTab(shell, app::Tab::Subscriptions);
    REQUIRE(rowDots(shell) == 3);
    const auto asked = [&shell] { return shell.youtube.requestsTo("/youtubei/v1/browse").size(); };
    const std::size_t before = asked();
    ui::View* row = anyNamed(*shell.application->top(), "channels row");
    REQUIRE(shell.application->focus().focus(row));
    CHECK(cardDots(shell, shell.application->focus().focused()) == 0);  // All has none
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    CHECK(cardDots(shell) == 3);
    ui::View* grid = anyNamed(*shell.application->top(), "channels grid");
    REQUIRE(grid != nullptr);
    CHECK(grid->isAncestorOf(shell.application->focus().focused()));  // not the button above it
    shell.press(Action::Up);
    ui::View* button = findPressable(*shell.application->top(), "Mark all as seen");
    REQUIRE(button != nullptr);
    REQUIRE(shell.application->focus().focused() == button);
    shell.press(Action::Confirm);
    shell.frames(5);
    CHECK(cardDots(shell) == 0);
    CHECK_FALSE(shows(*shell.application, "Mark all as seen"));
    CHECK(grid->isAncestorOf(shell.application->focus().focused()));
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 1);
    CHECK(rowDots(shell) == 0);
    CHECK(asked() == before);
    shell.session.setNewsFile(file);  // Playtube started again
    openTab(shell, app::Tab::Subscriptions);
    CHECK(rowDots(shell) == 0);
}

TEST_CASE("subscriptions: signed out, \"Mark all as seen\" takes the followed channels' dots the same way") {
    Shell shell;
    REQUIRE(shell.session.followLocally({"UCSJ4gkVC6NrvII8umztf0Ow", "Lofi Girl", ""}, true));
    const std::string file = freshNews(shell);
    openTab(shell, app::Tab::Subscriptions);
    REQUIRE(rowDots(shell) == 1);
    REQUIRE(shell.application->focus().focus(anyNamed(*shell.application->top(), "channels row")));
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    CHECK(cardDots(shell) == 1);
    pressAnywhere(shell, "Mark all as seen");
    CHECK(cardDots(shell) == 0);
    CHECK_FALSE(shows(*shell.application, "Mark all as seen"));
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 1);
    CHECK(rowDots(shell) == 0);
    shell.session.setNewsFile(file);  // Playtube started again
    openTab(shell, app::Tab::Subscriptions);
    CHECK(rowDots(shell) == 0);
}

TEST_CASE("subscriptions: back on every channel's page, the one opened lost its dot; the button goes with the last") {
    Shell shell;
    signIn(shell);
    freshNews(shell);
    openTab(shell, app::Tab::Subscriptions);
    REQUIRE(shell.application->focus().focus(anyNamed(*shell.application->top(), "channels row")));
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    for (int left = 2; left >= 0; --left) {  // the three with a dot are the first three
        ui::View* card = shell.application->focus().focused();
        shell.press(Action::Confirm);
        shell.frames(10);
        REQUIRE(shell.application->depth() == 3);
        shell.press(Action::Back);
        shell.frames(10);
        REQUIRE(shell.application->depth() == 2);
        CHECK(cardDots(shell) == left);
        CHECK(shows(*shell.application, "Mark all as seen") == (left > 0));
        CHECK(shell.application->focus().focused() == card);
        shell.press(Action::Right);
    }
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
    shell.session.account().forget();  // signed out (Settings, or a refused sign-in)
    openTab(shell, app::Tab::Home);
    CHECK_FALSE(tabDot(shell, "Subscriptions"));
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
    CHECK_FALSE(shell.session.news().channelHasNew("UCSJ4gkVC6NrvII8umztf0Ow", "Lofi Girl"));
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
