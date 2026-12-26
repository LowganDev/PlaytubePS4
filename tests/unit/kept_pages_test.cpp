#include <doctest/doctest.h>

#include <string>

#include "app/shell/nav_bar.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/video_pages.hpp"
#include "support/shell_harness.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

void open(Shell& shell, app::Tab tab) {
    shell.application->replace(app::makeTab(shell.session, tab));
    shell.frames(10);
}

// what the tabs ask YouTube: the feeds and the searches
std::size_t asked(Shell& shell) {
    return shell.youtube.requestsTo("/youtubei/v1/browse").size() +
           shell.youtube.requestsTo("/youtubei/v1/search").size();
}

void later(Shell& shell, std::int64_t seconds) { shell.session.fixedClock = *shell.session.fixedClock + seconds; }

// how many times a feed was asked for
std::size_t browsesFor(Shell& shell, const std::string& browseId) {
    std::size_t count = 0;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/browse")) {
        count += request.body.find(browseId) != std::string::npos ? 1 : 0;
    }
    return count;
}

std::size_t subscriptionsAsked(Shell& shell) { return browsesFor(shell, "FEsubscriptions"); }
std::size_t channelsAsked(Shell& shell) { return browsesFor(shell, "FEchannels"); }

// the round channels the Subscriptions tab shows
std::size_t rounds(Shell& shell) {
    ui::View* row = anyNamed(*shell.application->top(), "channels row");
    return row != nullptr && row->visible ? row->children().size() - 1 : 0;  // without the round All
}

int newDots(ui::View& view) {
    if (!view.visible) {
        return 0;
    }
    int count = view.name == "new dot" ? 1 : 0;
    for (const auto& child : view.children()) {
        count += newDots(*child);
    }
    return count;
}

}  // namespace

TEST_CASE("kept: the home opened again within 10 minutes asks YouTube nothing") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);
    const std::size_t first = asked(shell);
    REQUIRE(first > 0);
    CHECK(shows(*shell.application, "For you"));
    later(shell, 599);
    open(shell, app::Tab::Home);
    CHECK(asked(shell) == first);
    CHECK(shows(*shell.application, "For you"));
}

TEST_CASE("kept: after 10 minutes the home asks again") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);
    const std::size_t first = asked(shell);
    later(shell, 600);
    open(shell, app::Tab::Home);
    CHECK(asked(shell) == 2 * first);
}

TEST_CASE("kept: back from a video after 10 minutes, the home loads again") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);
    const std::size_t first = asked(shell);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(5);
    later(shell, 601);
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(asked(shell) > first);
    CHECK(shows(*shell.application, "For you"));
}

TEST_CASE("kept: back from a video within 10 minutes, the home asks nothing") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);
    const std::size_t first = asked(shell);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(5);
    later(shell, 30);
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(asked(shell) == first);
}

TEST_CASE("kept: the Subscriptions tab opened again within 10 minutes shows its videos without asking, and no dot") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    const std::size_t first = asked(shell);
    REQUIRE(first > 0);
    later(shell, 120);
    open(shell, app::Tab::Subscriptions);
    CHECK(asked(shell) == first);
    CHECK(newDots(shell.application->root()) == 0);
    std::vector<app::VideoCard*> cards;
    findViews<app::VideoCard>(shell.application->root(), cards);
    CHECK_FALSE(cards.empty());
}

TEST_CASE("kept: a sign-out drops what was kept") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);
    REQUIRE(shows(*shell.application, "For you"));
    shell.session.account().forget();
    open(shell, app::Tab::Home);
    CHECK_FALSE(shows(*shell.application, "For you"));
    CHECK_FALSE(shell.session.keptPage("home/forYou").has_value());
    CHECK(shows(*shell.application, "Music"));  // the topics, signed out
}

TEST_CASE("kept: a page asked for an account that left meanwhile is not kept") {
    Shell shell;
    signIn(shell);
    const unsigned epoch = shell.session.keptEpoch();
    shell.session.account().forget();
    shell.session.keepPage("home/forYou", {}, epoch);
    CHECK_FALSE(shell.session.keptPage("home/forYou").has_value());
}

