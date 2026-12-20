#include <doctest/doctest.h>

#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app/changelog.hpp"
#include "app/settings.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/screensaver.hpp"
#include "app/shell/session.hpp"
#include "core/data_dir.hpp"
#include "core/file_io.hpp"
#include "core/task.hpp"
#include "core/version.hpp"
#include "support/files.hpp"
#include "support/shell_harness.hpp"
#include "app/shell/crash_dialog.hpp"
#include "ui/application.hpp"
#include "ui/qr_view.hpp"
#include "ui/hints.hpp"
#include "ui/i18n.hpp"
#include "ui/label.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

struct SettingsShell {
    Shell shell;
    SettingsShell() {
        shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
        shell.frames(10);
    }
};

}  // namespace

TEST_CASE("the app opens on Home with four tabs and the settings' gear beside the account; each replaces the screen") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(10);
    for (const char* tab : {"Home", "Search", "Subscriptions", "Library"}) {
        CHECK_MESSAGE(shows(*shell.application, tab), tab);
    }
    CHECK_FALSE(shows(*shell.application, "Settings"));  // no text tab any more
    pressAnywhere(shell, "Library");
    shell.frames(5);
    CHECK(shell.application->depth() == 1);
    ui::View* gear = anyNamed(shell.application->root(), "settings");
    REQUIRE(gear != nullptr);
    REQUIRE(shell.application->focus().focus(gear));
    shell.press(Action::Confirm);
    shell.frames(5);
    CHECK(shell.application->depth() == 1);
    CHECK(shows(*shell.application, "Display"));  // the first category's card
    // on the settings, Up from the first card lands on the gear (the screen shown)
    shell.press(Action::Up);
    CHECK(shell.application->focus().focused() == anyNamed(shell.application->root(), "settings"));
}

TEST_CASE("the accent colour applies at once and is saved") {
    SettingsShell s;
    openSettingsPage(s.shell, "Display");
    CHECK(shows(*s.shell.application, "Accent colour"));
    CHECK(shows(*s.shell.application, "White"));  // the default
    pressAnywhere(s.shell, "Accent colour");
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "PlayStation blue");
    CHECK_FALSE(s.shell.application->hasModal());
    CHECK(ui::theme().accent.r == 0x00);
    CHECK(ui::theme().accent.b == 0xD1);
    CHECK(shows(*s.shell.application, "PlayStation blue"));
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").accent == "playstation");
}

TEST_CASE("a new language is saved and applies at the next start") {
    SettingsShell s;
    openSettingsPage(s.shell, "Display");
    CHECK(shows(*s.shell.application, "System"));
    pressAnywhere(s.shell, "Language");
    pressAnywhere(s.shell, "Deutsch");
    CHECK(s.shell.session.settings().language == "de");
    CHECK(shows(*s.shell.application, "Deutsch (at next start)"));
    pressAnywhere(s.shell, "Language");
    pressAnywhere(s.shell, "System");
    CHECK(shows(*s.shell.application, "System"));
}

TEST_CASE("about shows the version, and the licences page opens each licence") {
    SettingsShell s;
    openSettingsPage(s.shell, "About");
    CHECK(shows(*s.shell.application, core::version()));
    pressAnywhere(s.shell, "Third-party licences");
    s.shell.frames(10);
    CHECK(s.shell.application->depth() == 3);
    CHECK(shows(*s.shell.application, "FFmpeg"));
    CHECK(shows(*s.shell.application, "LGPL-3.0-or-later"));
    pressAnywhere(s.shell, "FFmpeg");
    s.shell.frames(10);
    CHECK(s.shell.application->depth() == 4);
    CHECK(showsSomewhere(*s.shell.application, "GNU LESSER GENERAL PUBLIC LICENSE"));
}

