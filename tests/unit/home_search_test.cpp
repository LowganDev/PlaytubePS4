#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "app/shell/cards.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/screensaver.hpp"
#include "app/shell/video_pages.hpp"
#include "support/shell_harness.hpp"
#include "ui/hints.hpp"
#include "ui/image_view.hpp"
#include "ui/widgets.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

void open(Shell& shell, app::Tab tab) {
    shell.application->replace(app::makeTab(shell.session, tab));
    shell.frames(10);
}

// searches for a term (not next pages)
int searches(Shell& shell) {
    int count = 0;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/search")) {
        count += request.body.find("\"query\"") != std::string::npos ? 1 : 0;
    }
    return count;
}

int cards(Shell& shell) {
    int count = 0;
    std::vector<ui::View*> stack{&shell.application->root()};
    while (!stack.empty()) {
        ui::View* view = stack.back();
        stack.pop_back();
        if (!view->visible) {
            continue;
        }
        if (dynamic_cast<app::VideoCard*>(view) != nullptr) {
            ++count;
        }
        for (const auto& child : view->children()) {
            stack.push_back(child.get());
        }
    }
    return count;
}

}  // namespace

TEST_CASE("home signed out: a row per topic, no signed-in feed") {
    Shell shell;
    open(shell, app::Tab::Home);
    for (const char* topic : {"Music", "Video games", "News", "Sports", "Science"}) {
        CHECK_MESSAGE(shows(*shell.application, topic), topic);
    }
    CHECK(shows(*shell.application, "Shorts"));  // the first topic's Shorts, after its row
    CHECK_FALSE(shows(*shell.application, "For you"));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/search").size() == 6);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").empty());
    CHECK(cards(shell) > 0);
    CHECK(shows(*shell.application, "Lofi Girl"));
}

TEST_CASE("home signed in: recommendations and subscriptions first, then the user's topics") {
    Shell shell;
    signIn(shell);
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = app::defaultHomeRows({"Cuisine"});
    open(shell, app::Tab::Home);
    CHECK(shows(*shell.application, "For you"));
    CHECK(shows(*shell.application, "Subscriptions"));
    CHECK(shows(*shell.application, "Cuisine"));
    CHECK_FALSE(shows(*shell.application, "Music"));
    const auto browses = shell.youtube.requestsTo("/youtubei/v1/browse");
    REQUIRE(browses.size() == 2);
    CHECK(browses[0].authorization == "Bearer demo-access-token");
    CHECK(shows(*shell.application, "Vid\xC3\xA9o 1"));
}

namespace {

// the wanted row titles on the screen below the tab bar, in order
std::vector<std::string> titlesOf(Shell& shell, const std::vector<std::string>& wanted) {
    std::vector<std::string> all;
    texts(shell.application->root(), all);
    auto* bar = findView<app::NavBar>(shell.application->root());
    REQUIRE(bar != nullptr);
    std::vector<std::string> tabs;
    texts(*bar, tabs);
    all.erase(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(tabs.size()));  // the bar comes first
    std::vector<std::string> found;
    for (const std::string& text : all) {
        if (std::find(wanted.begin(), wanted.end(), text) != wanted.end()) {
            found.push_back(text);
        }
    }
    return found;
}

int browsesOf(Shell& shell, const std::string& browseId) {
    int count = 0;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/browse")) {
        count += request.body.find("\"browseId\":\"" + browseId + "\"") != std::string::npos ? 1 : 0;
    }
    return count;
}

}  // namespace

TEST_CASE("home: History off by default: no history row, FEhistory not asked") {
    Shell shell;
    signIn(shell);
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = app::defaultHomeRows({"Cuisine"});
    open(shell, app::Tab::Home);
    CHECK_FALSE(shows(*shell.application, "History"));
    CHECK(browsesOf(shell, "FEhistory") == 0);
}

