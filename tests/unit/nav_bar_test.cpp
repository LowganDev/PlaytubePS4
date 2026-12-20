#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "app/shell/chrome.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screens.hpp"
#include "support/shell_harness.hpp"
#include "ui/i18n.hpp"

using namespace playtube;
using namespace playtube::test;

TEST_CASE("the navigation bar keeps everything on the screen in every language, signed out or in") {
    const char* languages[] = {"en", "fr", "de", "es", "pt", "cs", "ru", "uk", "tr", "vi", "ja", "ko",
                               "zh-Hans", "zh-Hant", "ar"};
    for (const bool signedIn : {false, true}) {
        Shell shell;
        shell.metrics.widthFactor = 0.62f;  // as wide as the real bold letters, and a little more
        if (signedIn) {
            signIn(shell);
        }
        for (const char* language : languages) {
            CAPTURE(language);
            CAPTURE(signedIn);
            ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", language);
            for (const app::Tab tab : {app::Tab::Downloads, app::Tab::Home}) {  // without the ↻, then with it
                CAPTURE(static_cast<int>(tab));
                shell.application->replace(app::makeTab(shell.session, tab));
                shell.frames(5);
                auto* bar = findView<app::NavBar>(shell.application->root());
                REQUIRE(bar != nullptr);
                const ui::Rect whole = bar->absoluteFrame();
                REQUIRE_FALSE(bar->children().empty());
                const ui::Rect last = bar->children().back()->absoluteFrame();
                CHECK(last.x + last.width <= whole.x + whole.width + 0.5f);
            }
        }
        ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
    }
}

#include <nanovg.h>

#include "render/nvg_sw.hpp"
#include "render/raster.hpp"
#include "ui/nvg_backend.hpp"
#include "ui/theme.hpp"