TEST_CASE("the licences page opens the copyright notices, with the FreeType credit") {
    SettingsShell s;
    openSettingsPage(s.shell, "About");
    pressAnywhere(s.shell, "Third-party licences");
    s.shell.frames(10);
    pressAnywhere(s.shell, "Copyright notices");
    s.shell.frames(10);
    CHECK(s.shell.application->depth() == 4);
    CHECK(showsSomewhere(*s.shell.application,
                         "Portions of this software are copyright \xC2\xA9 2024 The FreeType Project"));
    CHECK(showsSomewhere(*s.shell.application, "Copyright (C) 1999-2000, 2017 Dov Grobgeld"));
}

TEST_CASE("settings are saved and read back by a new session; pictures are fetched over https only") {
    ShellDir dir;
    {
        app::AppSession session(testHttp(), dir.path + "/settings.json");
        session.settings().accent = "green";
        CHECK(session.saveSettings());
    }
    app::AppSession session(testHttp(), dir.path + "/settings.json");
    CHECK(session.settings().accent == "green");
    CHECK_FALSE(session.fetchImage("http://example.com/a.jpg", {}).ok());
    app::AppSession noFile(testHttp());
    CHECK_FALSE(noFile.saveSettings());
}

TEST_CASE("L1 and R1 go to the previous and the next tab, from anywhere on a tab screen; no further at the ends") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(10);
    const auto tab = [&shell] {  // the tab of the navigation bar of the screen shown
        app::Tab found = app::Tab::Home;
        int bars = 0;
        std::function<void(ui::View&)> walk = [&](ui::View& view) {
            if (auto* bar = dynamic_cast<app::NavBar*>(&view)) {
                found = bar->tab();
                ++bars;
            }
            for (const auto& child : view.children()) {
                walk(*child);
            }
        };
        walk(*shell.application->top());
        REQUIRE(bars == 1);
        return found;
    };
    const auto step = [&shell](Action action) {
        shell.press(action);
        shell.frames(10);
    };
    REQUIRE(tab() == app::Tab::Home);
    bool hinted = false;
    for (const ui::HintItem& item : ui::hintItems(shell.application->focus().actionChain(), true, false)) {
        hinted = hinted || (item.label == "Tabs" && item.glyphs.size() == 2 && item.glyphs[0] == Action::L1 &&
                            item.glyphs[1] == Action::R1);
    }
    CHECK(hinted);  // one hint for the pair
    ui::Screen* home = shell.application->top();
    step(Action::L1);  // the first tab: nothing before it
    CHECK(shell.application->top() == home);
    step(Action::R1);
    CHECK(tab() == app::Tab::Search);
    CHECK(shell.application->depth() == 1);
    step(Action::R1);
    CHECK(tab() == app::Tab::Subscriptions);
    step(Action::R1);
    CHECK(tab() == app::Tab::Library);
    step(Action::R1);
    CHECK(tab() == app::Tab::Downloads);
    step(Action::R1);
    CHECK(tab() == app::Tab::Settings);
    ui::Screen* settings = shell.application->top();
    step(Action::R1);  // the last tab: nothing after it
    CHECK(shell.application->top() == settings);
    step(Action::L1);
    CHECK(tab() == app::Tab::Downloads);
    step(Action::L1);
    CHECK(tab() == app::Tab::Library);
    step(Action::L1);
    CHECK(tab() == app::Tab::Subscriptions);
    step(Action::L1);
    step(Action::L1);
    CHECK(tab() == app::Tab::Home);
}

// L1 / R1 repeat when held (for the player's 10 s jumps): on the tabs a press is still one tab, however long
TEST_CASE("a held R1 goes one tab on, however long it is held") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(10);
    shell.hold(Action::R1);
    shell.frames(10);
    ui::Screen* search = shell.application->top();
    for (int i = 0; i < 5; ++i) {
        shell.repeat(Action::R1);
        shell.frames(10);
    }
    CHECK(shell.application->top() == search);
    shell.release(Action::R1);
    shell.press(Action::R1);  // a new press: the next tab
    shell.frames(10);
    CHECK(shell.application->top() != search);
}

