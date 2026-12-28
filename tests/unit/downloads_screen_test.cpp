#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app/shell/cards.hpp"
#include "app/shell/nav_bar.hpp"
#include "core/data_dir.hpp"
#include "app/shell/screens.hpp"
#include "support/files.hpp"
#include "support/shell_harness.hpp"
#include "ui/icon_button.hpp"
#include "ui/list.hpp"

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

// the downloads' pictures from the fake: the app asks YouTube's own address for them
void servePictures(Shell& shell) {
    shell.session.downloads().fetchImage = [&shell](const std::string& url, const core::CancelToken& cancel) {
        const std::string path = url.substr(url.find('/', std::string("https://").size()));
        return shell.session.fetchImage(shell.youtube.baseUrl() + "/img" + path, cancel);
    };
}

}  // namespace

TEST_CASE("downloads: Download in the player keeps the video, the tab lists it, and it plays from its files") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.setDownloadsFolder(shell.dir.path + "/downloads");
    servePictures(shell);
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
    CHECK(d->hasThumbnail);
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
    servePictures(shell);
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
    openSettingsPage(shell, "Playback");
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

namespace {

// four finished downloads: A and B in "Musique", D in "Cours", C in no group (D the newest)
void seedGroups(Shell& shell) {
    const std::string folder = shell.dir.path + "/downloads";
    std::filesystem::create_directories(folder);
    std::ofstream(folder + "/downloads.json")
        << R"({"version":1,"downloads":[)"
        << R"({"id":"aaaaaaaaaaa","title":"Alpha","channel":"Lofi Girl","state":"done","bytes":1048576,"added":1,"group":"Musique"},)"
        << R"({"id":"bbbbbbbbbbb","title":"Bravo","channel":"Lofi Girl","state":"done","bytes":2097152,"added":2,"group":"Musique"},)"
        << R"({"id":"ccccccccccc","title":"Charlie","channel":"Chaîne 2","state":"done","bytes":1048576,"added":3},)"
        << R"({"id":"ddddddddddd","title":"Delta","channel":"Chaîne 3","state":"done","bytes":1048576,"added":4,"group":"Cours"}]})";
    const std::pair<const char*, std::size_t> files[] = {
        {"aaaaaaaaaaa", 1048576}, {"bbbbbbbbbbb", 2097152}, {"ccccccccccc", 1048576}, {"ddddddddddd", 1048576}};
    for (const auto& file : files) {
        std::filesystem::create_directories(folder + "/" + file.first);
        std::ofstream(folder + "/" + file.first + "/video.mp4") << std::string(file.second, 'v');
    }
    shell.session.setDownloadsFolder(folder);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
    shell.frames(10);
}

// the card that shows `title`, focused
app::VideoCard* focusCard(Shell& shell, const std::string& title) {
    std::vector<app::VideoCard*> cards;
    findViews<app::VideoCard>(*shell.application->top(), cards);
    for (app::VideoCard* card : cards) {
        std::vector<std::string> all;
        texts(*card, all);
        for (const std::string& text : all) {
            if (text == title && shell.application->focus().focus(card)) {
                return card;
            }
        }
    }
    return nullptr;
}

// what the keyboard opened by the last press gets typed, then confirmed
void typeInEditor(Shell& shell, const std::string& text) {
    shell.frames(3);
    REQUIRE(shell.application->hasModal());
    Event event;
    event.type = Event::Type::Text;
    event.text = text;
    shell.application->handle(event);
    shell.press(Action::Confirm);
    shell.frames(5);
}

}  // namespace