TEST_CASE("kept: the Subscriptions tab opened again within 10 minutes asks nothing for the row nor the videos") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    const std::size_t first = asked(shell);
    REQUIRE(channelsAsked(shell) == 1);
    REQUIRE(rounds(shell) == 5);
    later(shell, 300);
    open(shell, app::Tab::Subscriptions);
    CHECK(asked(shell) == first);
    CHECK(rounds(shell) == 5);
    CHECK(shell.session.keptChannels().has_value());
    later(shell, 301);
    CHECK_FALSE(shell.session.keptChannels().has_value());
    open(shell, app::Tab::Subscriptions);
    CHECK(subscriptionsAsked(shell) == 2);
    CHECK(channelsAsked(shell) == 2);
}

TEST_CASE("kept: dropKept with a prefix drops those keys only") {
    Shell shell;
    shell.session.keepPage("home/forYou", {});
    shell.session.keepPage("subscriptions", {});
    shell.session.dropKept("home/");
    CHECK_FALSE(shell.session.keptPage("home/forYou").has_value());
    CHECK(shell.session.keptPage("subscriptions").has_value());
    shell.session.dropKept();
    CHECK_FALSE(shell.session.keptPage("subscriptions").has_value());
}

TEST_CASE("kept: the home reloads when what it shows is older than 10 minutes, whenever the screen was rebuilt") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);  // t0
    later(shell, 500);
    open(shell, app::Tab::Library);
    later(shell, 50);
    open(shell, app::Tab::Home);  // t0 + 550: served from the kept pages, which are 550 s old
    const std::size_t first = asked(shell);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(5);
    later(shell, 300);  // t0 + 850
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(asked(shell) > first);
}

TEST_CASE("kept: back to a home whose pages are all still fresh asks nothing and keeps the focus") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);
    later(shell, 500);
    open(shell, app::Tab::Home);  // from kept pages
    const std::size_t first = asked(shell);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(5);
    later(shell, 50);
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(asked(shell) == first);
}

TEST_CASE("kept: the setup's language and Shorts choices drop the home's pages") {
    Shell shell;
    open(shell, app::Tab::Home);
    REQUIRE(shell.session.keptPage("home/topic/Music").has_value());
    shell.application->replace(app::makeSetup(shell.session));
    shell.frames(10);
    pressAnywhere(shell, "Language");
    pressAnywhere(shell, "Fran\xC3\xA7" "ais");
    shell.frames(5);
    CHECK_FALSE(shell.session.keptPage("home/topic/Music").has_value());
    pressAnywhere(shell, "Continue");
    shell.frames(5);
    open(shell, app::Tab::Home);
    REQUIRE(shell.session.keptPage("home/topic/Music").has_value());
    shell.application->replace(app::makeSetup(shell.session));
    shell.frames(10);
    pressAnywhere(shell, "Continue");
    shell.frames(5);
    pressAnywhere(shell, "Local account");
    shell.frames(5);
    REQUIRE(shell.session.keptPage("home/topic/Music").has_value());
    pressAnywhere(shell, "Show Shorts");
    CHECK_FALSE(shell.session.keptPage("home/topic/Music").has_value());
}

// ---- the final review's fixes

TEST_CASE("kept: subscribing on a channel's page makes the Subscriptions tab ask again within the 10 minutes") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    REQUIRE(shell.session.keptChannels().has_value());
    app::openChannel(shell.session, "UCuAXFkgsw1L7xaCfnd5JJOw");  // the channel of the fake's latest video
    shell.frames(10);
    pressAnywhere(shell, "Subscribe");
    shell.frames(5);
    REQUIRE(shell.youtube.requestsTo("/youtubei/v1/subscription/subscribe").size() == 1);
    REQUIRE(shows(*shell.application, "Subscribed"));
    const std::size_t feeds = subscriptionsAsked(shell);
    const std::size_t channels = channelsAsked(shell);
    later(shell, 60);
    open(shell, app::Tab::Subscriptions);
    CHECK(subscriptionsAsked(shell) == feeds + 1);  // its videos and its channels
    CHECK(channelsAsked(shell) == channels + 1);
}

TEST_CASE("kept: a subscription that fails keeps what was kept") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    app::openChannel(shell.session, "UCuAXFkgsw1L7xaCfnd5JJOw");  // the channel of the fake's latest video
    shell.frames(10);
    shell.youtube.failNext("/youtubei/v1/subscription/subscribe", 500);
    pressAnywhere(shell, "Subscribe");
    shell.frames(5);
    CHECK(shell.session.keptChannels().has_value());
}