TEST_CASE("a tab opens with the focus on its own tab") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(10);
    pressAnywhere(shell, "Library");
    shell.frames(5);
    ui::View* focused = shell.application->focus().focused();
    REQUIRE(focused != nullptr);
    std::vector<std::string> labels;
    texts(*focused, labels);
    REQUIRE_FALSE(labels.empty());
    CHECK(labels.front() == "Library");
}

TEST_CASE("software update: a newer version shows in the settings, its package downloads and is checked") {
    SettingsShell s;
    const std::string package(150000, 'k');
    s.shell.youtube.publishRelease("9.0.0", package);
    s.shell.session.updateUrl = s.shell.youtube.baseUrl() + "/github/latest";
    core::setDataRoot(s.shell.dir.path);
    s.shell.session.checkForUpdate();
    CHECK(s.shell.session.update.has_value());
    s.shell.application->replace(app::makeTab(s.shell.session, app::Tab::Settings));
    s.shell.frames(5);
    openSettingsPage(s.shell, "About");
    CHECK(showsSomewhere(*s.shell.application, "Version 9.0.0 available"));
    pressAnywhere(s.shell, "Software update");
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Download");
    s.shell.frames(5);
    CHECK(showsSomewhere(*s.shell.application, "Ready to install"));
    const std::string path = s.shell.dir.path + "/pkg/Playtube-9.0.0.pkg";
    REQUIRE(std::filesystem::exists(path));
    CHECK(std::filesystem::file_size(path) == package.size());
    s.shell.press(Action::Back);
    core::setDataRoot({});
}

TEST_CASE("software update: a banner at the top of the settings, focused first, downloads the package") {
    SettingsShell s;
    s.shell.youtube.publishRelease("9.0.0", std::string(150000, 'k'));
    s.shell.session.updateUrl = s.shell.youtube.baseUrl() + "/github/latest";
    core::setDataRoot(s.shell.dir.path);
    s.shell.session.checkForUpdate();
    s.shell.application->replace(app::makeTab(s.shell.session, app::Tab::Settings));
    s.shell.frames(5);
    CHECK(shows(*s.shell.application, "Playtube 9.0.0 is available"));
    const ui::View* focused = s.shell.application->focus().focused();
    REQUIRE(focused != nullptr);
    CHECK(focused->name == "update banner");
    s.shell.press(Action::Confirm);
    s.shell.frames(3);
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Download");
    s.shell.frames(5);
    REQUIRE(s.shell.application->hasModal());  // how to install it
    s.shell.press(Action::Confirm);
    s.shell.frames(3);
    CHECK(shows(*s.shell.application, ui::tr("settings.update.banner_ready")));
    // its longer text wraps beside "Ready to install" and the banner grows to hold its lines (it used to overflow)
    const ui::View* banner = anyNamed(s.shell.application->root(), "update banner");
    REQUIRE(banner != nullptr);
    const ui::Rect box = banner->absoluteFrame();
    std::vector<const ui::View*> pending{banner};
    while (!pending.empty()) {
        const ui::View* view = pending.back();
        pending.pop_back();
        for (const auto& child : view->children()) {
            pending.push_back(child.get());
        }
        if (const auto* label = dynamic_cast<const ui::Label*>(view)) {  // its lines, as drawn
            const ui::Rect at = label->absoluteFrame();
            const float drawn = static_cast<float>(label->lines().size()) * label->style.size * 1.25f;
            CHECK(at.y + std::max(at.height, drawn) <= box.y + box.height - banner->padding.bottom + 0.01f);
        }
    }
    CHECK(std::filesystem::exists(s.shell.dir.path + "/pkg/Playtube-9.0.0.pkg"));
    s.shell.press(Action::Confirm);  // the banner again: how to install it, nothing downloaded twice
    s.shell.frames(3);
    CHECK(s.shell.application->hasModal());
    s.shell.press(Action::Back);
    core::setDataRoot({});
}