TEST_CASE("downloads: the groups come first as cards; one opens on its videos, and Back returns to the tab") {
    Shell shell;
    seedGroups(shell);
    CHECK(shows(*shell.application, "Cours"));
    CHECK(shows(*shell.application, "Musique"));
    CHECK(shows(*shell.application, "2 videos · 3.0 MB"));
    CHECK(shows(*shell.application, "1 video · 1.0 MB"));
    CHECK(shows(*shell.application, "Charlie"));
    CHECK_FALSE(shows(*shell.application, "Alpha"));  // inside its group
    CHECK(showsSomewhere(*shell.application, "Downloads: 5.0 MB"));  // everything, the groups' videos too
    REQUIRE(focusCard(shell, "Musique") != nullptr);
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shows(*shell.application, "Group: Musique"));
    CHECK(shows(*shell.application, "2 videos · 3.0 MB"));
    CHECK(shows(*shell.application, "Alpha"));
    CHECK(shows(*shell.application, "Bravo"));
    CHECK_FALSE(shows(*shell.application, "Charlie"));
    REQUIRE(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
    shell.press(Action::Back);
    shell.frames(10);
    CHECK_FALSE(shows(*shell.application, "Group: Musique"));
    CHECK(shows(*shell.application, "Charlie"));
}

TEST_CASE("downloads: a video goes into a new group or one that exists, moves to another, comes out") {
    Shell shell;
    seedGroups(shell);
    app::Downloads& downloads = shell.session.downloads();
    REQUIRE(focusCard(shell, "Charlie") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    CHECK_FALSE(shows(*shell.application, "Remove from the group"));
    pressAnywhere(shell, "Add to a group");
    shell.frames(3);
    CHECK(shows(*shell.application, "Cours"));
    pressAnywhere(shell, "New group");
    typeInEditor(shell, "  Voyages ");
    CHECK(downloads.find("ccccccccccc")->group == "Voyages");
    shell.frames(40);
    CHECK(shows(*shell.application, "Voyages"));
    CHECK_FALSE(shows(*shell.application, "Charlie"));

    // inside a group: to another one, or out of it; the emptied group's screen closes
    REQUIRE(focusCard(shell, "Musique") != nullptr);
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(focusCard(shell, "Bravo") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    CHECK_FALSE(shows(*shell.application, "Add to a group"));
    pressAnywhere(shell, "Move to another group");
    shell.frames(3);
    CHECK_FALSE(findPressable(shell.application->root(), "Musique") != nullptr);  // not the one it is in
    pressAnywhere(shell, "Cours");
    shell.frames(5);
    CHECK(downloads.find("bbbbbbbbbbb")->group == "Cours");
    CHECK_FALSE(shows(*shell.application, "Bravo"));
    CHECK(shows(*shell.application, "Alpha"));
    REQUIRE(focusCard(shell, "Alpha") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressAnywhere(shell, "Remove from the group");
    shell.frames(10);
    CHECK(downloads.find("aaaaaaaaaaa")->group.empty());
    CHECK_FALSE(shows(*shell.application, "Group: Musique"));  // back on the tab
    CHECK(shows(*shell.application, "Alpha"));
    CHECK(shows(*shell.application, "Voyages"));
}

TEST_CASE("downloads: a group is renamed, not to another group's name; deleted, its videos stay") {
    Shell shell;
    seedGroups(shell);
    app::Downloads& downloads = shell.session.downloads();
    REQUIRE(downloads.setGroup("ccccccccccc", "Cour"));
    shell.frames(40);
    REQUIRE(focusCard(shell, "Cour") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressAnywhere(shell, "Rename");
    typeInEditor(shell, "s");  // "Cours": taken
    CHECK(downloads.find("ccccccccccc")->group == "Cour");
    REQUIRE(focusCard(shell, "Cour") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressAnywhere(shell, "Rename");
    typeInEditor(shell, " de piano");
    CHECK(downloads.find("ccccccccccc")->group == "Cour de piano");
    shell.frames(40);
    CHECK(shows(*shell.application, "Cour de piano"));

    REQUIRE(focusCard(shell, "Musique") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressAnywhere(shell, "Delete the group");
    shell.frames(3);
    CHECK(shows(*shell.application, "Its videos stay in the downloads."));
    pressAnywhere(shell, "Delete the group");
    shell.frames(10);
    CHECK(downloads.find("aaaaaaaaaaa").has_value());
    CHECK(downloads.find("aaaaaaaaaaa")->group.empty());
    CHECK(downloads.find("bbbbbbbbbbb")->group.empty());
    CHECK(shows(*shell.application, "Alpha"));
    CHECK(shows(*shell.application, "Bravo"));
    CHECK_FALSE(shows(*shell.application, "Musique"));
}

TEST_CASE("downloads: the search lists the downloads of every group whose title or channel holds the text") {
    Shell shell;
    seedGroups(shell);
    REQUIRE(focusCard(shell, "Charlie") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressInDialog(shell, "Search the downloads");
    typeInEditor(shell, "LOFI");
    CHECK(shows(*shell.application, "Results for “LOFI”"));
    CHECK(shows(*shell.application, "Alpha"));
    CHECK(shows(*shell.application, "Bravo"));
    CHECK_FALSE(shows(*shell.application, "Charlie"));
    CHECK_FALSE(shows(*shell.application, "Musique"));  // the videos, not their groups
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(shows(*shell.application, "Charlie"));

    // from a group's card too; nothing found: said
    REQUIRE(focusCard(shell, "Cours") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressInDialog(shell, "Search the downloads");
    typeInEditor(shell, "zzz");
    CHECK(shows(*shell.application, "Results for “zzz”"));
    CHECK(shows(*shell.application, "No download matches."));
    shell.frames(40);  // it stays, with nothing to show from the start
    CHECK(shows(*shell.application, "Results for “zzz”"));
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(shows(*shell.application, "Cours"));

    // the only result deleted: the results close, back on the tab
    REQUIRE(focusCard(shell, "Cours") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressInDialog(shell, "Search the downloads");
    typeInEditor(shell, "charlie");
    REQUIRE(focusCard(shell, "Charlie") != nullptr);
    shell.press(Action::Options);
    shell.frames(3);
    pressAnywhere(shell, "Delete");
    shell.frames(3);
    pressAnywhere(shell, "Delete");
    shell.frames(10);
    CHECK_FALSE(shell.session.downloads().find("ccccccccccc").has_value());
    CHECK_FALSE(shows(*shell.application, "Results for “charlie”"));
    CHECK(shows(*shell.application, "Cours"));
    CHECK_FALSE(shows(*shell.application, "Charlie"));
}

TEST_CASE("downloads: a Search button beside the storage line, up from the first row; none without downloads") {
    Shell shell;
    shell.session.setDownloadsFolder(shell.dir.path + "/empty");
    shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
    shell.frames(10);
    CHECK(findPressable(shell.application->root(), "Search the downloads") == nullptr);  // nothing to search

    seedGroups(shell);
    ui::View* button = findPressable(shell.application->root(), "Search the downloads");
    REQUIRE(button != nullptr);
    REQUIRE(focusCard(shell, "Cours") != nullptr);  // the first card
    shell.press(Action::Up);
    CHECK(shell.application->focus().focused() == button);
    shell.press(Action::Confirm);
    typeInEditor(shell, "lofi");
    CHECK(shows(*shell.application, "Results for “lofi”"));
    CHECK(shows(*shell.application, "Alpha"));
    CHECK(shows(*shell.application, "Bravo"));
    shell.press(Action::Back);
    shell.frames(10);
    CHECK(shows(*shell.application, "Charlie"));
}

TEST_CASE("downloads: while a download goes on, the tab bar keeps the focus it was given") {
    Shell shell;
    seedGroups(shell);
    auto* bar = findView<app::NavBar>(shell.application->root());
    REQUIRE(bar != nullptr);
    REQUIRE(shell.application->focus().focus(bar->currentTab()));
    for (int i = 0; i < 4; ++i) {  // the list changes as a download reports (its progress, its end)
        REQUIRE(shell.session.downloads().setGroup("ccccccccccc", i % 2 == 0 ? "Voyages" : ""));
        shell.frames(40);
        CHECK(shell.application->focus().focused() == bar->currentTab());
    }
}

namespace {

// a group "Serie" of three: One and Three finished, Two paused (Three the newest, so the page lists Three, Two, One)
void seedSerie(Shell& shell, bool finished = true) {
    const std::string folder = shell.dir.path + "/downloads";
    std::filesystem::create_directories(folder);
    const std::string state = finished ? "done" : "paused";
    std::ofstream(folder + "/downloads.json")
        << R"({"version":1,"downloads":[)"
        << R"({"id":"aaaaaaaaaaa","title":"Episode One","channel":"Cine","state":")" << state
        << R"(","bytes":1048576,"added":1,"group":"Serie"},)"
        << R"({"id":"bbbbbbbbbbb","title":"Episode Two","channel":"Cine","state":"paused","bytes":1048576,)"
        << R"("added":2,"group":"Serie"},)"
        << R"({"id":"ccccccccccc","title":"Episode Three","channel":"Cine","state":")" << state
        << R"(","bytes":1048576,"added":3,"group":"Serie"}]})";
    const std::string clip = readFixture("media/clip.mp4");
    for (const char* id : {"aaaaaaaaaaa", "bbbbbbbbbbb", "ccccccccccc"}) {
        std::filesystem::create_directories(folder + "/" + id);
        std::ofstream(folder + "/" + id + "/video.mp4", std::ios::binary) << clip;  // plays, whatever its size says
    }
    shell.session.setDownloadsFolder(folder);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
    shell.frames(10);
}

}  // namespace

TEST_CASE("downloads: a group's Play all plays its finished videos in the group's order, offline") {
    Shell shell;
    seedSerie(shell);
    REQUIRE(focusCard(shell, "Serie") != nullptr);
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shows(*shell.application, "Group: Serie"));
    auto* play = dynamic_cast<ui::Button*>(findPressable(shell.application->root(), "Play all"));
    REQUIRE(play != nullptr);
    CHECK(play->visible);
    const std::size_t asked = shell.youtube.requestsTo("/youtubei/v1/player").size();
    ui::Screen* page = shell.application->top();
    REQUIRE(shell.application->focus().focus(play));
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shell.application->top() != page);  // a player, over the group's page
    // the first of the group's order plays; the finished ones follow (cards under the bar), the paused one not
    REQUIRE(picture(shell));
    for (int i = 0; i < 3; ++i) {  // the timeline, the row, then the cards of what plays next
        shell.press(Action::Down);
        shell.frames(3);
    }
    CHECK(shows(*shell.application, "Episode Three"));
    CHECK(shows(*shell.application, "Episode One"));
    CHECK_FALSE(shows(*shell.application, "Episode Two"));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() == asked);  // offline: nothing asked of YouTube
}

