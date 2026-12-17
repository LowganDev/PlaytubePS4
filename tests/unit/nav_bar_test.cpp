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
            shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
            shell.frames(5);
            auto* bar = findView<app::NavBar>(shell.application->root());
            REQUIRE(bar != nullptr);
            const ui::Rect whole = bar->absoluteFrame();
            REQUIRE_FALSE(bar->children().empty());
            const ui::Rect last = bar->children().back()->absoluteFrame();
            CHECK(last.x + last.width <= whole.x + whole.width + 0.5f);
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
            app::NavBar bar(shell.session, app::Tab::Downloads);
            const ui::Insets page = app::pagePadding();
            bar.place({page.left, page.top, 1920 - page.left - page.right, 60}, text);
            const float x = bar.children()[2]->frame.x;  // the first tab, after the logo and the space
            if (firstTab < 0) {
                firstTab = x;
            }
            CHECK(x == doctest::Approx(firstTab));
        }
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
    render::destroySoftwareCanvas(vg);
}
