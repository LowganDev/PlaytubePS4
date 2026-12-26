#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "app/shell/screens.hpp"
#include "support/files.hpp"
#include "support/shell_harness.hpp"
#include "youtube/parse.hpp"

using namespace playtube;
using namespace playtube::test;
using namespace playtube::youtube;

namespace {

ui::View* onTop(Shell& shell, const std::string& name) { return anyNamed(*shell.application->top(), name); }

void openSubscriptions(Shell& shell) {
    shell.application->replace(app::makeTab(shell.session, app::Tab::Subscriptions));
    shell.frames(10);
}

// presses the first round of the Subscriptions tab's row
void pressFirstRound(Shell& shell) {
    ui::View* row = onTop(shell, "channels row");
    REQUIRE(row != nullptr);
    REQUIRE(row->visible);
    REQUIRE(shell.application->focus().focus(row));
    shell.press(Action::Confirm);
    shell.frames(10);
}

// the names on the page of every channel, line by line
std::vector<std::string> pageNames(Shell& shell) {
    std::vector<std::pair<std::pair<float, float>, std::string>> cards;
    if (ui::View* grid = onTop(shell, "channels grid")) {
        for (const auto& card : grid->children()) {
            const auto* name = dynamic_cast<ui::Label*>(anyNamed(*card, "channel name"));
            REQUIRE(name != nullptr);
            cards.push_back({{card->frame.y, card->frame.x}, name->text()});
        }
    }
    std::sort(cards.begin(), cards.end());
    std::vector<std::string> names;
    for (const auto& card : cards) {
        names.push_back(card.second);
    }
    return names;
}

std::string focusedChannel(Shell& shell) {
    ui::View* focused = shell.application->focus().focused();
    const auto* name = focused != nullptr ? dynamic_cast<ui::Label*>(anyNamed(*focused, "channel name")) : nullptr;
    return name != nullptr ? name->text() : std::string();
}

std::string followedId(int index) { return "UCbbbbbbbbbbbbbbbbbbbbb" + std::to_string(index); }

std::size_t asked(Shell& shell) {
    return shell.youtube.requestsTo("/youtubei/v1/browse").size() + shell.youtube.requestsTo("/feeds/videos.xml").size();
}

}  // namespace

TEST_CASE("channels: the TV client's list of subscribed channels, with their subscribers") {
    const auto channels = parseChannelTiles(test::readFixture("youtube/tv_channels.json"));
    REQUIRE(channels.ok());
    REQUIRE(channels.value().size() == 5);
    const Channel& first = channels.value()[0];
    CHECK(first.id == "UCSJ4gkVC6NrvII8umztf0Ow");
    CHECK(first.name == "Lofi Girl");
    CHECK(first.handle == "@LofiGirl");
    CHECK(first.subscribersText == "15,8 M d'abonn\xC3\xA9s");
    CHECK(first.avatar == "https://yt3.googleusercontent.com/demo-avatar=s176-c-k-c0x00ffffff-no-rj-mo");
    CHECK(channels.value()[3].subscribersText == "87 abonn\xC3\xA9s");
    CHECK(channels.value()[4].name == "\xD9\x82\xD9\x86\xD8\xA7\xD8\xA9 5");
}

TEST_CASE("channels: a reply without channels is an empty list; what is not a reply is refused; no id, no channel") {
    CHECK(parseChannelTiles("{}").value().empty());
    CHECK_FALSE(parseChannelTiles("not json").ok());
    // a video tile, and a channel tile whose id is not a channel's
    const auto odd = parseChannelTiles(
        R"({"a":[{"tileRenderer":{"contentType":"TILE_CONTENT_TYPE_VIDEO","contentId":"dQw4w9WgXcQ"}},)"
        R"({"tileRenderer":{"contentType":"TILE_CONTENT_TYPE_CHANNEL","contentId":"../etc"}}]})");
    REQUIRE(odd.ok());
    CHECK(odd.value().empty());
}