TEST_CASE("downloads: a downloaded video that repeats is opened again from its files at its end, offline") {
    Shell shell;
    seedSerie(shell);
    shell.session.repeat = app::RepeatMode::Endless;
    app::openVideo(shell.session, "aaaaaaaaaaa");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);  // plays: a player waits on its first picture here
    std::vector<ui::IconButton*> icons;
    findViews<ui::IconButton>(*shell.application->top(), icons);
    REQUIRE_FALSE(icons.empty());
    REQUIRE(icons.front()->label() == "Pause");
    for (int i = 0; i < 900 && icons.front()->label() == "Pause"; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
        REQUIRE(picture(shell));
    }
    CHECK(icons.front()->label() == "Play");  // a new one
    CHECK(shell.application->depth() == 2);
    CHECK(shell.session.repeat == app::RepeatMode::Endless);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").empty());
}

TEST_CASE("downloads: a group with nothing finished has no Play all, until one finishes") {
    Shell shell;
    seedSerie(shell, false);
    REQUIRE(focusCard(shell, "Serie") != nullptr);
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shows(*shell.application, "Group: Serie"));
    CHECK(findPressable(shell.application->root(), "Play all") == nullptr);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    servePictures(shell);
    shell.session.downloads().resume("aaaaaaaaaaa");  // test mode: it runs to its end
    shell.frames(40);
    CHECK(findPressable(shell.application->root(), "Play all") != nullptr);
}