TEST_CASE("what's new: the settings open the changelog shipped with Playtube, newest version first") {
    SettingsShell s;
    std::string text;
    REQUIRE(core::readSmallFile(s.shell.session.changelogFile, 1 << 20, text) == core::ReadStatus::Ok);
    const auto versions = app::parseChangelog(text);
    REQUIRE(versions.size() > 1);
    openSettingsPage(s.shell, "About");
    pressAnywhere(s.shell, "What's new");
    s.shell.frames(5);
    CHECK(s.shell.application->depth() == 3);
    CHECK(shows(*s.shell.application, "What's new"));
    CHECK(shows(*s.shell.application, versions[0].version));
    CHECK(shows(*s.shell.application, versions[0].date));
    // a category heading shows as its text alone; the first entry that is not one, with its bullet
    const auto& notes = versions[0].entries;
    const auto heading = std::find_if(notes.begin(), notes.end(), [](const app::Note& note) { return note.heading; });
    if (heading != notes.end()) {
        CHECK(shows(*s.shell.application, heading->text));
        CHECK_FALSE(shows(*s.shell.application, "\xE2\x80\xA2 " + heading->text));
    }
    const auto entry = std::find_if(notes.begin(), notes.end(), [](const app::Note& note) { return !note.heading; });
    REQUIRE(entry != notes.end());
    CHECK(shows(*s.shell.application, "\xE2\x80\xA2 " + entry->text));
    CHECK(shows(*s.shell.application, versions[1].version));
    s.shell.press(Action::Back);
    s.shell.frames(5);
    CHECK(s.shell.application->depth() == 2);  // back on À propos

    // no changelog to read: said, nothing else
    s.shell.session.changelogFile = s.shell.dir.path + "/none.md";
    pressAnywhere(s.shell, "What's new");
    s.shell.frames(5);
    CHECK(shows(*s.shell.application, ui::tr("whats_new.none")));
    s.shell.press(Action::Back);
    s.shell.frames(5);
}

TEST_CASE("software update: the window before the download tells what is new in the version") {
    SettingsShell s;
    s.shell.youtube.publishRelease("9.0.0", std::string(150000, 'k'), "- Groups in the downloads.\n- A Channels tab.\n");
    s.shell.session.updateUrl = s.shell.youtube.baseUrl() + "/github/latest";
    core::setDataRoot(s.shell.dir.path);
    s.shell.session.checkForUpdate();
    REQUIRE(s.shell.session.update.has_value());
    CHECK(s.shell.session.update->notes.size() == 2);
    s.shell.application->replace(app::makeTab(s.shell.session, app::Tab::Settings));
    s.shell.frames(5);
    s.shell.press(Action::Confirm);  // the banner
    s.shell.frames(3);
    REQUIRE(s.shell.application->hasModal());
    CHECK(shows(*s.shell.application, "\xE2\x80\xA2 Groups in the downloads."));
    CHECK(shows(*s.shell.application, "\xE2\x80\xA2 A Channels tab."));
    // the focus on Download: Cross downloads at once, as before
    const auto* focused = dynamic_cast<const ui::Button*>(s.shell.application->focus().focused());
    REQUIRE(focused != nullptr);
    s.shell.press(Action::Confirm);
    s.shell.frames(5);
    CHECK(std::filesystem::exists(s.shell.dir.path + "/pkg/Playtube-9.0.0.pkg"));
    s.shell.press(Action::Back);
    core::setDataRoot({});
}

TEST_CASE("software update: no banner when Playtube is up to date; asked from the settings it says so") {
    SettingsShell s;
    CHECK_FALSE(s.shell.session.update.has_value());
    CHECK_FALSE(showsSomewhere(*s.shell.application, "is available"));
    s.shell.youtube.publishRelease("0.1.0", "old");
    s.shell.session.updateUrl = s.shell.youtube.baseUrl() + "/github/latest";
    openSettingsPage(s.shell, "About");
    pressAnywhere(s.shell, "Software update");
    s.shell.frames(3);
    CHECK_FALSE(s.shell.session.update.has_value());
    CHECK(showsSomewhere(*s.shell.application, "Playtube is up to date"));
}