TEST_CASE("home: History on shows YouTube's history between For you and Subscriptions") {
    Shell shell;
    signIn(shell);
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = app::defaultHomeRows({"Cuisine"});
    shell.session.settings().homeRows[1].on = true;
    open(shell, app::Tab::Home);
    CHECK(titlesOf(shell, {"For you", "History", "Subscriptions", "Cuisine"}) ==
          std::vector<std::string>{"For you", "History", "Subscriptions", "Cuisine"});
    CHECK(browsesOf(shell, "FEhistory") == 1);
}

TEST_CASE("home: signed out, History on shows the console's history first; with nothing watched, no row") {
    Shell shell;
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = app::defaultHomeRows({"Cuisine"});
    shell.session.settings().homeRows[1].on = true;
    open(shell, app::Tab::Home);
    CHECK_FALSE(shows(*shell.application, "History"));  // nothing watched yet
    youtube::Video video;
    video.id = "jfKfPfyJRdk";
    video.title = "lofi hip hop radio";
    video.channelName = "Lofi Girl";
    shell.session.rememberWatched(video);
    open(shell, app::Tab::Home);
    CHECK(titlesOf(shell, {"History", "Cuisine"}) == std::vector<std::string>{"History", "Cuisine"});
    CHECK(showsSomewhere(*shell.application, "lofi hip hop radio"));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/browse").empty());
}

TEST_CASE("home: the rows follow the list's order") {
    Shell shell;
    signIn(shell);
    shell.session.settings().customTopics = true;
    auto rows = app::defaultHomeRows({"Cuisine"});
    std::rotate(rows.begin(), rows.begin() + 3, rows.end());  // the topic before For you
    shell.session.settings().homeRows = rows;
    open(shell, app::Tab::Home);
    CHECK(titlesOf(shell, {"For you", "Subscriptions", "Cuisine"}) ==
          std::vector<std::string>{"Cuisine", "For you", "Subscriptions"});
}

TEST_CASE("home: Subscriptions off asks no FEsubscriptions") {
    Shell shell;
    signIn(shell);
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = app::defaultHomeRows({"Cuisine"});
    shell.session.settings().homeRows[2].on = false;
    open(shell, app::Tab::Home);
    CHECK(titlesOf(shell, {"For you", "Subscriptions", "Cuisine"}) ==
          std::vector<std::string>{"For you", "Cuisine"});
    CHECK(browsesOf(shell, "FEsubscriptions") == 0);
    CHECK(browsesOf(shell, "FEwhat_to_watch") == 1);
}

TEST_CASE("home: a list that lacks a built-in row gets it back at its default place") {
    Shell shell;
    signIn(shell);
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = {};
    const auto rows = app::homeRows(shell.session);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].kind == app::HomeRowKind::ForYou);
    CHECK(rows[1].kind == app::HomeRowKind::History);
    CHECK_FALSE(rows[1].on);
    CHECK(rows[2].kind == app::HomeRowKind::Subscriptions);
}

TEST_CASE("home: when nothing came, the reason and Retry") {
    Shell shell;
    shell.session.settings().customTopics = true;
    shell.session.settings().homeRows = app::defaultHomeRows({"Cuisine"});
    shell.youtube.failNext("/youtubei/v1/search", 500, 2);  // the topic's row and its Shorts
    open(shell, app::Tab::Home);
    CHECK(shows(*shell.application, "YouTube did not answer. Try again in a moment."));
    CHECK(cards(shell) == 0);
    pressAnywhere(shell, ui::tr("ui.retry"));
    shell.frames(5);
    CHECK_FALSE(shows(*shell.application, "YouTube did not answer. Try again in a moment."));
    CHECK(cards(shell) > 0);
}