TEST_CASE("downloads: the Downloads tab itself has no Play all") {
    Shell shell;
    seedSerie(shell);
    CHECK(findPressable(shell.application->root(), "Play all") == nullptr);
}

TEST_CASE("downloads: Up from the group's first card reaches Play all, and Down returns to the grid") {
    Shell shell;
    seedSerie(shell);
    REQUIRE(focusCard(shell, "Serie") != nullptr);
    shell.press(Action::Confirm);
    shell.frames(10);
    auto* play = dynamic_cast<ui::Button*>(findPressable(shell.application->root(), "Play all"));
    REQUIRE(play != nullptr);
    CHECK(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);  // the videos first
    shell.press(Action::Up);
    shell.frames(3);
    CHECK(shell.application->focus().focused() == play);
    shell.press(Action::Down);
    shell.frames(3);
    CHECK(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
}

TEST_CASE("downloads: Play all going away with the focus on it leaves the focus on a visible view") {
    Shell shell;
    seedSerie(shell);
    REQUIRE(focusCard(shell, "Serie") != nullptr);
    shell.press(Action::Confirm);
    shell.frames(10);
    auto* play = dynamic_cast<ui::Button*>(findPressable(shell.application->root(), "Play all"));
    REQUIRE(play != nullptr);
    REQUIRE(shell.application->focus().focus(play));
    shell.session.downloads().remove("aaaaaaaaaaa");  // the finished ones go; the paused one stays
    shell.session.downloads().remove("ccccccccccc");
    shell.frames(40);
    REQUIRE(shows(*shell.application, "Group: Serie"));
    CHECK_FALSE(play->visible);
    ui::View* focused = shell.application->focus().focused();
    REQUIRE(focused != nullptr);
    CHECK(focused != play);
    CHECK(focused->visible);
    CHECK(dynamic_cast<app::VideoCard*>(focused) != nullptr);
}

namespace {

// a group "Mix" of four finished videos (the page lists Four, Three, Two, One), opened
void openMix(Shell& shell) {
    const std::string folder = shell.dir.path + "/downloads";
    std::filesystem::create_directories(folder);
    std::ofstream list(folder + "/downloads.json");
    list << R"({"version":1,"downloads":[)";
    const std::string clip = readFixture("media/clip.mp4");
    const char* titles[] = {"Mix One", "Mix Two", "Mix Three", "Mix Four"};
    for (int i = 0; i < 4; ++i) {
        const std::string id(11, static_cast<char>('a' + i));
        list << (i > 0 ? "," : "") << R"({"id":")" << id << R"(","title":")" << titles[i]
             << R"(","channel":"Cine","state":"done","bytes":1048576,"added":)" << i + 1 << R"(,"group":"Mix"})";
        std::filesystem::create_directories(folder + "/" + id);
        std::ofstream(folder + "/" + id + "/video.mp4", std::ios::binary) << clip;
    }
    list << "]}";
    list.close();
    shell.session.setDownloadsFolder(folder);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Downloads));
    shell.frames(10);
    REQUIRE(focusCard(shell, "Mix") != nullptr);
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(shows(*shell.application, "Group: Mix"));
}

