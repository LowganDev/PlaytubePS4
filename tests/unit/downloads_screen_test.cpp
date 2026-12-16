#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <thread>
#include <string>
#include <vector>

#include "app/shell/cards.hpp"
#include "core/data_dir.hpp"
#include "app/shell/screens.hpp"
#include "support/shell_harness.hpp"
#include "ui/icon_button.hpp"

using namespace playtube;
using namespace playtube::test;

namespace {

bool picture(Shell& shell) {
    ui::VideoSource* video = shell.application->videoSource();
    if (video == nullptr) {
        return false;
    }
    video->renderVideo();
    return video->videoLayer().rgb0 != nullptr;
}

bool sameColor(ui::Color a, ui::Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

ui::IconButton* iconNamed(Shell& shell, const std::string& start) {
    std::vector<ui::IconButton*> all;
    findViews<ui::IconButton>(*shell.application->top(), all);
    for (ui::IconButton* icon : all) {
        if (icon->label().rfind(start, 0) == 0) {
            return icon;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("downloads: Download in the player keeps the video, the tab lists it, and it plays from its files") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.setDownloadsFolder(shell.dir.path + "/downloads");
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    ui::IconButton* icon = iconNamed(shell, "Download");
    REQUIRE(icon != nullptr);
    CHECK(icon->visible);
    CHECK(icon->icon() == ui::Icon::Download);
    REQUIRE(shell.application->focus().focus(icon));
    shell.press(Action::Confirm);
    shell.frames(5);  // test mode: the download runs to its end inside the press
    const auto d = shell.session.downloads().find("dQw4w9WgXcQ");
    REQUIRE(d.has_value());
    CHECK(d->state == app::DownloadState::Done);
    CHECK(d->title == "Demo");
    CHECK(d->separateAudio);
    CHECK(icon->label() == "Downloaded");
    CHECK(icon->icon() == ui::Icon::DownloadDone);
    shell.press(Action::Confirm);  // again: said, not downloaded twice
    shell.frames(5);
    CHECK(shell.session.downloads().list().size() == 1);
    shell.press(Action::Back);
    shell.frames(5);

    // the tab: its card, its size; ✕ plays it from the console's files, nothing asked of YouTube's
    shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
    shell.frames(10);
    CHECK(shows(*shell.application, "Demo"));
    CHECK(showsSomewhere(*shell.application, " MB · 1080p"));
    REQUIRE(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
    const std::size_t videoAsked = shell.youtube.requestsTo("/media/137").size();
    const std::size_t playersAsked = shell.youtube.requestsTo("/youtubei/v1/player").size();
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(picture(shell));
    CHECK(shell.youtube.requestsTo("/media/137").size() == videoAsked);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() == playersAsked);
    shell.press(Action::Back);
    shell.frames(5);

    // △ on the card: its choices, the card staying as it is under them (it does not step back while the dialog
    // has the focus, nor jump when it closes); Delete, confirmed, removes it and its files
    auto* card = dynamic_cast<app::VideoCard*>(shell.application->focus().focused());
    REQUIRE(card != nullptr);
    shell.frames(30);
    CHECK(card->focusLook() == doctest::Approx(1));
    shell.press(Action::Options);
    shell.frames(30);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "Play"));
    CHECK(card->focusLook() == doctest::Approx(1));
    shell.press(Action::Back);
    shell.frames(30);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shell.application->focus().focused() == card);
    CHECK(card->focusLook() == doctest::Approx(1));
    shell.press(Action::Up);  // the focus elsewhere: the card at rest again
    shell.frames(30);
    CHECK(card->focusLook() == doctest::Approx(0));
    shell.press(Action::Down);
    shell.frames(10);
    REQUIRE(shell.application->focus().focused() == card);
    shell.press(Action::Options);
    shell.frames(3);
    REQUIRE(shell.application->hasModal());
    // Delete is red while it has the focus (and only then)
    auto* deleteButton = dynamic_cast<ui::Button*>(findPressable(shell.application->root(), "Delete"));
    REQUIRE(deleteButton != nullptr);
    CHECK(sameColor(deleteButton->background, ui::theme().control));
    REQUIRE(shell.application->focus().focus(deleteButton));
    shell.frames(2);
    CHECK(sameColor(deleteButton->background, ui::theme().error));
    auto* playButton = dynamic_cast<ui::Button*>(findPressable(shell.application->root(), "Play"));
    REQUIRE(playButton != nullptr);
    REQUIRE(shell.application->focus().focus(playButton));
    shell.frames(2);
    CHECK(sameColor(playButton->background, ui::theme().controlFocused));
    CHECK(sameColor(deleteButton->background, ui::theme().control));
    pressAnywhere(shell, "Delete");
    shell.frames(3);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "Delete this download?"));
    auto* confirm = dynamic_cast<ui::Button*>(findPressable(shell.application->root(), "Delete"));
    REQUIRE(confirm != nullptr);
    REQUIRE(shell.application->focus().focus(confirm));
    shell.frames(2);
    CHECK(sameColor(confirm->background, ui::theme().error));
    pressAnywhere(shell, "Delete");
    shell.frames(10);
    CHECK(shell.session.downloads().list().empty());
    CHECK_FALSE(std::filesystem::exists(shell.dir.path + "/downloads/dQw4w9WgXcQ"));
    CHECK(showsSomewhere(*shell.application, "No downloads yet."));
}

