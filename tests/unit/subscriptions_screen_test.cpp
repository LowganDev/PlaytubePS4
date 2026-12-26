#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <utility>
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

ui::View* channelsRow(Shell& shell) { return anyNamed(*shell.application->top(), "channels row"); }

// the names of the row's channels, left to right (each round's last text is its name), after the round All
std::vector<std::string> rowNames(Shell& shell) {
    std::vector<std::pair<float, std::string>> rounds;
    if (ui::View* row = channelsRow(shell)) {
        for (const auto& round : row->children()) {
            std::vector<std::string> all;
            texts(*round, all);
            if (!all.empty()) {
                rounds.emplace_back(round->absoluteFrame().x, all.back());
            }
        }
    }
    std::sort(rounds.begin(), rounds.end());
    std::vector<std::string> names;
    for (const auto& round : rounds) {
        names.push_back(round.second);
    }
    if (!names.empty()) {
        CHECK(names.front() == "All");
        names.erase(names.begin());
    }
    return names;
}

std::size_t browsesFor(Shell& shell, const std::string& browseId) {
    std::size_t count = 0;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/browse")) {
        count += request.body.find(browseId) != std::string::npos ? 1 : 0;
    }
    return count;
}

// the visible ui::Button whose text is `text` (the bar's "Sign in" is a tab, not one of these)
int buttonsNamed(ui::View& view, const std::string& text) {
    if (!view.visible) {
        return 0;
    }
    int count = 0;
    if (dynamic_cast<ui::Button*>(&view) != nullptr) {
        std::vector<std::string> all;
        texts(view, all);
        count += !all.empty() && all.front() == text ? 1 : 0;
    }
    for (const auto& child : view.children()) {
        count += buttonsNamed(*child, text);
    }
    return count;
}

}  // namespace

TEST_CASE("subscriptions: the channels' row above the videos, newest first, signed in") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    ui::View* row = channelsRow(shell);
    REQUIRE(row != nullptr);
    CHECK(row->visible);
    // the feed, then the account's channels, each once and with the token
    CHECK(browsesFor(shell, "FEsubscriptions") == 1);
    CHECK(browsesFor(shell, "FEchannels") == 1);
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/browse")) {
        CHECK(request.authorization == "Bearer demo-access-token");
    }
    // the feed's newest videos are Chaîne 2's, 3's and 4's: before Lofi Girl, first in YouTube's list
    CHECK(rowNames(shell) == std::vector<std::string>{"Cha\xC3\xAEne 2", "Cha\xC3\xAEne 3", "Cha\xC3\xAEne 4",
                                                      "Lofi Girl", "\xD9\x82\xD9\x86\xD8\xA7\xD8\xA9 5"});
    CHECK_FALSE(shows(*shell.application, "15,8 M d'abonn\xC3\xA9s"));  // a name under each picture, no more
    // above the videos
    auto* card = findView<app::VideoCard>(*shell.application->top());
    REQUIRE(card != nullptr);
    CHECK(row->absoluteFrame().y < card->absoluteFrame().y);
    // ✕ on a round opens the channel's page
    REQUIRE(shell.application->focus().focus(row));
    shell.press(Action::Right);  // past the round All
    const std::size_t before = shell.youtube.requestsTo("/youtubei/v1/browse").size();
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.application->depth() == 2);
    REQUIRE(shell.youtube.requestsTo("/youtubei/v1/browse").size() > before);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").back().body.find("UCaaaaaaaaaaaaaaaaaaaaa2") !=
          std::string::npos);
}

TEST_CASE("subscriptions: signed out, the followed channels' row replaces the channels button; sign in stays") {
    Shell shell;
    // followed under its old name: the row finds its videos by its id
    REQUIRE(shell.session.followLocally({"UCSJ4gkVC6NrvII8umztf0Ow", "Lofi Girl (old name)", ""}, true));
    REQUIRE(shell.session.followLocally({"UCgone0000000000000000aa", "Gone", ""}, true));  // followed last: first
    open(shell, app::Tab::Subscriptions);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").empty());  // the console's own list: no one is asked
    CHECK_FALSE(showsSomewhere(*shell.application, "Channels followed"));
    CHECK(buttonsNamed(*shell.application->top(), "Sign in") == 1);
    // the channel with the newest video first (Gone has no feed)
    CHECK(rowNames(shell) == std::vector<std::string>{"Lofi Girl (old name)", "Gone"});
    CHECK(shows(*shell.application, "G"));  // no picture of it on the console: its initial in the circle
    CHECK(showsSomewhere(*shell.application, "christmas lofi"));  // the videos under the row
    // ✕ on a round opens the channel's page
    ui::View* row = channelsRow(shell);
    REQUIRE(row != nullptr);
    REQUIRE(shell.application->focus().focus(row));
    shell.press(Action::Right);  // past the round All
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.application->depth() == 2);
    CHECK_FALSE(shell.youtube.requestsTo("/youtubei/v1/browse").empty());
}