TEST_CASE("search: results, suggestions, the term kept in recent searches") {
    Shell shell;
    open(shell, app::Tab::Search);
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(field != nullptr);
    REQUIRE(shell.application->focus().focus(field));
    typeText(shell, "Lofi");  // as the console keyboard writes it
    CHECK(searches(shell) == 1);
    CHECK(cards(shell) == 5);  // 2, then the next page asked for at once (the focus is near the end)
    auto* grid = findView<ui::Grid>(shell.application->root());
    REQUIRE(grid != nullptr);
    CHECK(grid->scrollOffset() == doctest::Approx(0));  // the first row in view
    CHECK(shows(*shell.application, "lofi coffee shop"));  // a suggestion
    CHECK(findPressable(shell.application->root(), "lofi") == nullptr);  // not the term itself
    CHECK_FALSE(shows(*shell.application, "Recent searches"));
    REQUIRE_FALSE(shell.session.settings().recentSearches.empty());
    CHECK(shell.session.settings().recentSearches.front() == "Lofi");
    pressAnywhere(shell, "lofi coffee shop");
    CHECK(searches(shell) == 2);
    CHECK(shell.session.settings().recentSearches.front() == "lofi coffee shop");
}

TEST_CASE("search: a pasted link plays instead of searching; recent searches show while empty") {
    Shell shell;
    shell.session.settings().recentSearches = {"chill"};
    open(shell, app::Tab::Search);
    CHECK(shows(*shell.application, "Recent searches"));
    CHECK(shows(*shell.application, "chill"));
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(shell.application->focus().focus(field));
    typeText(shell, "https://youtu.be/dQw4w9WgXcQ");
    CHECK(searches(shell) == 0);
    CHECK(shell.session.settings().recentSearches == std::vector<std::string>{"chill"});
}

TEST_CASE("search: no result and a failed search say so") {
    Shell shell;
    open(shell, app::Tab::Search);
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(shell.application->focus().focus(field));
    shell.youtube.failNext("/youtubei/v1/search", 503);
    typeText(shell, "lofi");
    CHECK(shows(*shell.application, "YouTube did not answer. Try again in a moment."));
    pressAnywhere(shell, ui::tr("ui.retry"));
    CHECK(cards(shell) >= 2);
}

TEST_CASE("Up from the content lands on the current tab, not on the last tab visited in the bar") {
    Shell shell;
    open(shell, app::Tab::Home);
    auto* bar = findView<app::NavBar>(shell.application->root());
    REQUIRE(bar != nullptr);
    REQUIRE(shell.application->focus().focus(bar->currentTab()));
    shell.press(Action::Right);  // onto "Search", not opened
    shell.press(Action::Right);  // "Subscriptions"
    auto* card = findView<app::VideoCard>(shell.application->root());
    REQUIRE(card != nullptr);
    REQUIRE(shell.application->focus().focus(card));
    shell.press(Action::Up);
    CHECK(shell.application->focus().focused() == bar->currentTab());
}

TEST_CASE("search: filters ask YouTube with their params; the button counts them; Shorts and channels show") {
    Shell shell;
    open(shell, app::Tab::Search);
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(field != nullptr);
    REQUIRE(shell.application->focus().focus(field));
    typeText(shell, "lofi");
    pressAnywhere(shell, "Filters");
    REQUIRE(shell.application->hasModal());
    pressAnywhere(shell, "Type: All");
    shell.frames(3);
    pressAnywhere(shell, "Shorts");
    shell.frames(5);
    bool shortsAsked = false;
    for (const auto& r : shell.youtube.requestsTo("/youtubei/v1/search")) {
        shortsAsked = shortsAsked || r.body.find("\"params\":\"EgIQCQ==\"") != std::string::npos;
    }
    CHECK(shortsAsked);
    CHECK(findPressable(shell.application->root(), "Filters \xC2\xB7 1") != nullptr);
}

