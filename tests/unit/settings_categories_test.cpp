#include <doctest/doctest.h>

#include <nanovg.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <set>
#include <string>
#include <vector>

#include "app/shell/screens.hpp"
#include "core/data_dir.hpp"
#include "render/nvg_sw.hpp"
#include "render/raster.hpp"
#include "support/shell_harness.hpp"
#include "ui/hints.hpp"
#include "ui/i18n.hpp"
#include "ui/nvg_backend.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

void openSettings(Shell& shell) {
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    shell.frames(10);
}

std::vector<ui::View*> categoryCards(Shell& shell) {
    std::vector<ui::View*> all;
    std::vector<ui::View*> pending{shell.application->top()};
    while (!pending.empty()) {  // depth first, in order
        ui::View* view = pending.back();
        pending.pop_back();
        if (view->name == "settings category") {
            all.push_back(view);
        }
        for (auto it = view->children().rbegin(); it != view->children().rend(); ++it) {
            pending.push_back(it->get());
        }
    }
    return all;
}

// the row of the page on top whose name is `label`
ui::ValueRow* valueRow(Shell& shell, const std::string& label) {
    std::vector<ui::ValueRow*> rows;
    findViews<ui::ValueRow>(*shell.application->top(), rows);
    for (ui::ValueRow* row : rows) {
        std::vector<std::string> all;
        texts(*row, all);
        if (!all.empty() && all.front() == label) {
            return row;
        }
    }
    return nullptr;
}

std::string firstText(ui::View& view) {
    std::vector<std::string> all;
    texts(view, all);
    return all.empty() ? std::string() : all.front();
}

// the labels of the rows of the screen on top
std::vector<std::string> rowLabels(Shell& shell) {
    std::vector<ui::ValueRow*> rows;
    findViews<ui::ValueRow>(*shell.application->top(), rows);
    std::vector<std::string> labels;
    for (ui::ValueRow* row : rows) {
        labels.push_back(firstText(*row));
    }
    return labels;
}

const std::vector<std::string> kCards{"Display", "Playback", "Home and videos", "SponsorBlock", "Account and history",
                                      "About"};

}  // namespace

// the icon and the name in the middle of the card's height, not up against its top
TEST_CASE("settings: a card's icon and name sit in the middle of its height") {
    Shell shell;
    openSettings(shell);
    for (ui::View* card : categoryCards(shell)) {
        CAPTURE(firstText(*card));
        ui::View* icon = anyNamed(*card, "category icon");
        std::vector<ui::Label*> labels;
        findViews<ui::Label>(*card, labels);
        REQUIRE(icon != nullptr);
        REQUIRE(labels.size() == 1);
        const float above = icon->absoluteFrame().y - card->absoluteFrame().y;
        const ui::Rect name = labels[0]->absoluteFrame();
        const float below = card->absoluteFrame().y + card->frame.height - (name.y + name.height);
        CHECK(above > 0);
        CHECK(std::abs(above - below) <= 2);
        CHECK(icon->absoluteFrame().y + icon->frame.height < name.y);  // the icon above the name
    }
}

TEST_CASE("settings: six cards, two rows of three") {
    Shell shell;
    openSettings(shell);
    const std::vector<ui::View*> cards = categoryCards(shell);
    REQUIRE(cards.size() == 6);
    for (std::size_t i = 0; i < cards.size(); ++i) {
        CHECK(firstText(*cards[i]) == kCards[i]);
    }
    const float top = cards[0]->absoluteFrame().y;
    const float bottom = cards[3]->absoluteFrame().y;
    CHECK(bottom > top);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(cards[i]->absoluteFrame().y == doctest::Approx(top));
        CHECK(cards[i + 3]->absoluteFrame().y == doctest::Approx(bottom));
        CHECK(cards[i]->absoluteFrame().x == doctest::Approx(cards[i + 3]->absoluteFrame().x));
    }
    CHECK(rowLabels(shell).empty());  // the rows are on the pages
}