TEST_CASE("channels: those with the newest videos of the subscriptions feed come first, the others keep their order") {
    std::vector<Channel> channels(4);
    channels[0].name = "Alpha";
    channels[1].name = "Beta";
    channels[2].name = "Gamma";
    channels[3].name = "Delta";
    std::vector<Video> feed(4);
    feed[0].channelName = "Gamma";  // the newest video
    feed[1].channelName = "Someone else";
    feed[2].channelName = "Beta";
    feed[3].channelName = "Gamma";
    orderByNewestVideo(channels, feed);
    REQUIRE(channels.size() == 4);
    CHECK(channels[0].name == "Gamma");
    CHECK(channels[1].name == "Beta");
    CHECK(channels[2].name == "Alpha");
    CHECK(channels[3].name == "Delta");
}

TEST_CASE("channels: a video is its channel's by the channel's id when both carry one (a channel renamed since)") {
    std::vector<Channel> channels(2);
    channels[0].id = "UCaaaaaaaaaaaaaaaaaaaaa1";
    channels[0].name = "Alpha";
    channels[1].id = "UCaaaaaaaaaaaaaaaaaaaaa2";
    channels[1].name = "Beta (old name)";
    std::vector<Video> feed(2);
    feed[0].channelId = "UCaaaaaaaaaaaaaaaaaaaaa2";
    feed[0].channelName = "Beta";
    feed[1].channelId = "UCaaaaaaaaaaaaaaaaaaaaa9";  // another channel of the same name
    feed[1].channelName = "Alpha";
    orderByNewestVideo(channels, feed);
    REQUIRE(channels.size() == 2);
    CHECK(channels[0].name == "Beta (old name)");
    CHECK(channels[1].name == "Alpha");
}

TEST_CASE("channels: the round All, first in the row, opens every channel on one page in the row's order") {
    Shell shell;
    signIn(shell);
    openSubscriptions(shell);
    const std::size_t before = asked(shell);
    pressFirstRound(shell);
    REQUIRE(shell.application->depth() == 2);
    CHECK(shows(*shell.application, "Channels"));
    const std::vector<std::string> names{"Cha\xC3\xAEne 2", "Cha\xC3\xAEne 3", "Cha\xC3\xAEne 4", "Lofi Girl",
                                         "\xD9\x82\xD9\x86\xD8\xA7\xD8\xA9 5"};
    CHECK(pageNames(shell) == names);
    CHECK(shows(*shell.application, "15,8 M d'abonn\xC3\xA9s"));  // more than under the row's rounds
    CHECK(focusedChannel(shell) == "Cha\xC3\xAEne 2");
    CHECK(findPressable(*shell.application->top(), "Mark all as seen") == nullptr);  // nothing new
    CHECK(asked(shell) == before);
    shell.press(Action::Right);  // a channel of the page
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 3);
    REQUIRE(asked(shell) > before);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").back().body.find("UCaaaaaaaaaaaaaaaaaaaaa3") !=
          std::string::npos);
    const std::size_t opened = asked(shell);
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    CHECK(focusedChannel(shell) == "Cha\xC3\xAEne 3");  // the one it left
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 1);
    CHECK(focusedChannel(shell) == "All");
    CHECK(onTop(shell, "channels row")->isAncestorOf(shell.application->focus().focused()));
    CHECK(asked(shell) == opened);
    // Up from the videos comes back to the round it left, All as any other
    shell.press(Action::Down);
    REQUIRE(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
    shell.press(Action::Up);
    CHECK(focusedChannel(shell) == "All");
}