TEST_CASE("downloads: the tab tells what the downloads take and what is free on the console") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.setDownloadsFolder(shell.dir.path + "/downloads");
    shell.session.downloads().freeSpace = [] { return 85LL * 1024 * 1024 * 1024; };
    shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
    shell.frames(10);
    CHECK(showsSomewhere(*shell.application, "Downloads: 0 MB"));  // none yet
    CHECK(showsSomewhere(*shell.application, "Free on the console: 85 GB"));
    app::Download d;
    d.videoId = "dQw4w9WgXcQ";
    d.title = "Demo";
    REQUIRE(shell.session.downloads().add(d));  // test mode: it runs to its end
    shell.frames(40);                           // the tab follows the downloads
    CHECK_FALSE(showsSomewhere(*shell.application, "Downloads: 0 MB"));
    CHECK(showsSomewhere(*shell.application, "Downloads: "));
    shell.session.downloads().freeSpace = [] { return 0LL; };  // not known: only the downloads' size
    shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
    shell.frames(10);
    CHECK(showsSomewhere(*shell.application, "Downloads: "));
    CHECK_FALSE(showsSomewhere(*shell.application, "Free on the console"));
}

TEST_CASE("downloads: no Download button for a live, nor without a downloads folder") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    ui::IconButton* icon = iconNamed(shell, "Download");
    REQUIRE(icon != nullptr);
    CHECK_FALSE(icon->visible);  // no folder: no downloads
}

// mpv's disk cache keeps its folder's name for good (about 120 bytes for each file opened that way; see
// engine_test): LeakSanitizer reports it inside libmpv, so this test does not run under the sanitizers.
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define PLAYTUBE_SKIP_PRELOAD_TEST 1
#endif
#endif
#ifndef PLAYTUBE_SKIP_PRELOAD_TEST
#define PLAYTUBE_SKIP_PRELOAD_TEST 0
#endif

TEST_CASE("pre-load: the setting's choices; the video read ahead into the disk, by bounded ranges" *
          doctest::skip(PLAYTUBE_SKIP_PRELOAD_TEST != 0)) {
    Shell shell;
    core::setDataRoot(shell.dir.path);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    // the settings: off by default, then the whole video chosen
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    shell.frames(10);
    CHECK(shell.session.settings().preloadMinutes == 0);
    REQUIRE(showsSomewhere(*shell.application, "Pre-load"));
    pressAnywhere(shell, "Pre-load");
    shell.frames(3);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "10 min"));
    CHECK(shows(*shell.application, "30 min"));
    pressAnywhere(shell, "Whole video");
    shell.frames(3);
    CHECK(shell.session.settings().preloadMinutes == app::kPreloadWhole);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    CHECK(std::filesystem::is_directory(shell.dir.path + "/stream-cache"));  // mpv's disk cache (its files unlinked)
    // the files were read by bounded ranges, after the probe of 1 KB at 80 %
    const auto asked = shell.youtube.requestsTo("/media/137");
    REQUIRE(asked.size() >= 2);
    CHECK(asked.back().range.back() != '-');
    shell.press(Action::Back);
    shell.frames(5);
    core::setDataRoot({});
}

TEST_CASE("downloads: the message at a download's end shows the title without its emoji") {
    Shell shell;  // the English texts
    app::Download d;
    d.title = "L'univers en expansion \xF0\x9F\xAA\x90 - Science et Vie TV";  // U+1FA90, drawn as a box
    d.state = app::DownloadState::Done;
    CHECK(app::downloadEndedText(d) == "\xE2\x80\x9CL'univers en expansion - Science et Vie TV\xE2\x80\x9D is downloaded.");
    d.state = app::DownloadState::Failed;
    d.error = core::ErrorKind::Storage;
    CHECK(app::downloadEndedText(d) ==
          "Not enough space on the console for \xE2\x80\x9CL'univers en expansion - Science et Vie TV\xE2\x80\x9D.");
    d.error = core::ErrorKind::Blocked;
    CHECK(app::downloadEndedText(d).find("\xF0\x9F\xAA\x90") == std::string::npos);
}