TEST_CASE("the navigation bar takes the same room whatever the day and the minute the clock shows (real fonts)") {
    Shell shell;
    render::Surface surface{64, 64};
    NVGcontext* vg = render::createSoftwareCanvas(surface);
    REQUIRE(vg != nullptr);
    ui::NanoVgText text(vg);
    for (const char* language : {"fr", "en", "de", "es", "pt", "cs", "ru", "uk", "tr", "vi", "ja", "ko", "zh-Hans",
                                 "zh-Hant", "ar"}) {
        CAPTURE(language);
        REQUIRE(text.useFont(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/fonts", language, ui::theme().font));
        ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", language);
        float firstTab = -1;
        // 21:45, then times with other digits (the bar was laid out closer for some minutes than for others)
        std::vector<std::int64_t> times;  // every day of a week and a 28th, at minutes with other digits
        for (const std::int64_t day : {0, 1, 2, 3, 4, 5, 6, 11}) {
            for (const std::int64_t minute : {0, -71, -62, -57, 34, 202, 1}) {
                times.push_back(day * 1440 + minute);
            }
        }
        for (const std::int64_t minutes : times) {
            CAPTURE(minutes);
            shell.session.fixedClock = 1792266300 + minutes * 60;
            for (const app::Tab tab : {app::Tab::Downloads, app::Tab::Home}) {  // without the ↻, then with it
                CAPTURE(static_cast<int>(tab));
                app::NavBar bar(shell.session, tab);
                const ui::Insets page = app::pagePadding();
                bar.place({page.left, page.top, 1920 - page.left - page.right, 60}, text);
                const float x = bar.children()[2]->frame.x;  // the first tab, after the logo and the space
                if (firstTab < 0) {
                    firstTab = x;
                }
                CHECK(x == doctest::Approx(firstTab));
            }
        }
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
    render::destroySoftwareCanvas(vg);
}

// The ↻ shows on three tabs only, but its room counts on all six: the bar takes the same steps everywhere, so the
// tabs do not shift and the clock keeps or loses its date on every tab alike when L1 / R1 go from one to the next.
TEST_CASE("the navigation bar takes the same room steps on every tab, in every language, signed out or in") {
    render::Surface surface{64, 64};
    NVGcontext* vg = render::createSoftwareCanvas(surface);
    REQUIRE(vg != nullptr);
    ui::NanoVgText text(vg);
    const app::Tab tabs[] = {app::Tab::Home,    app::Tab::Search,    app::Tab::Subscriptions,
                             app::Tab::Library, app::Tab::Downloads, app::Tab::Settings};
    for (const bool signedIn : {false, true}) {
        Shell shell;
        if (signedIn) {
            signIn(shell);
        }
        for (const char* language : {"fr", "en", "de", "es", "pt", "cs", "ru", "uk", "tr", "vi", "ja", "ko",
                                     "zh-Hans", "zh-Hant", "ar"}) {
            const std::string shown = language;
            CAPTURE(shown);
            CAPTURE(signedIn);
            REQUIRE(text.useFont(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/fonts", language, ui::theme().font));
            ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", language);
            int homeStep = -1;
            std::vector<float> homeTabs;
            for (const app::Tab tab : tabs) {
                CAPTURE(static_cast<int>(tab));
                app::NavBar bar(shell.session, tab);
                const ui::Insets page = app::pagePadding();
                bar.place({page.left, page.top, 1920 - page.left - page.right, 60}, text);
                std::vector<float> tabsAt;  // where each of the five tabs starts
                for (const auto& child : bar.children()) {
                    if (dynamic_cast<app::NavTab*>(child.get()) != nullptr && tabsAt.size() < 5) {
                        tabsAt.push_back(child->frame.x);
                    }
                }
                if (homeStep < 0) {
                    homeStep = bar.roomStep();
                    homeTabs = tabsAt;
                }
                CHECK(bar.roomStep() == homeStep);
                REQUIRE(tabsAt.size() == homeTabs.size());
                for (std::size_t i = 0; i < tabsAt.size(); ++i) {
                    CHECK(tabsAt[i] == doctest::Approx(homeTabs[i]));
                }
            }
        }
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
    render::destroySoftwareCanvas(vg);
}

namespace {

void openTabAndSettle(Shell& shell, app::Tab tab) {
    shell.application->replace(app::makeTab(shell.session, tab));
    shell.frames(10);
}

}  // namespace

TEST_CASE("nav bar: the reload button shows on Home, Subscriptions and Library only") {
    Shell shell;
    signIn(shell);
    const std::pair<app::Tab, int> tabs[] = {{app::Tab::Home, 1},    {app::Tab::Search, 0},
                                             {app::Tab::Subscriptions, 1}, {app::Tab::Library, 1},
                                             {app::Tab::Downloads, 0}, {app::Tab::Settings, 0}};
    for (const auto& tab : tabs) {
        CAPTURE(static_cast<int>(tab.first));
        openTabAndSettle(shell, tab.first);
        std::vector<app::ReloadButton*> buttons;
        findViews<app::ReloadButton>(shell.application->root(), buttons);
        CHECK(static_cast<int>(buttons.size()) == tab.second);
    }
}

TEST_CASE("nav bar: ✕ on reload asks the tab again at once, within the 10 minutes") {
    Shell shell;
    openTabAndSettle(shell, app::Tab::Home);
    const std::size_t first = shell.youtube.requestsTo("/youtubei/v1/search").size();
    REQUIRE(first > 0);
    openTabAndSettle(shell, app::Tab::Home);  // within the 10 minutes: the kept page, nothing asked
    CHECK(shell.youtube.requestsTo("/youtubei/v1/search").size() == first);
    auto* before = findView<app::NavBar>(shell.application->root());
    auto* button = findView<app::ReloadButton>(shell.application->root());
    REQUIRE(button != nullptr);
    REQUIRE(shell.application->focus().focus(button));
    shell.press(Action::Confirm);
    shell.frames(10);
    auto* after = findView<app::NavBar>(shell.application->root());
    CHECK(after != before);  // a new Home
    CHECK(shell.youtube.requestsTo("/youtubei/v1/search").size() > first);
}

TEST_CASE("nav bar: the reload button sits between the clock and the gear") {
    Shell shell;
    openTabAndSettle(shell, app::Tab::Home);
    auto* bar = findView<app::NavBar>(shell.application->root());
    REQUIRE(bar != nullptr);
    auto* clock = findView<app::ClockLabel>(*bar);
    auto* reload = findView<app::ReloadButton>(*bar);
    auto* gear = findView<app::SettingsGear>(*bar);
    REQUIRE(clock != nullptr);
    REQUIRE(reload != nullptr);
    REQUIRE(gear != nullptr);
    CHECK(clock->absoluteFrame().x + clock->absoluteFrame().width <= reload->absoluteFrame().x + 0.5f);
    CHECK(reload->absoluteFrame().x + reload->absoluteFrame().width <= gear->absoluteFrame().x + 0.5f);
}

TEST_CASE("nav bar: five tabs, L1/R1 go through them; no Channels tab") {
    Shell shell;
    signIn(shell);  // signed out, "Sign in" is a tab of the bar too
    openTabAndSettle(shell, app::Tab::Home);
    std::vector<std::string> names;
    std::vector<app::NavTab*> tabs;
    findViews<app::NavTab>(*shell.application->top(), tabs);
    for (app::NavTab* tab : tabs) {
        std::vector<std::string> all;
        texts(*tab, all);
        names.push_back(all.empty() ? std::string() : all.front());
    }
    CHECK(names == std::vector<std::string>{"Home", "Search", "Subscriptions", "Library", "Downloads"});
    const auto shown = [&shell] {
        auto* bar = findView<app::NavBar>(*shell.application->top());
        REQUIRE(bar != nullptr);
        return bar->tab();
    };
    for (const app::Tab next : {app::Tab::Search, app::Tab::Subscriptions, app::Tab::Library, app::Tab::Downloads,
                                app::Tab::Settings}) {
        CAPTURE(static_cast<int>(next));
        shell.press(Action::R1);
        shell.frames(10);
        CHECK(shown() == next);
    }
    for (const app::Tab previous : {app::Tab::Downloads, app::Tab::Library, app::Tab::Subscriptions, app::Tab::Search,
                                    app::Tab::Home}) {
        CAPTURE(static_cast<int>(previous));
        shell.press(Action::L1);
        shell.frames(10);
        CHECK(shown() == previous);
    }
}

// The reason the Channels tab went into Subscriptions: in French, signed out, the bar had to drop its gaps between the
// tabs (the third step). With five tabs it keeps them, on every tab (the ↻'s room counted everywhere).
TEST_CASE("nav bar: in French the tabs keep their gaps, signed out or in (real fonts)") {
    render::Surface surface{64, 64};
    NVGcontext* vg = render::createSoftwareCanvas(surface);
    REQUIRE(vg != nullptr);
    ui::NanoVgText text(vg);
    REQUIRE(text.useFont(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/fonts", "fr", ui::theme().font));
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "fr");
    for (const bool signedIn : {false, true}) {
        CAPTURE(signedIn);
        Shell shell;
        if (signedIn) {
            signIn(shell);
        }
        ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "fr");
        app::NavBar bar(shell.session, app::Tab::Home);
        const ui::Insets page = app::pagePadding();
        bar.place({page.left, page.top, 1920 - page.left - page.right, 60}, text);
        CHECK(bar.roomStep() < 3);
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
    render::destroySoftwareCanvas(vg);
}