ui::Button* buttonNamed(Shell& shell, const std::string& text) {
    return dynamic_cast<ui::Button*>(findPressable(shell.application->root(), text));
}

std::vector<youtube::Video> numbered(int count) {
    std::vector<youtube::Video> videos(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        videos[static_cast<std::size_t>(i)].id = std::to_string(i);
    }
    return videos;
}

std::vector<std::string> idsOf(const std::vector<youtube::Video>& videos) {
    std::vector<std::string> ids;
    for (const youtube::Video& video : videos) {
        ids.push_back(video.id);
    }
    return ids;
}

}  // namespace

TEST_CASE("shuffle: the same videos in another order, none lost or doubled, the order the generator's") {
    std::mt19937 random(7);
    std::mt19937 same(7);
    const std::vector<std::string> mixed = idsOf(app::shuffled(numbered(20), random));
    CHECK(mixed == idsOf(app::shuffled(numbered(20), same)));
    CHECK(mixed != idsOf(numbered(20)));
    const std::vector<std::string> given = idsOf(numbered(20));
    CHECK(std::is_permutation(mixed.begin(), mixed.end(), given.begin(), given.end()));
    CHECK(app::shuffled({}, random).empty());
}

TEST_CASE("downloads: a group's Shuffle plays its finished videos in a mixed order") {
    Shell shell;
    openMix(shell);
    std::vector<youtube::Video> listed = numbered(4);
    const char* titles[] = {"Mix Four", "Mix Three", "Mix Two", "Mix One"};
    for (std::size_t i = 0; i < 4; ++i) {
        listed[i].id = titles[i];
    }
    shell.session.random.seed(3);
    std::mt19937 copy = shell.session.random;
    const std::vector<std::string> expected = idsOf(app::shuffled(listed, copy));
    REQUIRE(expected != idsOf(listed));
    ui::Screen* page = shell.application->top();
    pressAnywhere(shell, "Shuffle");
    shell.frames(10);
    REQUIRE(shell.application->top() != page);
    REQUIRE(picture(shell));
    CHECK(shows(*shell.application, expected[0]));
    for (int i = 0; i < 3; ++i) {  // the timeline, the row, then the cards of what plays next
        shell.press(Action::Down);
        shell.frames(3);
    }
    std::vector<ui::VirtualList*> lists;
    findViews<ui::VirtualList>(*shell.application->top(), lists);
    std::vector<std::string> next;  // the row of cards under the player's icons
    for (ui::VirtualList* list : lists) {
        if (auto* source = dynamic_cast<app::VideosSource*>(list->source())) {
            for (const youtube::Video& video : source->videos()) {
                next.push_back(video.title);
            }
        }
    }
    REQUIRE(next.size() >= 3);  // the rest of the list first, then what YouTube relates to the video
    next.resize(3);
    CHECK(next == std::vector<std::string>(expected.begin() + 1, expected.end()));
}