TEST_CASE("kept: saving a video to a playlist makes the Library ask again within the 10 minutes") {
    Shell shell;
    signIn(shell);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    open(shell, app::Tab::Library);
    const std::size_t first = asked(shell);
    REQUIRE(first > 0);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    shell.press(Action::Up);
    pressAnywhere(shell, "Save");
    shell.frames(3);
    pressAnywhere(shell, "\xC3\x80 regarder plus tard");
    shell.frames(3);
    REQUIRE(shell.youtube.requestsTo("/youtubei/v1/browse/edit_playlist").size() == 1);
    const std::size_t before = asked(shell);
    later(shell, 60);
    open(shell, app::Tab::Library);
    CHECK(asked(shell) > before);
}

TEST_CASE("kept: an empty page is not kept, so the next visit asks again") {
    Shell shell;
    int calls = 0;
    youtube::VideoPage answer;
    const app::First first = app::kept(shell.session, "home/forYou", [&calls, &answer](const core::CancelToken&) {
        ++calls;
        return core::Result<youtube::VideoPage>(answer);
    });
    const core::CancelToken cancel;
    REQUIRE(first(cancel).ok());
    CHECK_FALSE(shell.session.isKept("home/forYou"));
    REQUIRE(first(cancel).ok());
    CHECK(calls == 2);  // asked again
    answer.items.emplace_back();
    answer.items.back().id = "dQw4w9WgXcQ";
    REQUIRE(first(cancel).ok());
    CHECK(shell.session.isKept("home/forYou"));
    REQUIRE(first(cancel).ok());
    CHECK(calls == 3);  // kept, nothing asked
}

TEST_CASE("kept: the home and the Subscriptions tab share one copy of the subscriptions' feed") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Home);
    REQUIRE(subscriptionsAsked(shell) == 1);
    CHECK(channelsAsked(shell) == 0);  // the home shows no channels
    later(shell, 60);
    open(shell, app::Tab::Subscriptions);
    CHECK(subscriptionsAsked(shell) == 1);
    CHECK(channelsAsked(shell) == 1);
    later(shell, 60);
    open(shell, app::Tab::Home);
    open(shell, app::Tab::Subscriptions);
    CHECK(subscriptionsAsked(shell) == 1);
    CHECK(channelsAsked(shell) == 1);
}

TEST_CASE("kept: the reload button of the home or the Subscriptions tab asks the feed again") {
    for (const app::Tab tab : {app::Tab::Home, app::Tab::Subscriptions}) {
        CAPTURE(static_cast<int>(tab));
        Shell shell;
        signIn(shell);
        open(shell, app::Tab::Home);
        later(shell, 60);
        open(shell, tab);
        const std::size_t before = subscriptionsAsked(shell);
        auto* button = findView<app::ReloadButton>(shell.application->root());
        REQUIRE(button != nullptr);
        REQUIRE(shell.application->focus().focus(button));
        shell.press(Action::Confirm);
        shell.frames(10);
        CHECK(subscriptionsAsked(shell) == before + 1);
        later(shell, 60);  // and the others show that new copy, asking nothing
        for (const app::Tab other : {app::Tab::Home, app::Tab::Subscriptions}) {
            open(shell, other);
        }
        CHECK(subscriptionsAsked(shell) == before + 1);
    }
}

TEST_CASE("kept: ↻ on Subscriptions asks both again") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    later(shell, 60);
    open(shell, app::Tab::Subscriptions);
    REQUIRE(subscriptionsAsked(shell) == 1);
    REQUIRE(channelsAsked(shell) == 1);
    auto* button = findView<app::ReloadButton>(shell.application->root());
    REQUIRE(button != nullptr);
    REQUIRE(shell.application->focus().focus(button));
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(subscriptionsAsked(shell) == 2);
    CHECK(channelsAsked(shell) == 2);
    CHECK(rounds(shell) == 5);
}

TEST_CASE("kept: the Shorts setting drops the subscriptions' feed with the home's rows") {
    Shell shell;
    signIn(shell);
    open(shell, app::Tab::Subscriptions);
    REQUIRE(shell.session.isKept(app::AppSession::kSubscriptionsKey));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    shell.frames(5);
    openSettingsPage(shell, "Home and videos");
    pressAnywhere(shell, "Show Shorts");
    CHECK_FALSE(shell.session.isKept(app::AppSession::kSubscriptionsKey));
}