TEST_CASE("the screensaver: the time, large, and the date on black; it moves every minute; any button closes it") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(5);
    const auto asked = shell.youtube.requests().size();
    shell.application->showModal(app::makeScreensaver(shell.session));
    shell.frames(5);
    CHECK(app::Screensaver::shown());
    CHECK(showsSomewhere(*shell.application, "21:45"));        // the fixed clock of the tests
    CHECK(showsSomewhere(*shell.application, "Saturday 17"));
    CHECK(shell.youtube.requests().size() == asked);           // no videos, nothing asked
    const ui::View* saver = anyNamed(shell.application->root(), "screensaver");
    REQUIRE(saver != nullptr);
    const float before = saver->padding.left + saver->padding.top;
    app::Screensaver::tick(app::Screensaver::kMoveMs + 1);
    shell.frames(2);
    CHECK(saver->padding.left + saver->padding.top != before);  // somewhere else
    shell.press(Action::Right);
    CHECK_FALSE(shell.application->hasModal());
    CHECK_FALSE(app::Screensaver::shown());
}

TEST_CASE("logo: chosen in the settings, the YouTube logo is fetched and shown in the header; back to Playtube's") {
    SettingsShell s;
    s.shell.session.youtubeLogoUrl = s.shell.youtube.baseUrl() + "/logo.svg";
    openSettingsPage(s.shell, "Display");
    CHECK(shows(*s.shell.application, "Playtube"));
    CHECK_FALSE(app::logoPictureShown());
    pressAnywhere(s.shell, "Logo");
    s.shell.frames(3);
    CHECK(s.shell.session.settings().logo == "youtube");
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").logo == "youtube");
    CHECK(s.shell.youtube.requestsTo("/logo.svg").size() == 1);
    CHECK(app::logoPictureShown());
    pressAnywhere(s.shell, "Logo");
    s.shell.frames(3);
    CHECK_FALSE(app::logoPictureShown());
    CHECK(s.shell.session.settings().logo == "playtube");
}

TEST_CASE("logo: nothing fetched while Playtube's is chosen; a file it cannot draw keeps Playtube's") {
    Shell shell;
    shell.session.youtubeLogoUrl = shell.youtube.baseUrl() + "/logo.svg";
    shell.session.applyLogo();
    CHECK(shell.youtube.requestsTo("/logo.svg").empty());
    shell.session.settings().logo = "youtube";
    shell.session.youtubeLogoUrl = shell.youtube.baseUrl() + "/github/latest";  // not an SVG
    shell.session.applyLogo();
    CHECK_FALSE(app::logoPictureShown());
    shell.session.settings().logo = "playtube";
    shell.session.applyLogo();
}