TEST_CASE("Shorts off in the settings: no Shorts row on the home nor tab on a channel; search keeps them") {
    Shell shell;
    shell.session.settings().shorts = false;
    open(shell, app::Tab::Home);
    CHECK(shows(*shell.application, "Music"));
    CHECK_FALSE(shows(*shell.application, "Shorts"));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/search").size() == 5);  // the topics only
    app::openChannel(shell.session, "UCSJ4gkVC6NrvII8umztf0Ow");
    shell.frames(5);
    CHECK(shows(*shell.application, "Lofi Girl"));
    CHECK(findPressable(shell.application->root(), "Shorts") == nullptr);
    shell.press(Action::Back);
    shell.frames(3);
    open(shell, app::Tab::Search);
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(field != nullptr);
    REQUIRE(shell.application->focus().focus(field));
    typeText(shell, "lofi");
    pressAnywhere(shell, "Filters");
    pressAnywhere(shell, "Type: All");
    shell.frames(3);
    pressAnywhere(shell, "Shorts");
    shell.frames(5);
    CHECK(showsSomewhere(*shell.application, "Lofi Girl Sad Cat Dance"));  // a Short, in search
}

TEST_CASE("dropShorts leaves the other videos in order") {
    youtube::VideoPage page;
    for (int i = 0; i < 5; ++i) {
        youtube::Video video;
        video.id = std::to_string(i);
        video.isShort = i % 2 == 1;
        page.items.push_back(video);
    }
    app::dropShorts(page);
    REQUIRE(page.items.size() == 3);
    CHECK(page.items[0].id == "0");
    CHECK(page.items[1].id == "2");
    CHECK(page.items[2].id == "4");
}

TEST_CASE("DeArrow on: cards show its titles and thumbnails; off (the default): nothing is asked") {
    Shell shell;
    app::AppSession* session = &shell.session;
    app::setBrandingSource([session](const std::string& id,
                                     std::function<void(const std::string&, const std::string&)> ready) {
        session->branding(id, [ready](const app::AppSession::Branding& b) { ready(b.title, b.thumbnail); });
    });
    CHECK_FALSE(shell.session.settings().dearrow);
    open(shell, app::Tab::Home);
    CHECK(shell.youtube.requestsTo("/api/branding").empty());
    CHECK_FALSE(showsSomewhere(*shell.application, "Granting Wishes for 100 People with Cancer"));

    shell.session.settings().dearrow = true;
    open(shell, app::Tab::Search);
    open(shell, app::Tab::Home);
    shell.frames(10);
    CHECK_FALSE(shell.youtube.requestsTo("/api/branding").empty());
    CHECK(showsSomewhere(*shell.application, "Granting Wishes for 100 People with Cancer"));
    std::vector<ui::ImageView*> pictures;
    findViews<ui::ImageView>(shell.application->root(), pictures);
    bool dearrowPicture = false;
    for (const ui::ImageView* picture : pictures) {
        dearrowPicture = dearrowPicture || picture->url().find("/api/v1/getThumbnail?videoID=") != std::string::npos;
    }
    CHECK(dearrowPicture);  // its picture (WebP), YouTube's kept as the fallback
    app::setBrandingSource({});
}

namespace {

// the label the hints bar shows for the touchpad, empty when it shows none
std::string touchpadHint(Shell& shell) {
    ui::FocusManager& focus = shell.application->focus();
    for (const ui::HintItem& item : ui::hintItems(focus.actionChain(), false, false)) {
        if (item.glyphs.front() == Action::Touchpad) {
            return item.label;
        }
    }
    return {};
}

// the text editor (the keyboard, where there is no system one) over the search field
bool keyboardOpen(Shell& shell) {
    return shell.application->hasModal() && shell.application->root().children().back()->name == "editor";
}

void type(Shell& shell, const std::string& text) {
    Event event;
    event.type = Event::Type::Text;
    event.text = text;
    shell.application->handle(event);
}

// the touchpad, then nothing: no keyboard, no hint, the same screen
void checkTouchpadDoesNothing(Shell& shell) {
    ui::Screen* before = shell.application->top();
    const std::size_t depth = shell.application->depth();
    REQUIRE_FALSE(shell.application->hasModal());
    CHECK(touchpadHint(shell).empty());
    shell.press(Action::Touchpad);
    shell.frames(5);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shell.application->top() == before);
    CHECK(shell.application->depth() == depth);
}

}  // namespace