TEST_CASE("settings: a card opens its page; Back returns to that card") {
    Shell shell;
    openSettings(shell);
    openSettingsPage(shell, "Playback");
    CHECK(shell.application->depth() == 2);
    CHECK(shows(*shell.application, "Playback"));
    CHECK(shows(*shell.application, "Maximum playback quality"));
    CHECK_FALSE(shows(*shell.application, "Accent colour"));
    shell.press(Action::Back);
    shell.frames(5);
    CHECK(shell.application->depth() == 1);
    ui::View* focused = shell.application->focus().focused();
    REQUIRE(focused != nullptr);
    CHECK(focused->name == "settings category");
    CHECK(firstText(*focused) == "Playback");
}

TEST_CASE("settings: every row is on exactly one page, signed out and signed in") {
    const std::vector<std::string> keysOut{
        "settings.accent", "settings.language", "settings.interface_size", "settings.logo", "settings.quality",
        "settings.autoplay", "settings.preload", "settings.subtitle_size", "settings.subtitle_background",
        "settings.invidious", "settings.topics", "settings.shorts", "settings.dearrow", "settings.dislikes",
        "SponsorBlock", "settings.sponsor.categories", "shell.signin", "settings.watch_history",
        "settings.local_history", "settings.local_history.clear", "settings.version", "settings.whats_new",
        "settings.update", "settings.crash_reports", "settings.setup", "settings.licenses"};
    for (const bool signedIn : {false, true}) {
        CAPTURE(signedIn);
        Shell shell;
        if (signedIn) {
            signIn(shell);
        }
        std::vector<std::string> expected;
        for (const std::string& key : keysOut) {
            if (signedIn && (key == "shell.signin" || key == "settings.local_history" ||
                             key == "settings.local_history.clear")) {
                continue;
            }
            expected.push_back(key == "SponsorBlock" ? key : ui::tr(key));
        }
        if (signedIn) {
            expected.push_back(ui::tr("settings.account.youtube"));
            expected.push_back(ui::tr("settings.signout"));
        }
        std::vector<std::string> seen;
        for (const std::string& card : kCards) {
            openSettings(shell);
            openSettingsPage(shell, card);
            for (const std::string& label : rowLabels(shell)) {
                CAPTURE(label);
                CHECK(std::find(seen.begin(), seen.end(), label) == seen.end());  // not on two pages
                seen.push_back(label);
            }
        }
        std::sort(seen.begin(), seen.end());
        std::sort(expected.begin(), expected.end());
        CHECK(seen == expected);
    }
}

TEST_CASE("settings: an update downloaded from About shows as ready on the cards' banner") {
    Shell shell;
    shell.youtube.publishRelease("9.0.0", std::string(150000, 'k'));
    shell.session.updateUrl = shell.youtube.baseUrl() + "/github/latest";
    core::setDataRoot(shell.dir.path);
    shell.session.checkForUpdate();
    openSettings(shell);
    openSettingsPage(shell, "About");
    pressAnywhere(shell, "Software update");
    pressInDialog(shell, "Download");
    shell.frames(5);
    REQUIRE(shell.application->hasModal());  // how to install it
    shell.press(Action::Confirm);
    shell.frames(3);
    shell.press(Action::Back);  // to the cards
    shell.frames(5);
    CHECK(shell.application->depth() == 1);
    CHECK(shows(*shell.application, ui::tr("settings.update.banner_ready")));
    core::setDataRoot({});
}

