#include <doctest/doctest.h>

#include <string>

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