TEST_CASE("touchpad: from the home, the search opens with its keyboard") {
    Shell shell;
    open(shell, app::Tab::Home);
    CHECK(touchpadHint(shell) == "Search");
    shell.press(Action::Touchpad);
    shell.frames(5);
    REQUIRE(keyboardOpen(shell));
    CHECK(shell.application->depth() == 1);
    const int before = searches(shell);  // the home's rows are searches too
    type(shell, "lofi");
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(searches(shell) == before + 1);
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(field != nullptr);
    CHECK(field->value() == "lofi");
}

TEST_CASE("touchpad: from a pushed page, the search replaces it") {
    Shell shell;
    open(shell, app::Tab::Home);
    app::openChannel(shell.session, "UCSJ4gkVC6NrvII8umztf0Ow");
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    CHECK(touchpadHint(shell) == "Search");
    shell.press(Action::Touchpad);
    shell.frames(5);
    CHECK(keyboardOpen(shell));
    CHECK(shell.application->depth() == 1);
    CHECK(findView<ui::TextField>(shell.application->root()) != nullptr);
}

TEST_CASE("touchpad: on the search, from far down the results; cancelled, the results stay") {
    Shell shell;
    open(shell, app::Tab::Search);
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(field != nullptr);
    REQUIRE(shell.application->focus().focus(field));
    typeText(shell, "lofi");
    shell.frames(10);
    for (int i = 0; i < 6; ++i) {
        shell.press(Action::Down);
    }
    REQUIRE(shell.application->focus().focused() != field);
    const int asked = searches(shell);
    shell.press(Action::Touchpad);
    shell.frames(5);
    REQUIRE(keyboardOpen(shell));
    CHECK(shows(*shell.application, "lofi|"));  // the current text
    CHECK(findView<ui::TextField>(shell.application->root()) == field);  // the same page
    shell.press(Action::Back);
    shell.frames(5);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shell.application->focus().focused() == field);
    CHECK(field->value() == "lofi");
    CHECK(cards(shell) > 0);
    CHECK(searches(shell) == asked);
}

TEST_CASE("touchpad: nothing while a dialog is open, nor on a held press's repeats") {
    Shell shell;
    open(shell, app::Tab::Search);
    pressAnywhere(shell, "Filters");
    REQUIRE(shell.application->hasModal());
    ui::Screen* before = shell.application->top();
    shell.press(Action::Touchpad);
    CHECK_FALSE(keyboardOpen(shell));
    CHECK(shell.application->top() == before);
    CHECK(touchpadHint(shell).empty());
    shell.press(Action::Back);
    REQUIRE_FALSE(shell.application->hasModal());

    shell.hold(Action::Touchpad);
    REQUIRE(keyboardOpen(shell));
    shell.press(Action::Back);
    shell.repeat(Action::Touchpad);
    CHECK_FALSE(shell.application->hasModal());
    shell.release(Action::Touchpad);
    shell.press(Action::Touchpad);
    CHECK(keyboardOpen(shell));
}

TEST_CASE("touchpad: the screensaver only wakes") {
    Shell shell;
    open(shell, app::Tab::Home);
    ui::Screen* before = shell.application->top();
    shell.application->showModal(app::makeScreensaver(shell.session));
    shell.press(Action::Touchpad);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shell.application->top() == before);
}

TEST_CASE("touchpad: nothing in the player") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140, 18}));
    open(shell, app::Tab::Home);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    checkTouchpadDoesNothing(shell);
}

TEST_CASE("touchpad: nothing in the first-launch setup, its topics included, nor at the sign-in") {
    Shell shell;
    shell.application->replace(app::makeSetup(shell.session));
    shell.frames(10);
    checkTouchpadDoesNothing(shell);
    pressAnywhere(shell, "Continue");
    pressAnywhere(shell, "Local account");
    shell.frames(5);
    pressAnywhere(shell, "Home topics");
    shell.frames(5);
    REQUIRE(shell.application->depth() == 2);
    checkTouchpadDoesNothing(shell);

    open(shell, app::Tab::Home);
    app::openSignIn(shell.session, {});
    shell.frames(5);
    REQUIRE(shell.application->depth() == 2);
    checkTouchpadDoesNothing(shell);
}