TEST_CASE("settings: the category names fit their card in the 15 languages (real fonts)") {
    render::Surface surface{64, 64};
    NVGcontext* vg = render::createSoftwareCanvas(surface);
    REQUIRE(vg != nullptr);
    ui::NanoVgText text(vg);
    const char* keys[] = {"settings.display", "settings.playback", "settings.category.home", "settings.category.account",
                          "settings.about"};  // and "SponsorBlock", the same in every language
    for (const char* language : {"en", "fr", "de", "es", "pt", "cs", "ru", "uk", "tr", "vi", "ja", "ko", "zh-Hans",
                                 "zh-Hant", "ar"}) {
        CAPTURE(language);
        REQUIRE(text.useFont(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/fonts", language, ui::theme().font));
        ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", language);
        for (const char* key : keys) {
            const std::string name = ui::tr(key);
            CAPTURE(name);
            const auto lines = text.breakLines(name, app::categoryNameStyle(), app::kCategoryNameWidth, 0);
            CHECK(lines.size() <= 2);
        }
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
    render::destroySoftwareCanvas(vg);
}

TEST_CASE("settings: an update download left with its page can be started again from the cards") {
    Shell shell;
    shell.youtube.publishRelease("9.0.0", std::string(150000, 'k'));
    shell.session.updateUrl = shell.youtube.baseUrl() + "/github/latest";
    core::setDataRoot(shell.dir.path);
    shell.session.checkForUpdate();
    openSettings(shell);
    openSettingsPage(shell, "About");
    shell.youtube.holdPackage(true);
    shell.session.synchronous = false;  // the download runs on its own thread, held by the fake
    pressAnywhere(shell, "Software update");
    pressInDialog(shell, "Download");
    CHECK(shell.session.updateProgress.downloading);
    shell.press(Action::Back);  // the page goes, and its download with it
    shell.youtube.holdPackage(false);
    for (int i = 0; i < 100 && shell.session.updateProgress.downloading; ++i) {
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK_FALSE(shell.session.updateProgress.downloading);
    shell.session.synchronous = true;
    ui::View* banner = anyNamed(shell.application->root(), "update banner");
    REQUIRE(banner != nullptr);
    REQUIRE(shell.application->focus().focus(banner));
    shell.press(Action::Confirm);
    CHECK(shell.application->hasModal());  // the download can be asked again
    shell.press(Action::Back);
    core::setDataRoot({});
}

TEST_CASE("settings: no touchpad while the page's update download runs") {
    Shell shell;
    shell.youtube.publishRelease("9.0.0", std::string(150000, 'k'));
    shell.session.updateUrl = shell.youtube.baseUrl() + "/github/latest";
    core::setDataRoot(shell.dir.path);
    shell.session.checkForUpdate();
    openSettings(shell);
    openSettingsPage(shell, "About");
    shell.youtube.holdPackage(true);
    shell.session.synchronous = false;  // the download runs on its own thread, held by the fake
    pressAnywhere(shell, "Software update");
    pressInDialog(shell, "Download");
    REQUIRE(shell.session.updateProgress.downloading);
    ui::Screen* page = shell.application->top();
    for (const auto& item : ui::hintItems(shell.application->focus().actionChain(), false, false)) {
        CHECK(item.glyphs.front() != Action::Touchpad);
    }
    shell.press(Action::Touchpad);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shell.application->top() == page);
    CHECK(shell.session.updateProgress.downloading);
    pressAnywhere(shell, "Third-party licences");  // a page over the one that downloads
    page = shell.application->top();
    shell.press(Action::Touchpad);
    CHECK(shell.application->top() == page);
    CHECK(shell.session.updateProgress.downloading);
    shell.youtube.holdPackage(false);
    for (int i = 0; i < 300 && !shell.session.updateProgress.ready; ++i) {
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shell.session.synchronous = true;
    core::setDataRoot({});
}

TEST_CASE("settings: a download started from the cards' banner shows its progress and its end on About too") {
    Shell shell;
    shell.youtube.publishRelease("9.0.0", std::string(150000, 'k'));
    shell.session.updateUrl = shell.youtube.baseUrl() + "/github/latest";
    core::setDataRoot(shell.dir.path);
    shell.session.checkForUpdate();
    openSettings(shell);
    shell.youtube.holdPackage(true);
    shell.session.synchronous = false;  // the download runs on its own thread, held by the fake
    ui::View* banner = anyNamed(shell.application->root(), "update banner");
    REQUIRE(banner != nullptr);
    REQUIRE(shell.application->focus().focus(banner));
    shell.press(Action::Confirm);
    pressInDialog(shell, "Download");
    REQUIRE(shell.session.updateProgress.downloading);
    openSettingsPage(shell, "About");
    ui::ValueRow* row = valueRow(shell, "Software update");
    REQUIRE(row != nullptr);
    CHECK(row->value() == "Downloading\xE2\x80\xA6 0%");
    shell.youtube.holdPackage(false);
    for (int i = 0; i < 300 && !shell.session.updateProgress.ready; ++i) {
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(shell.session.updateProgress.ready);
    shell.frames(3);
    CHECK(row->value() == "Ready to install");
    shell.session.synchronous = true;
    core::setDataRoot({});
}

namespace {

ui::Label* helpLabel(Shell& shell) {
    return dynamic_cast<ui::Label*>(anyNamed(*shell.application->top(), "setting help"));
}

// every setting row of the page on top
std::vector<ui::ValueRow*> pageRows(Shell& shell) {
    std::vector<ui::ValueRow*> rows;
    findViews<ui::ValueRow>(*shell.application->top(), rows);
    return rows;
}

// the six pages, one after the other, in the language now loaded: `check` runs on each
template <typename Check>
void eachPage(Shell& shell, Check check) {
    const app::SettingsPage pages[] = {app::SettingsPage::Display,      app::SettingsPage::Playback,
                                       app::SettingsPage::HomeVideos,   app::SettingsPage::SponsorBlock,
                                       app::SettingsPage::Account,      app::SettingsPage::About};
    for (const app::SettingsPage page : pages) {
        openSettings(shell);
        shell.application->push(app::makeSettingsPage(shell.session, page));
        shell.frames(5);
        CAPTURE(static_cast<int>(page));
        check();
    }
}

}  // namespace

TEST_CASE("settings: a page's help line says what the focused setting does and follows the focus") {
    Shell shell;
    openSettings(shell);
    openSettingsPage(shell, "Display");
    ui::Label* help = helpLabel(shell);
    REQUIRE(help != nullptr);
    ui::ValueRow* language = valueRow(shell, "Language");
    REQUIRE(language != nullptr);
    REQUIRE(shell.application->focus().focus(language));
    shell.frames(2);
    CHECK(help->text() == ui::tr("settings.help.language"));
    CHECK(language->help() == ui::tr("settings.help.language"));
    shell.press(Action::Down);
    CHECK(help->text() == ui::tr("settings.help.interface_size"));
    shell.press(Action::Up);
    CHECK(help->text() == ui::tr("settings.help.language"));
}

TEST_CASE("settings: every setting row of the six pages has a help line") {
    for (const bool signedInUser : {false, true}) {
        Shell shell;
        if (signedInUser) {
            signIn(shell);
        }
        std::size_t rows = 0;
        eachPage(shell, [&] {
            CHECK(helpLabel(shell) != nullptr);
            for (ui::ValueRow* row : pageRows(shell)) {
                CAPTURE(firstText(*row));
                CHECK_FALSE(row->help().empty());
                ++rows;
            }
        });
        CHECK(rows == (signedInUser ? 25u : 26u));  // the Account page: 4 rows signed out, 3 signed in
    }
}

TEST_CASE("settings: a long help text takes two lines at most and stays above the hints") {
    // the languages whose texts run longest (Turkish the longest), then French, which the other tests keep
    for (const char* language : {"de", "ru", "tr", "fr"}) {
        CAPTURE(language);
        Shell shell;
        shell.metrics.widthFactor = 0.6f;  // the real fonts are nearer 0.6 of their size than 0.5
        ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", language);
        for (const bool signedInUser : {false, true}) {
            if (signedInUser) {
                signIn(shell);
            }
            eachPage(shell, [&] {
                ui::Label* help = helpLabel(shell);
                REQUIRE(help != nullptr);
                for (ui::ValueRow* row : pageRows(shell)) {
                    REQUIRE(shell.application->focus().focus(row));
                    shell.frames(2);
                    CAPTURE(row->help());
                    CHECK(help->text() == row->help());
                    CHECK(help->lines().size() <= 2);
                    REQUIRE_FALSE(help->lines().empty());
                    CHECK(help->lines().back().find("\xE2\x80\xA6") == std::string::npos);  // not cut short with a …
                    const ui::Rect frame = help->absoluteFrame();
                    CHECK(frame.y + frame.height <= 1080 - ui::kHintsReach);
                    // the rows scroll above it, never under it
                    CHECK(row->absoluteFrame().y + row->frame.height <= frame.y + 1);
                }
            });
        }
    }
}