TEST_CASE("after a crash the next start offers a QR code to report it, once; 'Don't ask again' turns that off") {
    const std::string crash =
        "crash: Playtube 1.3.0 time 1795980287 signal 11 base 0x400000 address 0x0 rip 0x40008f rsp 0x1 rbp 0x2\n"
        "context: 0x0\nstack: 0x1474925 0x400050\n";
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(10);
    REQUIRE(app::offerCrashReport(shell.session, crash, {"13.52", false}));
    shell.frames(5);
    REQUIRE(shell.application->hasModal());
    CHECK(showsSomewhere(*shell.application, "It seems Playtube has crashed"));
    auto* code = dynamic_cast<ui::QrView*>(anyNamed(shell.application->root(), "qr code"));
    REQUIRE(code != nullptr);
    CHECK(code->valid());
    CHECK(code->modules() <= 85);
    // shown once: the crash is passed already (the app may be closed on the dialog), saved
    CHECK(shell.session.settings().crashSeen == static_cast<std::int64_t>(crash.size()));
    CHECK(app::loadSettings(shell.dir.path + "/settings.json").crashSeen == static_cast<std::int64_t>(crash.size()));
    // "Not now" (the second button): closed; the same crash is never brought up again, the offers stay on
    shell.press(Action::Down);
    shell.press(Action::Confirm);
    shell.frames(3);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shell.session.settings().crashReports);
    CHECK_FALSE(app::offerCrashReport(shell.session, crash, {"13.52", false}));
    // a second crash, and this time "Don't ask again" (the third button)
    const std::string two = crash + crash;
    REQUIRE(app::offerCrashReport(shell.session, two, {"13.52", false}));
    shell.frames(5);
    shell.press(Action::Down);
    shell.press(Action::Down);
    shell.press(Action::Confirm);
    shell.frames(3);
    CHECK_FALSE(shell.application->hasModal());
    CHECK_FALSE(shell.session.settings().crashReports);
    CHECK_FALSE(app::offerCrashReport(shell.session, two + crash, {"13.52", false}));
    const app::Settings saved = app::loadSettings(shell.dir.path + "/settings.json");
    CHECK_FALSE(saved.crashReports);
    CHECK(saved.crashSeen == static_cast<std::int64_t>((two + crash).size()));
    // a crash of a version before the reports existed: never offered
    Shell old;
    old.application->replace(app::makeTab(old.session, app::Tab::Home));
    old.frames(10);
    CHECK_FALSE(app::offerCrashReport(old.session, "crash: Playtube 1.2.2 time 5 signal 11 base 0x400000 address 0x0 rip 0x400001 rsp 0x1 rbp 0x2\ncontext: 0x0\nstack: 0x400050\n", {"13.52", false}));
}

TEST_CASE("settings: the offer to report crashes can be turned off and on") {
    SettingsShell s;
    openSettingsPage(s.shell, "About");
    CHECK(shows(*s.shell.application, "Offer to report crashes"));
    pressAnywhere(s.shell, "Offer to report crashes");
    CHECK_FALSE(s.shell.session.settings().crashReports);
    CHECK_FALSE(app::loadSettings(s.shell.dir.path + "/settings.json").crashReports);
    pressAnywhere(s.shell, "Offer to report crashes");
    CHECK(s.shell.session.settings().crashReports);
}

TEST_CASE("first-launch setup: four pages, each can be passed; the choices are saved and the home opens") {
    Shell shell;
    CHECK_FALSE(shell.session.settings().setupDone);
    shell.application->replace(app::makeSetup(shell.session));
    shell.frames(10);
    CHECK(shows(*shell.application, "Welcome to Playtube"));
    CHECK(showsSomewhere(*shell.application, "Step 1 of 4"));
    // 1. the language: chosen in the list, kept
    pressAnywhere(shell, "Language");
    REQUIRE(shell.application->hasModal());
    pressAnywhere(shell, "Fran\xC3\xA7" "ais");
    shell.frames(5);
    CHECK(shell.session.settings().language == "fr");
    pressAnywhere(shell, "Continue");
    shell.frames(5);
    // 2. the account: without one here
    CHECK(showsSomewhere(*shell.application, "Step 2 of 4"));
    CHECK(findPressable(shell.application->root(), "Google account") != nullptr);
    CHECK(showsSomewhere(*shell.application, "tied to no Google account"));
    CHECK(findPressable(shell.application->root(), "Continue") == nullptr);  // a card is the answer
    pressAnywhere(shell, "Local account");
    shell.frames(5);
    // 3. the home's topics and Shorts
    CHECK(showsSomewhere(*shell.application, "Step 3 of 4"));
    pressAnywhere(shell, "Show Shorts");
    CHECK_FALSE(shell.session.settings().shorts);
    pressAnywhere(shell, "Back");
    shell.frames(5);
    CHECK(showsSomewhere(*shell.application, "Step 2 of 4"));
    pressAnywhere(shell, "Local account");
    shell.frames(5);
    pressAnywhere(shell, "Continue");
    shell.frames(5);
    // 4. the other choices
    CHECK(showsSomewhere(*shell.application, "Step 4 of 4"));
    pressAnywhere(shell, "Maximum playback quality");
    CHECK(shell.session.settings().maxHeight == 360);  // after 1080 comes the lowest
    pressAnywhere(shell, "SponsorBlock");
    CHECK_FALSE(shell.session.settings().sponsorBlock);
    pressAnywhere(shell, "History on this console (without an account)");
    CHECK_FALSE(shell.session.settings().localHistory);
    CHECK_FALSE(shell.session.settings().setupDone);
    pressAnywhere(shell, "Finish");
    shell.frames(10);
    CHECK(shell.session.settings().setupDone);
    CHECK(shows(*shell.application, "Home"));
    const app::Settings saved = app::loadSettings(shell.dir.path + "/settings.json");
    CHECK(saved.setupDone);
    CHECK(saved.language == "fr");
    CHECK(saved.maxHeight == 360);
    CHECK_FALSE(saved.sponsorBlock);
}