TEST_CASE("channels: signed out, the page has the channels followed on the console; one dropped leaves it") {
    Shell shell;
    for (int i = 1; i <= 8; ++i) {  // the last one followed first
        REQUIRE(shell.session.followLocally({followedId(i), "Followed " + std::to_string(i), ""}, true));
    }
    openSubscriptions(shell);
    const std::size_t before = asked(shell);
    pressFirstRound(shell);
    REQUIRE(shell.application->depth() == 2);
    std::vector<std::string> names;
    for (int i = 8; i >= 1; --i) {
        names.push_back("Followed " + std::to_string(i));
    }
    CHECK(pageNames(shell) == names);
    CHECK(shows(*shell.application, "F"));  // no picture of them on the console: the initial
    CHECK(asked(shell) == before);
    // the last one of the page, no longer followed once back from its page
    shell.press(Action::Right);
    shell.press(Action::Down);
    REQUIRE(focusedChannel(shell) == "Followed 1");
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 3);
    REQUIRE(shell.session.followLocally({followedId(1), "", ""}, false));
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    names.pop_back();
    CHECK(pageNames(shell) == names);
    CHECK(focusedChannel(shell) == "Followed 2");
}

TEST_CASE("channels: signed out, the page left without a channel goes back to the Subscriptions tab") {
    Shell shell;
    REQUIRE(shell.session.followLocally({followedId(1), "Followed 1", ""}, true));
    openSubscriptions(shell);
    pressFirstRound(shell);
    REQUIRE(focusedChannel(shell) == "Followed 1");
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 3);
    REQUIRE(shell.session.followLocally({followedId(1), "", ""}, false));
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(shell.application->depth() == 1);
    CHECK(shows(*shell.application, ui::tr("subscriptions.local_empty")));  // the tab, nothing followed any more
}

TEST_CASE("channels: signed in, a channel unsubscribed on its page stays until the next visit, as in the row") {
    Shell shell;
    signIn(shell);
    openSubscriptions(shell);
    pressFirstRound(shell);
    REQUIRE(pageNames(shell).size() == 5);
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 3);
    shell.session.dropKeptSubscriptions();  // what the channel's page does once YouTube took the change
    const std::size_t opened = asked(shell);
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    CHECK(pageNames(shell).size() == 5);
    CHECK(asked(shell) == opened);
}

TEST_CASE("channels: a sign-in refused since the tab was opened: All still opens the account's channels") {
    Shell shell;
    signIn(shell);
    openSubscriptions(shell);
    ui::View* row = onTop(shell, "channels row");
    REQUIRE(row != nullptr);
    REQUIRE(shell.application->focus().focus(row));
    shell.press(Action::Right);  // a channel's page asks for the subscription: the token is refused, then its renewal
    shell.youtube.failNext("/youtubei/v1/next", 401);
    shell.youtube.failNextRefresh("invalid_grant");
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE_FALSE(shell.session.account().signedIn());
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 1);
    shell.press(Action::Left);
    REQUIRE(focusedChannel(shell) == "All");
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.application->depth() == 2);
    CHECK(pageNames(shell).size() == 5);
}

TEST_CASE("channels: back from a channel far down the page, the same one has the focus at the same place") {
    Shell shell;
    for (int i = 10; i < 50; ++i) {  // more than one screen of them
        REQUIRE(shell.session.followLocally({followedId(i), "Followed " + std::to_string(i), ""}, true));
    }
    openSubscriptions(shell);
    pressFirstRound(shell);
    auto* grid = dynamic_cast<ui::Grid*>(onTop(shell, "channels grid"));
    REQUIRE(grid != nullptr);
    for (int i = 0; i < 4; ++i) {
        shell.press(Action::Down);
    }
    for (int i = 0; i < 5; ++i) {
        shell.press(Action::Right);
    }
    shell.frames(20);
    REQUIRE(focusedChannel(shell) == "Followed 20");  // the 30th
    const float scrolled = grid->scrollOffset();
    REQUIRE(scrolled > 0);
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->depth() == 3);
    shell.press(Action::Back);
    shell.frames(1);
    REQUIRE(shell.application->depth() == 2);
    CHECK(focusedChannel(shell) == "Followed 20");
    CHECK(grid->scrollOffset() == doctest::Approx(scrolled));  // at once, not scrolled back to it
    shell.frames(20);
    CHECK(grid->scrollOffset() == doctest::Approx(scrolled));
}