TEST_CASE("downloads: Play all and Shuffle take the accent only with the focus, side by side over the videos") {
    Shell shell;
    openMix(shell);
    ui::Button* play = buttonNamed(shell, "Play all");
    ui::Button* shuffle = buttonNamed(shell, "Shuffle");
    REQUIRE(play != nullptr);
    REQUIRE(shuffle != nullptr);
    const auto plain = [](const ui::Button* b) { return sameColor(b->background, ui::theme().control); };
    CHECK(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);  // the videos first
    CHECK(plain(play));
    CHECK(plain(shuffle));
    shell.press(Action::Up);
    CHECK(shell.application->focus().focused() == play);
    CHECK(sameColor(play->background, ui::theme().controlFocused));
    shell.press(Action::Right);
    CHECK(shell.application->focus().focused() == shuffle);
    CHECK(plain(play));
    CHECK(sameColor(shuffle->background, ui::theme().controlFocused));
    for (int i = 0; i < 4; ++i) {  // the list changes as a download reports
        REQUIRE(shell.session.downloads().setGroup("aaaaaaaaaaa", i % 2 == 0 ? "Other" : "Mix"));
        shell.frames(40);
        CHECK(shell.application->focus().focused() == shuffle);
    }
}

TEST_CASE("downloads: Shuffle needs two finished videos; going away with the focus, the videos take it") {
    Shell shell;
    openMix(shell);
    ui::Button* shuffle = buttonNamed(shell, "Shuffle");
    REQUIRE(shuffle != nullptr);
    REQUIRE(shell.application->focus().focus(shuffle));
    for (const char* id : {"aaaaaaaaaaa", "bbbbbbbbbbb", "ccccccccccc"}) {
        shell.session.downloads().remove(id);
    }
    shell.frames(40);
    CHECK_FALSE(shuffle->visible);
    CHECK(buttonNamed(shell, "Play all") != nullptr);  // one is enough for it
    CHECK(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
}