TEST_CASE("first-launch setup: skipped at once; never asked of an install that already has its settings") {
    Shell shell;
    shell.application->replace(app::makeSetup(shell.session));
    shell.frames(10);
    pressAnywhere(shell, "Skip the setup");
    shell.frames(10);
    CHECK(shell.session.settings().setupDone);
    CHECK(shows(*shell.application, "Home"));
    CHECK(app::loadSettings(shell.dir.path + "/settings.json").setupDone);
    // a settings file written before the setup existed has no such key: taken as done
    test::ShellDir dir;
    {
        std::ofstream out(dir.path + "/settings.json");
        out << R"({"accent":"red","maxHeight":720})";
    }
    CHECK(app::loadSettings(dir.path + "/settings.json").setupDone);
    CHECK_FALSE(app::loadSettings(dir.path + "/none.json").setupDone);  // a new install
    // signed in already (a sign-in taken over from the previous app): the account page says so
    Shell in;
    signIn(in);
    in.application->replace(app::makeSetup(in.session));
    in.frames(10);
    pressAnywhere(in, "Continue");
    in.frames(5);
    CHECK(showsSomewhere(*in.application, "You are signed in."));
    CHECK(findPressable(in.application->root(), "Google account") == nullptr);
    CHECK(findPressable(in.application->root(), "Continue") != nullptr);
}

TEST_CASE("settings: the setup can be run again") {
    SettingsShell s;
    openSettingsPage(s.shell, "About");
    pressAnywhere(s.shell, "Run the setup again");
    s.shell.frames(10);
    CHECK(shows(*s.shell.application, "Welcome to Playtube"));
}

TEST_CASE("a dialog's two buttons sit side by side when they fit in the card, one under the other when they do not") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(5);
    shell.application->showModal(ui::makeDialog("Title", "Message", {{"Yes", [] {}}, {"No", [] {}}}));
    shell.frames(3);
    ui::View* yes = findPressable(shell.application->root(), "Yes");
    ui::View* no = findPressable(shell.application->root(), "No");
    REQUIRE(yes != nullptr);
    REQUIRE(no != nullptr);
    CHECK(yes->absoluteFrame().y == no->absoluteFrame().y);
    CHECK(no->absoluteFrame().x > yes->absoluteFrame().x);
    shell.application->closeModal();
    shell.frames(3);

    const std::string first = "Add these channels to my Google account now";
    const std::string second = "Keep them on this console only, not on the account";
    shell.application->showModal(ui::makeDialog("Title", "Message", {{first, [] {}}, {second, [] {}}}));
    shell.frames(3);
    ui::View* top = findPressable(shell.application->root(), first);
    ui::View* bottom = findPressable(shell.application->root(), second);
    REQUIRE(top != nullptr);
    REQUIRE(bottom != nullptr);
    const ui::Rect card = top->parent()->parent()->absoluteFrame();
    CHECK(bottom->absoluteFrame().y > top->absoluteFrame().y);
    CHECK(bottom->absoluteFrame().x == top->absoluteFrame().x);
    CHECK(bottom->absoluteFrame().x + bottom->absoluteFrame().width <= card.x + card.width);
}