namespace {

youtube::Video emptyPlaylist(Shell& shell) {
    shell.youtube.setPlaylist("{}");
    youtube::Video playlist;
    playlist.playlist = true;
    playlist.id = "PLaklDK5Yxuss";
    playlist.title = "Lofi House 2026";
    return playlist;
}

// the home, the focus on one of its cards
ui::View* focusACard(Shell& shell) {
    open(shell, app::Tab::Home);
    for (int i = 0; i < 4; ++i) {
        shell.press(Action::Down);
        if (dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr) {
            break;
        }
    }
    ui::View* card = shell.application->focus().focused();
    REQUIRE(dynamic_cast<app::VideoCard*>(card) != nullptr);
    return card;
}

// nothing of the page below answers: not its cards, its tab keys nor the arrows
void checkNothingBelowActs(Shell& shell) {
    ui::Screen* page = shell.application->top();
    const std::size_t depth = shell.application->depth();
    const ui::View* before = shell.application->focus().focused();
    for (const Action action : {Action::Confirm, Action::L1, Action::R1, Action::Context, Action::Options,
                                Action::Up, Action::Down, Action::Left, Action::Right}) {
        shell.send(Event::Type::ActionDown, action);
        shell.send(Event::Type::ActionUp, action);
        CHECK(shell.application->top() == page);
        CHECK(shell.application->depth() == depth);
        CHECK_FALSE(shell.application->hasModal());
        CHECK(shell.application->focus().focused() == before);  // the arrows move nothing down there
    }
}

}  // namespace

TEST_CASE("touchpad: a page with nothing to focus has it, and nothing of the page below acts") {
    Shell shell;
    ui::View* card = focusACard(shell);
    app::openPlaylist(shell.session, emptyPlaylist(shell));
    shell.frames(10);
    REQUIRE(shell.application->depth() == 2);
    CHECK(touchpadHint(shell) == "Search");
    checkNothingBelowActs(shell);
    shell.press(Action::Back);
    REQUIRE(shell.application->depth() == 1);
    CHECK(shell.application->focus().focused() == card);

    app::openPlaylist(shell.session, emptyPlaylist(shell));
    shell.frames(10);
    shell.press(Action::Touchpad);
    shell.frames(5);
    CHECK(keyboardOpen(shell));
    CHECK(shell.application->depth() == 1);
}

TEST_CASE("touchpad: a dialog over a page with nothing to focus, then closed") {
    Shell shell;
    focusACard(shell);
    app::openPlaylist(shell.session, emptyPlaylist(shell));
    shell.frames(10);
    shell.application->showModal(ui::makeDialog("A dialog", "", {{"OK", [] {}}}));
    shell.press(Action::Touchpad);
    CHECK_FALSE(keyboardOpen(shell));
    shell.press(Action::Back);
    REQUIRE_FALSE(shell.application->hasModal());
    CHECK(touchpadHint(shell) == "Search");
    checkNothingBelowActs(shell);
    shell.press(Action::Touchpad);
    shell.frames(5);
    CHECK(keyboardOpen(shell));
}

TEST_CASE("touchpad: a page still loading has it, and its content takes the focus when it arrives") {
    Shell shell;
    focusACard(shell);
    shell.session.synchronous = false;  // the answer waits for a frame
    app::openChannel(shell.session, "UCSJ4gkVC6NrvII8umztf0Ow");
    ui::Screen* page = shell.application->top();
    CHECK(touchpadHint(shell) == "Search");
    checkNothingBelowActs(shell);
    const auto inPage = [&] {
        ui::View* focused = shell.application->focus().focused();
        return focused != nullptr && focused != page && page->containsPointer(focused);
    };
    for (int i = 0; i < 300 && !inPage(); ++i) {
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(inPage());
    shell.session.synchronous = true;
}