TEST_CASE("subscriptions: signed out, a feed that fails still shows the followed channels' row") {
    Shell shell;
    REQUIRE(shell.session.followLocally({"UCgone0000000000000000aa", "Gone", ""}, true));
    open(shell, app::Tab::Subscriptions);
    CHECK(findPressable(shell.application->root(), ui::tr("ui.retry")) != nullptr);
    CHECK(rowNames(shell) == std::vector<std::string>{"Gone"});
}

TEST_CASE("subscriptions: the focus starts on the videos; Up reaches the channels; Down returns") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    ui::View* row = channelsRow(shell);
    REQUIRE(row != nullptr);
    auto focused = [&shell] { return shell.application->focus().focused(); };
    REQUIRE(dynamic_cast<app::VideoCard*>(focused()) != nullptr);
    shell.press(Action::Right);
    ui::View* second = focused();
    REQUIRE(dynamic_cast<app::VideoCard*>(second) != nullptr);
    shell.press(Action::Up);
    REQUIRE(row->isAncestorOf(focused()));
    std::vector<std::string> all;
    texts(*focused(), all);
    CHECK(all.back() == "All");  // the row's first round
    shell.press(Action::Right);
    ui::View* round = focused();
    CHECK(row->isAncestorOf(round));
    shell.press(Action::Down);
    CHECK(focused() == second);  // back on the video it left
    shell.press(Action::Up);
    CHECK(focused() == round);  // and on the channel it left
    shell.press(Action::Up);
    auto* bar = findView<app::NavBar>(*shell.application->top());
    REQUIRE(bar != nullptr);
    CHECK(focused() == bar->currentTab());
}

TEST_CASE("subscriptions: the channels that do not come leave the videos without a row, asked again next time") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);  // the subscriptions' feed kept: the tab's first request is for the channels
    shell.youtube.failNext("/youtubei/v1/browse", 500);
    open(shell, app::Tab::Subscriptions);
    CHECK(browsesFor(shell, "FEchannels") == 1);
    REQUIRE(findView<app::VideoCard>(*shell.application->top()) != nullptr);
    CHECK(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
    ui::View* row = channelsRow(shell);
    CHECK((row == nullptr || !row->visible));
    open(shell, app::Tab::Subscriptions);
    CHECK(browsesFor(shell, "FEchannels") == 2);
    CHECK(rowNames(shell).size() == 5);
}

TEST_CASE("subscriptions: the kept channels follow the feed in hand, not the feed they were kept with") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    REQUIRE(rowNames(shell).size() == 5);
    CHECK(rowNames(shell).front() == "Cha\xC3\xAEne 2");
    CHECK(browsesFor(shell, "FEchannels") == 1);
    // a newer feed comes while the channels are still kept: another channel has the newest video
    auto page = shell.session.keptPage(app::AppSession::kSubscriptionsKey);
    REQUIRE(page.has_value());
    REQUIRE(page->items.size() > 1);
    std::reverse(page->items.begin(), page->items.end());
    const std::vector<std::string> names = rowNames(shell);
    std::string newest;  // the first video of a channel of the row
    for (const auto& video : page->items) {
        if (std::find(names.begin(), names.end(), video.channelName) != names.end()) {
            newest = video.channelName;
            break;
        }
    }
    REQUIRE_FALSE(newest.empty());
    REQUIRE(newest != "Cha\xC3\xAEne 2");
    shell.session.keepPage(app::AppSession::kSubscriptionsKey, *page);
    open(shell, app::Tab::Subscriptions);
    CHECK(browsesFor(shell, "FEchannels") == 1);  // the kept list was used
    REQUIRE(rowNames(shell).size() == 5);
    CHECK(rowNames(shell).front() == newest);
}
