#include <fstream>
#include <doctest/doctest.h>

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "app/repeat.hpp"
#include "app/shell/description_panel.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/player_settings.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/segment_bar.hpp"
#include "app/shell/trickplay_preview.hpp"
#include "core/data_dir.hpp"
#include "platform/events.hpp"
#include "ui/list.hpp"
#include "support/shell_harness.hpp"
#include "ui/image_view.hpp"
#include "ui/video_source.hpp"

using namespace playtube;
using namespace playtube::test;

// mpv's disk cache under LeakSanitizer: as in downloads_screen_test
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define PLAYTUBE_SKIP_PRELOAD_TEST 1
#endif
#endif
#ifndef PLAYTUBE_SKIP_PRELOAD_TEST
#define PLAYTUBE_SKIP_PRELOAD_TEST 0
#endif

namespace {

// the player's picture, as the frame loop would ask for it
bool picture(Shell& shell) {
    ui::VideoSource* video = shell.application->videoSource();
    if (video == nullptr) {
        return false;
    }
    video->renderVideo();
    return video->videoLayer().rgb0 != nullptr;
}

// the player's round buttons on screen, left to right
std::vector<ui::IconButton*> rowIcons(Shell& shell) {
    std::vector<ui::IconButton*> all;
    findViews<ui::IconButton>(*shell.application->top(), all);
    std::vector<ui::IconButton*> shown;
    for (ui::IconButton* icon : all) {
        bool visible = true;
        for (const ui::View* view = icon; view != nullptr; view = view->parent()) {
            visible = visible && view->visible;
        }
        if (visible) {
            shown.push_back(icon);
        }
    }
    return shown;
}

std::vector<std::string> rowLabels(Shell& shell) {
    std::vector<std::string> labels;
    for (ui::IconButton* icon : rowIcons(shell)) {
        labels.push_back(icon->label());
    }
    return labels;
}

// the player's timeline when it has the focus, else null
app::SegmentBar* focusedTimeline(Shell& shell) {
    return dynamic_cast<app::SegmentBar*>(shell.application->focus().focused());
}

app::SegmentBar* timelineOf(Shell& shell) {
    std::vector<app::SegmentBar*> all;
    findViews<app::SegmentBar>(*shell.application->top(), all);
    return all.empty() ? nullptr : all.front();
}

double barPosition(Shell& shell) {
    app::SegmentBar* bar = timelineOf(shell);
    return bar != nullptr ? bar->position() : -1;
}

ui::IconButton* focusedIcon(Shell& shell) {
    return dynamic_cast<ui::IconButton*>(shell.application->focus().focused());
}

using Labels = std::vector<std::string>;
using Rows = std::vector<std::pair<std::string, std::string>>;

// the Paramètres panel's lines, top to bottom: each name and value
Rows settingRows(Shell& shell) {
    std::vector<app::PlayerSettingLine*> lines;
    findViews<app::PlayerSettingLine>(shell.application->root(), lines);
    Rows rows;
    for (const app::PlayerSettingLine* line : lines) {
        rows.emplace_back(line->title(), line->value());
    }
    return rows;
}

app::PlayerSettingLine* focusedLine(Shell& shell) {
    return dynamic_cast<app::PlayerSettingLine*>(shell.application->focus().focused());
}

// a modal closed with ◯ gives the focus back to the icon that opened it
void backToIcon(Shell& shell, const std::string& label) {
    shell.press(Action::Back);
    shell.frames(3);
    CHECK_FALSE(shell.application->hasModal());
    REQUIRE_MESSAGE(focusedIcon(shell) != nullptr, label);
    CHECK(focusedIcon(shell)->label() == label);
}

}  // namespace

TEST_CASE("player: the streams of the first client that answers, with its User-Agent, video and separate audio") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140, 18}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));  // somewhere to come back to
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    CHECK(picture(shell));
    CHECK(shows(*shell.application, "Demo"));         // the title from the player reply
    CHECK(showsSomewhere(*shell.application, "Lofi Girl"));  // the channel from the video page
    const auto video = shell.youtube.requestsTo("/media/137");
    const auto audio = shell.youtube.requestsTo("/media/140");
    REQUIRE(video.size() >= 2);  // the probe, then the player
    REQUIRE(audio.size() >= 2);  // the separate audio too: probed, then played
    CHECK(audio.back().range != audio.front().range);
    CHECK(video.back().userAgent.find("Safari") != std::string::npos);
    CHECK(audio.back().userAgent == video.back().userAgent);
    for (const auto* files : {&video, &audio}) {  // Pre-load is off, and no request goes on to the file's end
        for (const auto& request : *files) {
            REQUIRE(request.range.rfind("bytes=", 0) == 0);
            CHECK(request.range.back() != '-');
        }
    }
    shell.press(Action::Back);
    CHECK(shell.application->videoSource() == nullptr);  // the engine released with the screen
}

TEST_CASE("player: a connection blocked by YouTube's bot check says so, with Retry and Back") {
    Shell shell;
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "YouTube is blocking your connection for now."));
    CHECK_FALSE(shows(*shell.application, "YouTube refused this video"));
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    pressAnywhere(shell, "Try again");
    shell.frames(10);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(picture(shell));
}

TEST_CASE("player: an age-restricted video says so in Playtube's words, asks no other client, and only goes back") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(10);
    shell.youtube.setPlayer("VISIONOS", R"({"playabilityStatus":{"status":"LOGIN_REQUIRED",
        "reason":"Sign in to confirm your age","desktopLegacyAgeGateReason":1}})");
    const std::size_t before = shell.youtube.requestsTo("/youtubei/v1/player").size();
    youtube::Video card;  // what pressing its card does without an account
    card.id = "HtVdAasjOgU";
    card.title = "A video";
    shell.session.rememberWatched(card);
    REQUIRE(shell.session.library().watched().size() == 1);
    app::openVideo(shell.session, "HtVdAasjOgU");
    shell.frames(10);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "This video is age-restricted."));
    CHECK(shell.session.library().watched().empty());  // not watched: not in the console's history
    CHECK_FALSE(showsSomewhere(*shell.application, "Sign in to confirm your age"));
    CHECK(findPressable(shell.application->root(), "Try again") == nullptr);
    std::size_t asked = 0;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/player")) {
        asked += request.clientName == "VISIONOS" || request.clientName == "ANDROID_VR" || request.clientName == "IOS" ||
                 request.clientName == "ANDROID";
    }
    CHECK(asked - before <= 1);  // the first client's answer is enough
    pressAnywhere(shell, "Back");
    shell.frames(10);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shows(*shell.application, "Home"));
}

TEST_CASE("player: a refused video says YouTube refused it and why, with Retry and Back") {
    Shell shell;
    for (const char* name : {"VISIONOS", "ANDROID_VR", "IOS", "ANDROID"}) {
        shell.youtube.setPlayer(name, R"({"playabilityStatus":{"status":"ERROR","reason":"Video unavailable"}})");
    }
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "YouTube refused this video: Video unavailable"));
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    pressAnywhere(shell, "Try again");
    shell.frames(10);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(picture(shell));
}

TEST_CASE("player: ↓ puts the focus on Play/Pause, → moves along the row, ◯ leaves it and ← / → seek again") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK(focusedIcon(shell) == nullptr);  // the bar shows, the row waits
    shell.press(Action::Down);  // the timeline first (1.7), then the row
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Play");  // paused on its first picture in tests
    shell.press(Action::Right);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Repeat");
    shell.press(Action::Right);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Comments");
    shell.press(Action::Right);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Description");
    shell.press(Action::Right);
    shell.press(Action::Right);
    shell.press(Action::Right);
    shell.press(Action::Right);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Settings");
    shell.press(Action::Right);  // the last one: it stays there
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Settings");
    shell.press(Action::Back);  // leaves the row, not the player
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Right);  // seeks again, 2 s a press: to the clip's last second
    shell.press(Action::Right);
    CHECK(shows(*shell.application, "0:03"));
    shell.press(Action::Left);
    shell.press(Action::Left);
    CHECK(shows(*shell.application, "0:00"));
    CHECK(focusedIcon(shell) == nullptr);
    // ✕ on Play plays: the icon and its name become Pause, and back
    shell.press(Action::Down);  // the timeline, then the row
    shell.press(Action::Down);
    shell.press(Action::Confirm);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Pause");
    CHECK(focusedIcon(shell)->icon() == ui::Icon::Pause);
    shell.press(Action::Confirm);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Play");
    CHECK(focusedIcon(shell)->icon() == ui::Icon::Play);
    shell.press(Action::Back);
    shell.press(Action::Back);
    CHECK(shell.application->videoSource() == nullptr);
}

TEST_CASE("player: \xE2\x86\x93 from the row opens the suggestions; \xE2\x86\x91 and \xE2\x97\x8B go back to the row; a card plays its video") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK_FALSE(shows(*shell.application, "Suggestions"));
    shell.press(Action::Down);  // the timeline first (1.7), then the row
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    shell.press(Action::Down);  // from the row: the related videos, the focus on the first
    shell.frames(3);
    auto* first = dynamic_cast<app::VideoCard*>(shell.application->focus().focused());
    REQUIRE(first != nullptr);
    CHECK(shows(*shell.application, "Suggestions"));
    shell.press(Action::Right);
    shell.frames(3);
    auto* second = dynamic_cast<app::VideoCard*>(shell.application->focus().focused());
    REQUIRE(second != nullptr);
    CHECK(second != first);
    shell.press(Action::Down);  // nothing under them
    CHECK(shell.application->focus().focused() == second);
    shell.press(Action::Up);
    shell.frames(3);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK_FALSE(shows(*shell.application, "Suggestions"));
    shell.press(Action::Down);
    shell.frames(3);
    REQUIRE(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
    shell.press(Action::Back);  // to the row, not out of the player
    shell.frames(3);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(shell.application->videoSource() != nullptr);
    // \u25B3 on a card queues it, and the row gets its Queue icon
    shell.press(Action::Down);
    shell.frames(3);
    shell.press(Action::Options);  // the first card (the fake's second is a live, which cannot be queued)
    CHECK(shell.session.watchQueue().size() == 1);
    picture(shell);  // a frame of the player
    shell.press(Action::Up);
    shell.frames(3);
    CHECK(findPressable(shell.application->root(), "Queue (1)") != nullptr);
    shell.session.watchQueue().clear();
    // a card: its video in place of this one
    shell.press(Action::Down);
    shell.frames(3);
    const std::size_t asked = shell.youtube.requestsTo("/youtubei/v1/player").size();
    shell.press(Action::Confirm);
    shell.frames(10);
    const auto requests = shell.youtube.requestsTo("/youtubei/v1/player");
    REQUIRE(requests.size() > asked);
    CHECK(requests.back().body.find("dQw4w9WgXcQ") == std::string::npos);
    CHECK(shell.application->depth() == 2);  // replaced, not stacked
}

TEST_CASE("player: Description opens the video's text in a panel; \xE2\x97\x8B goes back to its icon") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    pressAnywhere(shell, "Description");
    shell.frames(3);
    REQUIRE(shell.application->hasModal());
    CHECK(showsSomewhere(*shell.application, "A demo clip."));
    CHECK(showsSomewhere(*shell.application, "Second part."));
    CHECK(shell.application->videoSource() != nullptr);  // the video plays on
    backToIcon(shell, "Description");
}

TEST_CASE("description: cut in pieces of a few lines at line ends; blank lines between pieces dropped") {
    using Pieces = std::vector<std::string>;
    CHECK(app::descriptionPieces("", 3, 100).empty());
    CHECK(app::descriptionPieces("\n\n", 3, 100).empty());
    CHECK(app::descriptionPieces("one", 3, 100) == Pieces{"one"});
    CHECK(app::descriptionPieces("a\nb\nc\nd", 3, 100) == Pieces{"a\nb\nc", "d"});
    CHECK(app::descriptionPieces("a\nb\nc\n\n\nd\r\ne", 3, 100) == Pieces{"a\nb\nc", "d\ne"});
    CHECK(app::descriptionPieces("a\n\nb", 3, 100) == Pieces{"a\n\nb"});  // a blank line inside a piece stays
    CHECK(app::descriptionPieces("aaaa\nbbbb\ncc", 3, 9) == Pieces{"aaaa\nbbbb", "cc"});  // 9 bytes fit
    CHECK(app::descriptionPieces(std::string(50, 'x'), 3, 10) == Pieces{std::string(50, 'x')});  // one long line
}

TEST_CASE("player: the speed and the subtitles last chosen stay for the next videos, and across a restart") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    std::string reply = shell.youtube.playerReply({137, 140});
    reply.insert(reply.size() - 1, R"(,"captions":{"playerCaptionsTracklistRenderer":{"captionTracks":[{"baseUrl":")" +
                                       shell.youtube.baseUrl() +
                                       R"(/captions?lang=en","languageCode":"en-GB","name":{"simpleText":"English"}}]}})");
    shell.youtube.setPlayer("VISIONOS", reply);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);
    pressAnywhere(shell, "Settings");
    pressAnywhere(shell, "Speed");
    pressAnywhere(shell, "0.75\xC3\x97");
    shell.frames(3);
    CHECK(shell.session.settings().speedPercent == 75);
    shell.press(Action::Back);
    shell.frames(3);
    pressAnywhere(shell, "Subtitles");
    pressAnywhere(shell, "English");
    shell.frames(3);
    CHECK(shell.session.settings().captionLanguage == "en-GB");
    // another video: both are there without asking
    app::openVideo(shell.session, "YIKgZVcUOhY");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);
    pressAnywhere(shell, "Settings");
    bool kept = false;
    for (const auto& row : settingRows(shell)) {
        kept = kept || (row.first == "Speed" && row.second == "0.75\xC3\x97");
    }
    CHECK(kept);
    shell.press(Action::Back);
    shell.frames(3);
    pressAnywhere(shell, "Subtitles");
    REQUIRE(shell.application->hasModal());
    auto* chosen = dynamic_cast<ui::Button*>(shell.application->focus().focused());
    std::vector<std::string> labels;
    if (shell.application->focus().focused() != nullptr) {
        texts(*shell.application->focus().focused(), labels);
    }
    REQUIRE_FALSE(labels.empty());
    CHECK(labels.front() == "English");  // the chooser opens on the kept language
    (void)chosen;
    // kept in the file, and read back; a speed the player does not offer or a strange tag is not
    const app::Settings saved = app::loadSettings(shell.dir.path + "/settings.json");
    CHECK(saved.speedPercent == 75);
    CHECK(saved.captionLanguage == "en-GB");
    test::ShellDir dir;
    {
        std::ofstream out(dir.path + "/settings.json");
        out << R"({"speedPercent":333,"captionLanguage":"<script>"})";
    }
    CHECK(app::loadSettings(dir.path + "/settings.json").speedPercent == 100);
    CHECK(app::loadSettings(dir.path + "/settings.json").captionLanguage.empty());
}

TEST_CASE("player: Settings opens its panel, the values shown; \xE2\x97\x8B goes back to the Settings icon") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);  // the timeline first (1.7), then the row
    shell.press(Action::Down);
    for (int i = 0; i < 6; ++i) {
        shell.press(Action::Right);
    }
    REQUIRE(focusedIcon(shell) != nullptr);
    REQUIRE(focusedIcon(shell)->label() == "Settings");
    shell.press(Action::Confirm);
    shell.frames(3);
    REQUIRE(shell.application->hasModal());
    // one track of audio: no audio line
    CHECK(settingRows(shell) ==
          Rows{{"Quality", "1080p"}, {"Speed", "Normal"}, {"Volume", "100 %"}, {"Picture", "Whole picture"}});
    REQUIRE(focusedLine(shell) != nullptr);
    CHECK(focusedLine(shell)->title() == "Quality");
    CHECK(shows(*shell.application, "Settings"));  // the panel's title
    CHECK_FALSE(shows(*shell.application, "Demo"));  // the picture alone behind it: the bar hidden
    backToIcon(shell, "Settings");
    CHECK(shows(*shell.application, "Demo"));  // the bar again, with the focus on its icon
    CHECK(shell.application->videoSource() != nullptr);  // the video is still there
    shell.press(Action::Back);  // leaves the row
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
}

TEST_CASE("player: a line of the settings opens its chooser; the panel comes back on that line, its value changed") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);
    pressAnywhere(shell, "Settings");
    REQUIRE(shell.application->hasModal());
    const auto choose = [&](const std::string& line, const std::string& choice) {
        INFO(line);
        pressAnywhere(shell, line);
        REQUIRE(shell.application->hasModal());
        REQUIRE(focusedLine(shell) == nullptr);  // its chooser over the panel
        pressAnywhere(shell, choice);
        REQUIRE(shell.application->hasModal());  // the panel again
        REQUIRE(focusedLine(shell) != nullptr);
        CHECK(focusedLine(shell)->title() == line);
        CHECK(focusedLine(shell)->value() == choice);
    };
    choose("Speed", "1.5\xC3\x97");
    choose("Volume", "50 %");
    choose("Picture", "Whole picture \xC2\xB7 90 %");
    choose("Quality", "720p");
    CHECK(settingRows(shell) == Rows{{"Quality", "720p"},
                                     {"Speed", "1.5\xC3\x97"},
                                     {"Volume", "50 %"},
                                     {"Picture", "Whole picture \xC2\xB7 90 %"}});
    shell.press(Action::Back);
    shell.frames(3);
    CHECK_FALSE(shell.application->hasModal());
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Settings");
    pressAnywhere(shell, "Settings");  // opened again: the values kept
    CHECK(settingRows(shell) == Rows{{"Quality", "720p"},
                                     {"Speed", "1.5\xC3\x97"},
                                     {"Volume", "50 %"},
                                     {"Picture", "Whole picture \xC2\xB7 90 %"}});
    shell.press(Action::Back);
}

TEST_CASE("player: the speed chooser lists the speeds as the panel writes them, in French too") {
    Shell shell;
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "fr");
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);
    pressAnywhere(shell, "Param\xC3\xA8tres");
    REQUIRE(shell.application->hasModal());
    pressAnywhere(shell, "Vitesse");
    REQUIRE(shell.application->hasModal());
    pressAnywhere(shell, "Normale");  // 1x as "Normale", not "1×"
    pressAnywhere(shell, "Vitesse");
    pressAnywhere(shell, "1,5\xC3\x97");
    bool shown = false;
    for (const auto& row : settingRows(shell)) {
        shown = shown || (row.first == "Vitesse" && row.second == "1,5\xC3\x97");
    }
    CHECK(shown);
    shell.press(Action::Back);
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
}

TEST_CASE("player: the panel's slot is cleared when the panel is destroyed") {
    auto slot = std::make_shared<app::PlayerSettings*>(nullptr);
    {
        auto panel = app::makePlayerSettings({});
        panel->trackIn(slot);
        CHECK(*slot == panel.get());
    }
    CHECK(*slot == nullptr);
    auto panel = app::makePlayerSettings({});
    panel->trackIn(nullptr);  // no slot: nothing to point at, nothing to clear later
}

TEST_CASE("player: the progress bar's head moves by whole pixels (the bar is drawn again only then)") {
    // a 15 minute video on a 1728 px bar: about two pixels a second
    CHECK(app::progressPixel(0, 900, 1728) == 0);
    CHECK(app::progressPixel(450, 900, 1728) == 864);
    CHECK(app::progressPixel(900, 900, 1728) == 1728);
    CHECK(app::progressPixel(450.0, 900, 1728) == app::progressPixel(450.03, 900, 1728));  // the next frame
    CHECK(app::progressPixel(450.0, 900, 1728) != app::progressPixel(451.0, 900, 1728));   // a second later
    CHECK(app::progressPixel(1000, 900, 1728) == 1728);  // past the end
    CHECK(app::progressPixel(-5, 900, 1728) == 0);
    CHECK(app::progressPixel(10, 0, 1728) == -1);  // no duration yet
    CHECK(app::progressPixel(10, 900, 0) == -1);   // not laid out yet
}

TEST_CASE("compact counts as YouTube writes them, in the language's units") {
    const std::string dir = std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n";
    ui::translator().load(dir, "fr");
    CHECK(app::compactCount(290) == "290");
    CHECK(app::compactCount(5234) == "5,2\xC2\xA0k");
    CHECK(app::compactCount(1000) == "1\xC2\xA0k");
    CHECK(app::compactCount(52340) == "52\xC2\xA0k");
    CHECK(app::compactCount(19500302) == "19\xC2\xA0M");
    CHECK(app::compactCount(1950000000) == "1,9\xC2\xA0Md");
    ui::translator().load(dir, "ja");
    CHECK(app::compactCount(5200) == "5200");
    CHECK(app::compactCount(12345) == "1.2\xE4\xB8\x87");      // 1.2万
    CHECK(app::compactCount(19500302) == "1950\xE4\xB8\x87");  // 1950万
    ui::translator().load(dir, "en");
    CHECK(app::compactCount(999) == "999");
    CHECK(app::compactCount(5234) == "5.2K");
    CHECK(app::compactCount(999999) == "999K");
    CHECK(app::compactCount(521783) == "521K");
    CHECK(app::compactCount(-3) == "0");
    CHECK(app::speedText(1) == "Normal");
    CHECK(app::speedText(1.5) == "1.5\xC3\x97");
    ui::translator().load(dir, "fr");
    CHECK(app::speedText(1) == "Normale");
    CHECK(app::speedText(0.75) == "0,75\xC3\x97");
    ui::translator().load(dir, "en");
}

TEST_CASE("player: Shorts keep ↑ / ↓ for the next Short; △ reaches the row") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    youtube::Video only;
    only.id = "dQw4w9WgXcQ";
    only.isShort = true;
    app::openShorts(shell.session, std::make_shared<const std::vector<youtube::Video>>(1, only), 0);
    shell.frames(10);
    shell.press(Action::Up);  // no Short before it: nothing changes, the row stays unfocused
    CHECK(focusedIcon(shell) == nullptr);
    shell.press(Action::Options);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Play");
    shell.press(Action::Back);
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Menu);  // the OPTIONS button does as △: the row, then back to the video
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Play");
    shell.press(Action::Menu);
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
}

TEST_CASE("player: OPTIONS puts the focus on the row and takes it back, as △ does") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Menu);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Play");
    shell.press(Action::Right);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Repeat");
    shell.press(Action::Menu);  // leaves the row, not the player
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Options);
    REQUIRE(focusedIcon(shell) != nullptr);
    shell.press(Action::Menu);
    CHECK(focusedIcon(shell) == nullptr);
    shell.press(Action::Back);
    CHECK(shell.application->videoSource() == nullptr);
}

TEST_CASE("player: \xE2\x97\x8B or \xE2\x86\x91 on the row hides the bar at once, without leaving the video") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);  // the timeline
    shell.press(Action::Down);  // the row
    shell.press(Action::Confirm);  // Play: the bar would hide by itself only after its delay
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(shows(*shell.application, "Demo"));
    shell.press(Action::Back);
    picture(shell);
    CHECK(focusedIcon(shell) == nullptr);
    CHECK_FALSE(shows(*shell.application, "Demo"));  // hidden now, not 4 s later
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Down);  // the timeline, then the row again
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(shows(*shell.application, "Demo"));
    shell.press(Action::Up);  // one level up: the timeline (1.7), then everything hides
    CHECK(focusedTimeline(shell) != nullptr);
    shell.press(Action::Up);
    picture(shell);
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(focusedTimeline(shell) == nullptr);
    CHECK_FALSE(shows(*shell.application, "Demo"));
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Back);  // on the video: it leaves
    CHECK(shell.application->videoSource() == nullptr);
}

TEST_CASE("player: no white frame grows around the video when it opens, nor when the bar is hidden") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    shell.frames(5);
    app::openVideo(shell.session, "dQw4w9WgXcQ");  // from a settings row, which had the frame
    for (int i = 0; i < 20; ++i) {
        shell.frames(1);
        CHECK_FALSE(shell.application->focusRingShown());
    }
    REQUIRE(picture(shell));
    shell.press(Action::Down);  // the timeline first (1.7), then the row
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    shell.press(Action::Back);  // the bar hides: the focus is on the video itself
    for (int i = 0; i < 20; ++i) {
        shell.frames(1);
        CHECK_FALSE(shell.application->focusRingShown());
    }
}

TEST_CASE("player: paused, the bar stays past its delay while the row has the focus; playing, it hides") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);  // the timeline first (1.7), then the row
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    REQUIRE(focusedIcon(shell)->label() == "Play");
    shell.frames(300);  // 5 s on the frame clock, more than the bar's 4 s
    picture(shell);     // a frame of the player: where the bar would hide
    CHECK(shows(*shell.application, "Demo"));
    REQUIRE(focusedIcon(shell) != nullptr);
    shell.press(Action::Confirm);  // Play: after its delay the bar hides, the focus on the video
    shell.frames(300);
    picture(shell);
    CHECK_FALSE(shows(*shell.application, "Demo"));
    CHECK(focusedIcon(shell) == nullptr);
    shell.press(Action::Back);
}

// a player whose video plays, the row's Pause icon focused
void playFromRow(Shell& shell) {
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);  // the timeline first (1.7), then the row
    shell.press(Action::Down);
    shell.press(Action::Confirm);  // Play: it plays
    REQUIRE(focusedIcon(shell) != nullptr);
    REQUIRE(focusedIcon(shell)->label() == "Pause");
}

TEST_CASE("player: with the timeline selected, the bar hides after 4 s without a press while the video plays") {
    Shell shell;
    playFromRow(shell);
    shell.press(Action::Up);
    REQUIRE(focusedTimeline(shell) != nullptr);
    shell.frames(260);
    picture(shell);
    CHECK_FALSE(shows(*shell.application, "Demo"));
    CHECK(focusedTimeline(shell) == nullptr);
    CHECK(focusedIcon(shell) == nullptr);
    shell.press(Action::Back);
}

TEST_CASE("player: with an icon selected, the bar hides after 4 s too") {
    Shell shell;
    playFromRow(shell);
    shell.frames(260);
    picture(shell);
    CHECK_FALSE(shows(*shell.application, "Demo"));
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Down);  // any button brings it back
    CHECK(shows(*shell.application, "Demo"));
    shell.press(Action::Back);
}

TEST_CASE("player: with the suggestions open, the bar stays") {
    Shell shell;
    playFromRow(shell);
    shell.press(Action::Down);
    shell.frames(3);
    REQUIRE(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
    shell.frames(400);
    picture(shell);
    CHECK(shows(*shell.application, "Demo"));
    CHECK(shows(*shell.application, "Suggestions"));
    CHECK(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
}

TEST_CASE("player: paused with the timeline selected, the bar stays") {
    Shell shell;
    playFromRow(shell);
    shell.press(Action::Confirm);  // Pause
    shell.press(Action::Up);
    REQUIRE(focusedTimeline(shell) != nullptr);
    shell.frames(400);
    picture(shell);
    CHECK(shows(*shell.application, "Demo"));
    CHECK(focusedTimeline(shell) != nullptr);
}

TEST_CASE("player: with the next video's card shown and the row focused, ◯ cancels the card first") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    youtube::Video queued;  // queued: the card shows near the end of even a short clip
    queued.id = "jICmkF585LA";
    queued.title = "Queued";
    shell.session.watchQueue().push_back(queued);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    picture(shell);
    REQUIRE(shows(*shell.application, "Up next"));
    shell.press(Action::Down);  // the timeline first (1.7), then the row
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    shell.press(Action::Back);  // the card first
    CHECK_FALSE(shows(*shell.application, "Up next"));
    REQUIRE(focusedIcon(shell) != nullptr);  // the row keeps the focus
    CHECK(focusedIcon(shell)->label() == "Play");
    shell.press(Action::Back);  // then the row
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Back);  // then the player
    CHECK(shell.application->videoSource() == nullptr);
}

TEST_CASE("player: saving to watch later or a playlist from the row, signed in") {
    Shell shell;
    signIn(shell);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    shell.press(Action::Up);
    pressAnywhere(shell, "Save");
    shell.frames(3);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "Save to\xE2\x80\xA6"));
    pressAnywhere(shell, "Playlist 2");
    shell.frames(3);
    const auto saved = shell.youtube.requestsTo("/youtubei/v1/browse/edit_playlist");
    REQUIRE(saved.size() == 1);
    CHECK(saved[0].body.find(R"("playlistId":"PLdemo02xxxxxxxxxxxxxxxxxxxxxxxxxx")") != std::string::npos);
    CHECK(saved[0].body.find(R"("addedVideoId":"dQw4w9WgXcQ")") != std::string::npos);
    REQUIRE(focusedIcon(shell) != nullptr);  // back on the icon
    CHECK(focusedIcon(shell)->label() == "Save");
    pressAnywhere(shell, "Save");
    shell.frames(3);
    pressAnywhere(shell, "\xC3\x80 regarder plus tard");
    shell.frames(3);
    const auto later = shell.youtube.requestsTo("/youtubei/v1/browse/edit_playlist");
    REQUIRE(later.size() == 2);
    CHECK(later[1].body.find(R"("playlistId":"WL")") != std::string::npos);
}

TEST_CASE("player: rating from the row, pressing the active one takes it back; subscribing to the channel") {
    Shell shell;
    signIn(shell);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    shell.press(Action::Up);
    const std::string like = "Like \xC2\xB7 19\xC2\xA0M";  // with the likes YouTube counts
    pressAnywhere(shell, like);
    shell.frames(3);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/like/like").size() == 1);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->icon() == ui::Icon::LikeFilled);  // the active rating, filled
    pressAnywhere(shell, like);
    shell.frames(3);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/like/removelike").size() == 1);
    pressAnywhere(shell, "Dislike \xC2\xB7 521K");  // with Return YouTube Dislike's count
    shell.frames(3);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/like/dislike").size() == 1);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->icon() == ui::Icon::DislikeFilled);
    pressAnywhere(shell, "Subscribe");
    shell.frames(3);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->icon() == ui::Icon::BellTicked);
    const auto subscribed = shell.youtube.requestsTo("/youtubei/v1/subscription/subscribe");
    REQUIRE(subscribed.size() == 1);
    CHECK(subscribed[0].body.find(R"("channelIds":["UCSJ4gkVC6NrvII8umztf0Ow"])") != std::string::npos);
    pressAnywhere(shell, "Subscribed");
    shell.frames(3);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/subscription/unsubscribe").size() == 1);
}

TEST_CASE("player: signed out, the row has Play, Comments, Subscribe (on the console), Channel and Settings; the votes in the channel line") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    std::string reply = shell.youtube.playerReply({137, 140});
    SUBCASE("without captions") {
        shell.youtube.setPlayer("VISIONOS", reply);
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        REQUIRE(picture(shell));
        CHECK(rowLabels(shell) ==
              Labels{"Play", "Repeat", "Comments", "Description", "Subscribe", "Channel", "Settings"});
        CHECK(shows(*shell.application, "Lofi Girl \xC2\xB7 19M likes \xC2\xB7 521K dislikes"));
        CHECK(findPressable(shell.application->root(), "Like") == nullptr);
        CHECK(findPressable(shell.application->root(), "Save") == nullptr);
        // without an account the bell follows the channel on the console, and nothing is sent
        pressAnywhere(shell, "Subscribe");
        CHECK(shell.session.library().follows("UCSJ4gkVC6NrvII8umztf0Ow"));
        CHECK(rowLabels(shell) ==
              Labels{"Play", "Repeat", "Comments", "Description", "Subscribed", "Channel", "Settings"});
        CHECK(shell.youtube.requestsTo("/youtubei/v1/subscription/subscribe").empty());
        REQUIRE(shell.session.library().watched().size() == 1);  // and the video is in the console's history
        CHECK(shell.session.library().watched()[0].video.id == "dQw4w9WgXcQ");
        CHECK(shell.session.library().watched()[0].video.channelName == "Lofi Girl");
    }
    SUBCASE("with captions: Subtitles before Settings") {
        reply.insert(reply.size() - 1, R"(,"captions":{"playerCaptionsTracklistRenderer":{"captionTracks":[{"baseUrl":")" +
                                           shell.youtube.baseUrl() +
                                           R"(/captions?lang=en","languageCode":"en","name":{"simpleText":"English"}}]}})");
        shell.youtube.setPlayer("VISIONOS", reply);
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        REQUIRE(picture(shell));
        CHECK(rowLabels(shell) ==
              Labels{"Play", "Repeat", "Comments", "Description", "Subscribe", "Channel", "Subtitles", "Settings"});
        shell.press(Action::Down);
        pressAnywhere(shell, "Subtitles");
        REQUIRE(shell.application->hasModal());
        CHECK_FALSE(shows(*shell.application, "Demo"));  // the bar hidden behind the chooser
        backToIcon(shell, "Subtitles");
        CHECK(shows(*shell.application, "Demo"));
    }
}

TEST_CASE("player: signed in, Like, Dislike, Save and Subscribe join the row, with the counts in their names") {
    Shell shell;
    signIn(shell);
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK(rowLabels(shell) == Labels{"Play", "Repeat", "Like \xC2\xB7 19\xC2\xA0M", "Dislike \xC2\xB7 521K", "Comments",
                                     "Description", "Save", "Subscribe", "Channel", "Settings"});
    CHECK(shows(*shell.application, "Lofi Girl"));  // the counts are on the buttons
}

TEST_CASE("player: From the start after Play when resumed; the queue before Channel; a live's chat before Comments") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    SUBCASE("resumed") {
        shell.session.progress().set("dQw4w9WgXcQ", 125, 600, 2);
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        CHECK(rowLabels(shell) == Labels{"Play", "From the start", "Repeat", "Comments", "Description", "Subscribe",
                                         "Channel", "Settings"});
    }
    SUBCASE("a queue") {
        youtube::Video queued;
        queued.id = "jICmkF585LA";
        queued.title = "Queued";
        shell.session.watchQueue().push_back(queued);
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        CHECK(rowLabels(shell) == Labels{"Play", "Repeat", "Comments", "Description", "Subscribe", "Queue (1)",
                                         "Channel", "Settings"});
        shell.press(Action::Down);
        pressAnywhere(shell, "Queue (1)");
        REQUIRE(shell.application->hasModal());
        CHECK_FALSE(shows(*shell.application, "Demo"));  // the bar hidden behind the dialog
        pressAnywhere(shell, "Close");
        CHECK_FALSE(shell.application->hasModal());
        REQUIRE(focusedIcon(shell) != nullptr);
        CHECK(focusedIcon(shell)->label() == "Queue (1)");
    }
    SUBCASE("a live with a chat: no times") {
        shell.youtube.setPlayer(
            "VISIONOS", R"({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"Live","isLive":true,)"
                        R"("channelId":"UCSJ4gkVC6NrvII8umztf0Ow"},"streamingData":{"hlsManifestUrl":")" +
                            shell.youtube.baseUrl() + R"(/hls/live.m3u8"}})");
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        picture(shell);
        CHECK(rowLabels(shell) == Labels{"Play", "Live chat", "Comments", "Description", "Subscribe", "Channel", "Settings"});
        CHECK(shows(*shell.application, "LIVE"));
        CHECK_FALSE(showsSomewhere(*shell.application, "Ends at"));
        CHECK_FALSE(showsSomewhere(*shell.application, "0:00"));
        shell.press(Action::Down);  // a live has no timeline: the icons at once
        CHECK(focusedTimeline(shell) == nullptr);
        REQUIRE(focusedIcon(shell) != nullptr);
        shell.press(Action::Up);  // and back to the video alone
        CHECK(focusedIcon(shell) == nullptr);
        CHECK(focusedTimeline(shell) == nullptr);
        CHECK(shell.application->videoSource() != nullptr);
        shell.press(Action::Down);
        pressAnywhere(shell, "Live chat");
        REQUIRE(shell.application->hasModal());
        CHECK_FALSE(shows(*shell.application, "LIVE"));  // the bar hidden behind the chat
        backToIcon(shell, "Live chat");
        CHECK(shows(*shell.application, "LIVE"));
        // its settings: no Quality or Speed on a live
        pressAnywhere(shell, "Settings");
        REQUIRE(shell.application->hasModal());
        CHECK(settingRows(shell) == Rows{{"Volume", "100 %"}, {"Picture", "Whole picture"}});
        backToIcon(shell, "Settings");
    }
}

TEST_CASE("player: Down on a live before its streams arrive: once they do, the icons have the focus, not a hidden timeline") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer(
        "VISIONOS", R"({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"Live","isLive":true,)"
                    R"("channelId":"UCSJ4gkVC6NrvII8umztf0Ow"},"streamingData":{"hlsManifestUrl":")" +
                        shell.youtube.baseUrl() + R"(/hls/live.m3u8"}})");
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    shell.session.synchronous = false;  // the streams come from a worker, after the Down
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    Event down;
    down.type = Event::Type::ActionDown;
    down.action = Action::Down;
    shell.application->handle(down);  // no frame yet: nothing is known of the video
    CHECK(focusedTimeline(shell) != nullptr);
    // the streams already asked for still come back through the main queue; from here mpv starts silent as in the
    // other tests (its default sound output, where no sound card answers, is SDL's, which leaks at exit)
    shell.session.synchronous = true;
    for (int i = 0; i < 300 && !shows(*shell.application, "LIVE"); ++i) {
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(shows(*shell.application, "LIVE"));
    CHECK(focusedTimeline(shell) == nullptr);
    CHECK(focusedIcon(shell) != nullptr);
    for (int i = 0; i < 50; ++i) {  // what else the player asked for comes back before the shell goes
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shell.session.synchronous = true;
}

TEST_CASE("player: the comments in a panel over the playing video; a comment's replies; \xE2\x97\x8B closes it") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    shell.press(Action::Up);
    pressAnywhere(shell, "Comments");
    shell.frames(5);
    REQUIRE(shell.application->hasModal());
    CHECK_FALSE(shows(*shell.application, "Demo"));  // the bar hidden behind the panel: no icons under its hints
    CHECK(showsSomewhere(*shell.application, "Premier commentaire de d\xC3\xA9monstration"));
    CHECK(shows(*shell.application, "@auteur1 \xC2\xB7 il y a 6 ans (modifi\xC3\xA9)"));
    CHECK(shows(*shell.application, "104\xC2\xA0k likes \xC2\xB7 611 replies"));
    CHECK(shell.application->videoSource() != nullptr);  // the video plays on under the panel
    shell.press(Action::Confirm);  // the first comment's replies
    shell.frames(5);
    CHECK(showsSomewhere(*shell.application, "R\xC3\xA9ponse "));
    for (int i = 0; i < 6; ++i) {
        shell.press(Action::Down);  // near the end: the next page
    }
    shell.frames(5);
    std::size_t continuations = 0;
    for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/next")) {
        continuations += request.body.find("\"continuation\"") != std::string::npos ? 1 : 0;
    }
    CHECK(continuations >= 3);  // first page, replies, next page
    backToIcon(shell, "Comments");
    CHECK(shows(*shell.application, "Demo"));  // the bar again, with the focus on its icon
    CHECK(shell.application->videoSource() != nullptr);
}

TEST_CASE("player: a video page that did not come is asked again by itself (else nothing would play next)") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.failNext("/youtubei/v1/next", 500);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/next").size() == 1);
    CHECK_FALSE(showsSomewhere(*shell.application, "Lofi Girl"));  // the channel's name comes with the page
    const auto play = [&shell](int frames) {  // the player's own clock runs when its picture is asked for
        for (int i = 0; i < frames; ++i) {
            shell.frames(1);
            picture(shell);
        }
    };
    play(200);  // 3 s: not yet
    CHECK(shell.youtube.requestsTo("/youtubei/v1/next").size() == 1);
    play(200);  // past 5 s
    CHECK(shell.youtube.requestsTo("/youtubei/v1/next").size() == 2);
    CHECK(showsSomewhere(*shell.application, "Lofi Girl"));
    play(800);  // it came: not asked again
    CHECK(shell.youtube.requestsTo("/youtubei/v1/next").size() == 2);
}

TEST_CASE("player: a video page that never comes is asked three times in all, then left alone") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.failNext("/youtubei/v1/next", 500, 10);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    for (int i = 0; i < 2500; ++i) {  // well past 5 s then 10 s
        shell.frames(1);
        picture(shell);
    }
    CHECK(shell.youtube.requestsTo("/youtubei/v1/next").size() == 3);
}

TEST_CASE("player: the video that starts is remembered as played in this session") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    CHECK(shell.session.played().empty());
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(5);
    CHECK(shell.session.played() == std::vector<std::string>{"dQw4w9WgXcQ"});
}

TEST_CASE("player: comments when the video page failed the first time: asked again on \"Comments\"") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.failNext("/youtubei/v1/next", 500);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    shell.press(Action::Up);
    pressAnywhere(shell, "Comments");
    shell.frames(5);
    REQUIRE(shell.application->hasModal());
    CHECK(showsSomewhere(*shell.application, "Premier commentaire de d\xC3\xA9monstration"));
}

TEST_CASE("player: a playlist's \"Play all\" plays its first video; a card plays from that video") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    youtube::Video playlist;
    playlist.playlist = true;
    playlist.id = "PLaklDK5Yxuss";
    playlist.title = "Lofi House 2026";
    playlist.videoCountText = "198 vid\xC3\xA9os";
    app::openPlaylist(shell.session, playlist);
    shell.frames(5);
    CHECK(shows(*shell.application, "Lofi House 2026"));
    CHECK(shows(*shell.application, "198 vid\xC3\xA9os"));
    pressAnywhere(shell, "Play all");
    shell.frames(5);
    auto players = shell.youtube.requestsTo("/youtubei/v1/player");
    REQUIRE_FALSE(players.empty());
    CHECK(players.back().body.find("jICmkF585LA") != std::string::npos);
    shell.press(Action::Back);
    shell.frames(5);
}

TEST_CASE("player: a pasted link in the search opens the player") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Search));
    shell.frames(5);
    auto* field = findView<ui::TextField>(shell.application->root());
    REQUIRE(shell.application->focus().focus(field));
    typeText(shell, "https://youtu.be/dQw4w9WgXcQ");
    shell.frames(5);
    CHECK(shell.application->videoSource() != nullptr);
    const auto players = shell.youtube.requestsTo("/youtubei/v1/player");
    REQUIRE_FALSE(players.empty());
    CHECK(players[0].body.find("dQw4w9WgXcQ") != std::string::npos);
}

TEST_CASE("player: ◯ on the error leaves the player (no dead screen behind a dismissed dialog)") {
    Shell shell;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");  // refused by every client
    shell.frames(10);
    REQUIRE(shell.application->hasModal());
    shell.press(Action::Back);
    shell.frames(5);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(shell.application->videoSource() == nullptr);
    CHECK(shows(*shell.application, "Display"));  // back on the settings' cards
}

TEST_CASE("player: a refusal without YouTube's words says only that YouTube refused it") {
    Shell shell;
    for (const char* client : {"VISIONOS", "ANDROID_VR", "IOS", "ANDROID"}) {
        shell.youtube.setPlayer(client, R"({"playabilityStatus":{"status":"UNPLAYABLE"}})");
    }
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    CHECK(shows(*shell.application, "YouTube refused this video."));
}

TEST_CASE("player: the audio language chosen from the settings") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    const std::string base = shell.youtube.baseUrl();
    const std::string clen = "clen=" + std::to_string(test::readFixture("media/clip.mp4").size());
    auto audio = [&](const char* lang, const char* name, bool original) {
        return std::string(R"({"itag":140,"url":")") + base + "/media/140?lang=" + lang + "&" + clen +
               R"(","mimeType":"audio/mp4; codecs=\"mp4a.40.2\"","audioTrack":{"id":")" + lang +
               R"(","displayName":")" + name + R"(","audioIsDefault":)" + (original ? "true" : "false") + "}}";
    };
    shell.youtube.setPlayer(
        "VISIONOS",
        R"({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"Demo","lengthSeconds":"4"},)"
        R"("streamingData":{"adaptiveFormats":[{"itag":137,"url":")" + base + "/media/137?" + clen +
            R"(","mimeType":"video/mp4; codecs=\"avc1.640028\"","height":1080},)" +
            audio("de.3", "Allemand", false) + "," + audio("en-US.4", "Anglais (US) original", true) + "]}}");
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    shell.press(Action::Up);
    pressAnywhere(shell, "Settings");  // its panel: the audio track last, with several tracks
    REQUIRE(shell.application->hasModal());
    CHECK(settingRows(shell) == Rows{{"Quality", "1080p"},
                                     {"Speed", "Normal"},
                                     {"Volume", "100 %"},
                                     {"Picture", "Whole picture"},
                                     {"Audio track", "Anglais (US) original"}});
    pressAnywhere(shell, "Audio track");
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "Anglais (US) original"));
    pressAnywhere(shell, "Allemand");
    REQUIRE(focusedLine(shell) != nullptr);  // back in the panel, on its line, with the new track
    CHECK(focusedLine(shell)->title() == "Audio track");
    CHECK(focusedLine(shell)->value() == "Allemand");
    bool german = false;
    for (int i = 0; i < 300 && !german; ++i) {  // mpv opens it on its own thread
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        for (const auto& r : shell.youtube.requestsTo("/media/140")) {
            german = german || r.target.find("lang=de.3") != std::string::npos;
        }
    }
    CHECK(german);
}

TEST_CASE("player: resumed after its addresses expired, the video asks for new ones and goes on") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    auto withExpiry = [&](const std::string& expire) {
        std::string reply = shell.youtube.playerReply({137, 140});
        for (std::size_t at = 0; (at = reply.find("?clen=", at)) != std::string::npos; at += 1) {
            reply.replace(at, 1, "?expire=" + expire + "&");
        }
        return reply;
    };
    shell.youtube.setPlayer("VISIONOS", withExpiry("4102444800"));  // 2100: still good
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const std::size_t asked = shell.youtube.requestsTo("/youtubei/v1/player").size();
    shell.press(Action::Confirm);  // pause
    shell.press(Action::Confirm);  // play: the addresses still work, nothing asked
    shell.frames(3);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() == asked);
    // opened again while they work: nothing asked either
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() == asked);
    // the same addresses, now past their time (as after a night's pause)
    shell.session.youtube().forgetStreams("dQw4w9WgXcQ");
    shell.youtube.setPlayer("VISIONOS", withExpiry("1"));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.youtube.setPlayer("VISIONOS", withExpiry("4102444800"));
    const std::size_t before = shell.youtube.requestsTo("/youtubei/v1/player").size();
    shell.press(Action::Confirm);  // pause
    shell.press(Action::Confirm);  // play
    shell.frames(10);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() > before);
    CHECK_FALSE(shell.application->hasModal());
    CHECK(picture(shell));
}

TEST_CASE("player: a video starts again where it was left, and says so; its place is kept when it closes") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.progress().set("dQw4w9WgXcQ", 2, 4, 1);  // the clip is 4 s long: too short to resume
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK_MESSAGE(shell.application->toastText().find("Resumed") == std::string::npos, shell.application->toastText());  // within the first 30 s: from the start
    shell.press(Action::Back);
    shell.frames(3);
    CHECK(shell.session.progress().find("dQw4w9WgXcQ"));  // kept as it closed
    // a long video left at 2:05
    shell.session.progress().set("dQw4w9WgXcQ", 125, 600, 2);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    CHECK(shell.application->toastText() == "Resumed at 2:05");
    shell.press(Action::Back);
}

TEST_CASE("player: while seeking, YouTube's storyboard picture of the target shows above the bar") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    std::string reply = shell.youtube.playerReply({137, 140});
    reply.insert(reply.size() - 1, R"(,"storyboards":{"playerStoryboardSpecRenderer":{"spec":")" +
                                       shell.youtube.baseUrl() +
                                       R"(/img/sb/$L/$N.jpg?x=1|160#90#2#5#5#2000#M$M#rs$S"}})");
    shell.youtube.setPlayer("VISIONOS", reply);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    ui::View* found = anyNamed(*shell.application->top(), "trickplay preview");
    auto* preview = dynamic_cast<app::TrickplayPreview*>(found);
    REQUIRE(preview != nullptr);
    CHECK_FALSE(preview->visible);
    shell.press(Action::Right);
    shell.frames(1);
    CHECK(preview->visible);
    CHECK(preview->wantedUrl().find("/img/sb/0/M0.jpg?x=1&sigh=rs$S") != std::string::npos);
    shell.press(Action::Back);
}

TEST_CASE("player: a video's chapters show their title in the bar") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.setChapters({{0, "Intro"}, {1500, "Middle"}, {3000, "End"}});
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK((showsSomewhere(*shell.application, "Intro") || showsSomewhere(*shell.application, "Middle") ||
           showsSomewhere(*shell.application, "End")));  // the 4 s clip plays on in real time
    shell.press(Action::Back);
}

// Left / Right fine (2 s), L1 / R1 the 10 s jumps, L2 / R2 the chapters (L1 / R1's before 1.7.1)
TEST_CASE("player: L2 / R2 go to the previous / next chapter, L1 / R1 move 10 s") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.setChapters({{0, "Intro"}, {2000, "Middle"}, {3000, "End"}});  // milliseconds
    shell.session.settings().sponsorBlock = false;  // the fake's segment 0-5 s would skip the 4 s clip to its end
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    // the bar follows a chapter seek at the next picture (as on the console, where every frame asks for one)
    shell.press(Action::R2);  // from the clip's first second (it plays in real time): the next chapter
    picture(shell);
    CHECK(shows(*shell.application, "0:02"));
    CHECK(showsSomewhere(*shell.application, "Middle"));
    shell.press(Action::R2);
    picture(shell);
    CHECK(shows(*shell.application, "0:03"));
    CHECK(showsSomewhere(*shell.application, "End"));
    shell.press(Action::L2);  // within the first 3 s of End: the chapter before it
    picture(shell);
    CHECK(shows(*shell.application, "0:02"));
    CHECK(showsSomewhere(*shell.application, "Middle"));
    shell.press(Action::R1);
    CHECK(shows(*shell.application, "0:03"));  // 10 s on, held at the clip's last second
    shell.press(Action::L1);
    CHECK(shows(*shell.application, "0:00"));
    shell.press(Action::Back);
}

// held, L2 / R2 go on one chapter at a time, about two a second (at the repeat's pace they would all go by at once)
TEST_CASE("player: R2 held goes one chapter at a time, about two a second") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.setChapters({{0, "Intro"}, {2000, "Middle"}, {3000, "End"}});  // milliseconds
    shell.session.settings().sponsorBlock = false;  // the fake's segment 0-5 s would skip the 4 s clip to its end
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.hold(Action::R2);
    picture(shell);
    CHECK(shows(*shell.application, "0:02"));
    shell.repeat(Action::R2);  // 80 ms later: too soon for the next one
    picture(shell);
    CHECK(shows(*shell.application, "0:02"));
    shell.frames(30);  // half a second held
    shell.repeat(Action::R2);
    picture(shell);
    CHECK(shows(*shell.application, "0:03"));
    shell.release(Action::R2);
    shell.press(Action::Back);
}

TEST_CASE("player: Return YouTube Dislike's counts in the channel line; none asked for when the setting is off") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    REQUIRE(shell.youtube.requestsTo("/votes").size() == 1);
    CHECK(shell.youtube.requestsTo("/votes")[0].target == "/votes?videoId=dQw4w9WgXcQ");
    // signed out: the counts in the channel line
    CHECK(showsSomewhere(*shell.application, "19M likes \xC2\xB7 521K dislikes"));
    shell.press(Action::Back);
    shell.session.settings().dislikes = false;
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    CHECK(shell.youtube.requestsTo("/votes").size() == 1);  // not asked again
    shell.press(Action::Back);
}

TEST_CASE("queue: △ on a card queues the video; at the end of a video the queue's first plays, before À suivre") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Home));
    shell.frames(5);
    std::vector<app::VideoCard*> cards;
    findViews<app::VideoCard>(shell.application->root(), cards);
    for (app::VideoCard* card : cards) {  // the first card that is not a live (a live cannot be queued)
        REQUIRE(shell.application->focus().focus(card));
        shell.press(Action::Options);
        if (!shell.session.watchQueue().empty()) {
            break;
        }
    }
    REQUIRE(shell.session.watchQueue().size() == 1);
    CHECK(shell.application->toastText() == "Added to the queue \xC2\xB7 1");
    shell.press(Action::Options);  // not twice
    CHECK(shell.session.watchQueue().size() == 1);
    const std::string queued = shell.session.watchQueue().front().id;
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Up);  // the row shows the queue
    CHECK(findPressable(shell.application->root(), "Queue (1)") != nullptr);
    shell.press(Action::Confirm);  // its first icon, Play: tests open a video paused on its first picture
    // the clip (4 s) plays to its end: the queued video comes next, and leaves the queue
    bool replaced = false;
    for (int i = 0; i < 1000 && !replaced; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
        picture(shell);
        for (const auto& r : shell.youtube.requestsTo("/youtubei/v1/player")) {
            replaced = replaced || r.body.find(queued) != std::string::npos;
        }
    }
    CHECK(replaced);
    CHECK(shell.session.watchQueue().empty());
}

TEST_CASE("player: signed in, the video goes into the account's YouTube history; not with the setting off") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");  // signed out: nothing reported
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Back);
    CHECK(shell.youtube.requestsTo("/api/stats/playback").empty());

    signIn(shell);
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const auto players = shell.youtube.requestsTo("/youtubei/v1/player");
    REQUIRE_FALSE(players.empty());
    CHECK(players.back().clientName == "TVHTML5");  // the account's reporting addresses
    CHECK(players.back().body.find("signatureTimestamp") != std::string::npos);
    auto started = shell.youtube.requestsTo("/api/stats/playback");
    REQUIRE(started.size() == 1);
    CHECK(started[0].authorization == "Bearer demo-access-token");
    CHECK(started[0].target.find("docid=dQw4w9WgXcQ") != std::string::npos);
    const auto cpn = started[0].target.find("&ver=2&cpn=");
    REQUIRE(cpn != std::string::npos);
    const std::string nonce = started[0].target.substr(cpn + 11, 16);
    shell.press(Action::Back);
    shell.frames(3);
    for (const auto& part : shell.youtube.requestsTo("/api/stats/watchtime")) {  // the same playback's parts
        CHECK(part.target.find("&cpn=" + nonce + "&") != std::string::npos);
        CHECK(part.authorization == "Bearer demo-access-token");
    }

    shell.session.settings().watchHistory = false;
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    shell.press(Action::Back);
    CHECK(shell.youtube.requestsTo("/api/stats/playback").size() == 1);  // not reported again
}

TEST_CASE("player: the Channel icon shows a channel glyph until the channel's name is known, then its initial") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    std::string reply = shell.youtube.playerReply({137, 140});
    reply.insert(reply.find("\"lengthSeconds\""), R"("channelId":"UCSJ4gkVC6NrvII8umztf0Ow",)");
    shell.youtube.setPlayer("VISIONOS", reply);
    const auto channelIcon = [&]() -> ui::IconButton* {
        for (ui::IconButton* icon : rowIcons(shell)) {
            if (icon->label() == "Channel") {
                return icon;
            }
        }
        return nullptr;
    };
    SUBCASE("the video page failed: no name, the glyph (never \"?\")") {
        shell.youtube.failNext("/youtubei/v1/next", 500);
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        REQUIRE(channelIcon() != nullptr);
        CHECK(channelIcon()->initial().empty());
        CHECK(channelIcon()->icon() == ui::Icon::Channel);
    }
    SUBCASE("the video page answered: the initial") {
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        REQUIRE(channelIcon() != nullptr);
        CHECK(channelIcon()->initial() == "L");
        // and the channel's own picture over it, in the icon and at the start of the channel line
        CHECK(channelIcon()->picture().rfind("https://", 0) == 0);
        std::vector<ui::ImageView*> images;
        findViews<ui::ImageView>(*shell.application->top(), images);
        int pictures = 0;
        for (const ui::ImageView* image : images) {
            pictures += image->url() == channelIcon()->picture() ? 1 : 0;
        }
        CHECK(pictures == 1);
    }
}

TEST_CASE("player: a long chapter title is cut with an ellipsis; \"Ends at\" stays whole on screen") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    std::string longTitle;
    for (int i = 0; i < 12; ++i) {
        longTitle += "A chapter with a very long title ";
    }
    shell.youtube.setChapters({{0, longTitle}, {60000, "Next"}});  // two at least (one is none)
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    picture(shell);
    shell.frames(1);
    std::vector<ui::Label*> labels;
    findViews<ui::Label>(*shell.application->top(), labels);
    const ui::Label* rest = nullptr;
    const ui::Label* endsAt = nullptr;
    for (const ui::Label* label : labels) {
        if (label->text().rfind("/ ", 0) == 0) {
            rest = label;
        } else if (label->text().rfind("Ends at ", 0) == 0) {
            endsAt = label;
        }
    }
    REQUIRE(rest != nullptr);
    REQUIRE(endsAt != nullptr);
    INFO(rest->text());
    REQUIRE(rest->text().find("A chapter with") != std::string::npos);
    REQUIRE(rest->lines().size() == 1);
    const std::string& shown = rest->lines().front();
    CHECK(shown.size() >= 3);
    CHECK(shown.compare(shown.size() - 3, 3, "\xE2\x80\xA6") == 0);  // cut with an ellipsis
    REQUIRE(endsAt->lines().size() == 1);
    CHECK(endsAt->lines().front() == endsAt->text());  // whole
    // on screen, at the right margin, after the chapter
    const ui::Rect at = endsAt->absoluteFrame();
    CHECK(at.x + at.width <= shell.application->root().frame.width - 96 + 1);
    CHECK(rest->absoluteFrame().x + rest->absoluteFrame().width <= at.x);
    shell.press(Action::Back);
}

TEST_CASE("player: signed in, Like keeps a count when YouTube gives none: Return YouTube Dislike's") {
    Shell shell;
    signIn(shell);
    shell.youtube.hideLikeCount();
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const Labels labels = rowLabels(shell);
    REQUIRE(labels.size() >= 3);
    CHECK(labels[2] == "Like \xC2\xB7 19M");
}

namespace {

void openDemo(Shell& shell) {
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
}

}  // namespace

TEST_CASE("player: the picture's file cut on the way, the sound still coming: asked again, then said, never the end") {
    Shell shell;
    shell.session.settings().sponsorBlock = false;
    shell.youtube.serveMedia("media/long.mp4");  // 16 s
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.refuseMediaAfter(137, 2);  // the probe and the first range, then nothing of the picture
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const std::size_t asked = shell.youtube.requestsTo("/youtubei/v1/player").size();
    shell.press(Action::Confirm);  // (the tests' player waits on its first picture)
    for (int i = 0; i < 900 && !shell.application->hasModal(); ++i) {
        picture(shell);
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(shell.application->hasModal());  // the new addresses are refused too: said
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() > asked);
    CHECK(shell.application->depth() == 2);  // still this video: no other one played
}

namespace {

// The frame loop for `ms`, or until `done`; how many new pictures it drew.
template <typename Done>
int playFor(Shell& shell, int ms, Done done) {
    int fresh = 0;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end && !done()) {
        if (ui::VideoSource* video = shell.application->videoSource()) {
            fresh += video->renderVideo() ? 1 : 0;
        }
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return fresh;
}

int playFor(Shell& shell, int ms) {
    return playFor(shell, ms, [] { return false; });
}

std::size_t asked(Shell& shell, const std::string& path) { return shell.youtube.requestsTo(path).size(); }

// A 16 s video playing, whose file `itag` is refused after its first range. Returns once new addresses are being
// asked for on a worker, as in the app; they come `answerMs` later.
void playUntilCut(Shell& shell, int itag, int answerMs = 1500) {
    shell.session.settings().sponsorBlock = false;
    shell.youtube.serveMedia("media/long.mp4");
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.refuseMediaAfter(itag, 2);  // the probe and the first range
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const std::size_t before = asked(shell, "/youtubei/v1/player");
    shell.youtube.delayPlayer(answerMs);
    shell.session.synchronous = false;
    shell.press(Action::Confirm);  // (the tests' player waits on its first picture)
    playFor(shell, 12000, [&] {
        return asked(shell, "/youtubei/v1/player") > before || shell.application->hasModal();
    });
    shell.session.synchronous = true;  // the new engine without sound output; the reply still comes from the worker
    REQUIRE(asked(shell, "/youtubei/v1/player") > before);
}

}  // namespace

TEST_CASE("player: a file cut on the way, the new addresses slow to come: no error, the video goes on past the cut") {
    for (const int run : {0, 1, 2}) {
        const int itag = run == 1 ? 140 : 137;  // the sound's file, the picture's
        const bool repeat = run == 2;           // (a cut is not the end of a round)
        CAPTURE(itag);
        CAPTURE(repeat);
        Shell shell;
        shell.session.repeat = repeat ? app::RepeatMode::Endless : app::RepeatMode::Off;
        playUntilCut(shell, itag);
        shell.youtube.refuseMediaAfter(itag, 1000);  // the new addresses work
        const std::size_t before = asked(shell, "/media/137");
        playFor(shell, 1200);
        CHECK_FALSE(shell.application->hasModal());  // while they are asked for
        playFor(shell, 8000, [&] { return asked(shell, "/media/137") >= before + 2; });  // the probe, then the engine
        REQUIRE(asked(shell, "/media/137") >= before + 2);
        shell.press(Action::Confirm);
        CHECK(playFor(shell, 3500) > 20);
        CHECK_FALSE(shell.application->hasModal());
        CHECK(shell.application->depth() == 2);
        shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));  // left: its place is kept
        const auto progress = shell.session.progress().find("dQw4w9WgXcQ");
        REQUIRE(progress);
        CHECK(progress->position >= 4);  // (cut at some 2 s)
    }
}

TEST_CASE("player: a file cut on the way and the new addresses refused too: one error, nothing plays behind it") {
    for (const int itag : {137, 140}) {
        CAPTURE(itag);
        Shell shell;
        playUntilCut(shell, itag);
        playFor(shell, 1200);
        CHECK_FALSE(shell.application->hasModal());  // nothing said before the answer
        playFor(shell, 8000, [&] { return shell.application->hasModal(); });
        REQUIRE(shell.application->hasModal());
        playFor(shell, 300);
        CHECK(playFor(shell, 500) == 0);
        shell.press(Action::Back);
        shell.frames(3);
        CHECK_FALSE(shell.application->hasModal());
        CHECK(shell.application->depth() == 1);
    }
}

TEST_CASE("player: the new addresses are cut at the same place: said, nothing plays behind the error") {
    for (const int itag : {137, 140}) {
        CAPTURE(itag);
        Shell shell;
        playUntilCut(shell, itag);
        shell.youtube.refuseMediaAfter(itag, 2);
        const std::size_t before = asked(shell, "/media/137");
        playFor(shell, 8000, [&] { return asked(shell, "/media/137") >= before + 2; });
        REQUIRE_FALSE(shell.application->hasModal());
        const std::size_t players = asked(shell, "/youtubei/v1/player");
        shell.press(Action::Confirm);
        playFor(shell, 8000, [&] { return shell.application->hasModal(); });
        REQUIRE(shell.application->hasModal());
        CHECK(asked(shell, "/youtubei/v1/player") == players);  // not a third time
        playFor(shell, 300);
        CHECK(playFor(shell, 500) == 0);
    }
}

namespace {

// The 16 s clip with 200 KB of nothing between its index and its pictures: its first range holds no picture.
std::string clipWithAGap() {
    constexpr std::uint32_t kGap = 200000;
    std::string bytes = readFixture("media/long.mp4");
    const auto read = [&](std::size_t at) {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; ++i) {
            value = value << 8 | static_cast<unsigned char>(bytes[at + i]);
        }
        return value;
    };
    const auto big = [](std::uint32_t value) {
        std::string out;
        for (int shift = 24; shift >= 0; shift -= 8) {
            out += static_cast<char>(value >> shift & 0xFF);
        }
        return out;
    };
    // each track's table of places in the file ("stco": version, count, places) moves by the gap
    for (std::size_t at = 0; (at = bytes.find("stco", at)) != std::string::npos; at += 4) {
        const std::uint32_t count = read(at + 8);
        for (std::uint32_t i = 0; i < count; ++i) {
            bytes.replace(at + 12 + i * 4, 4, big(read(at + 12 + i * 4) + kGap));
        }
    }
    bytes.insert(bytes.find("mdat") - 4, big(kGap) + "free" + std::string(kGap - 8, '\0'));
    return bytes;
}

}  // namespace

TEST_CASE("player: cut again before the first picture while the sound plays: said, not a spinner to the end") {
    Shell shell;
    shell.session.settings().sponsorBlock = false;
    shell.youtube.serveMediaBytes(clipWithAGap());
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.refuseMediaAfter(137, 3);  // the probe, the index, the first pictures
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const std::size_t before = asked(shell, "/youtubei/v1/player");
    shell.youtube.delayPlayer(500);
    shell.session.synchronous = false;  // (inline, the player would wait a minute for a first picture)
    shell.press(Action::Confirm);
    playFor(shell, 9000, [&] { return asked(shell, "/youtubei/v1/player") > before; });
    REQUIRE(asked(shell, "/youtubei/v1/player") > before);
    shell.youtube.refuseMediaAfter(137, 2);  // the probe and the index
    playFor(shell, 6000, [&] { return shell.application->hasModal(); });
    CHECK(shell.application->hasModal());
    CHECK(shell.application->depth() == 2);
    shell.session.synchronous = true;
}

namespace {

// The 16 s clip with one picture only: its sound goes on over it.
std::string clipOfOnePicture() {
    std::string bytes = readFixture("media/long.mp4");
    const std::size_t sizes = bytes.find("stsz");  // the picture's: version, one size for all, count
    bytes.replace(sizes + 12, 4, std::string("\0\0\0\1", 4));
    return bytes;
}

}  // namespace

TEST_CASE("player: the sound cut twice at the same place long after the last picture: said, not the next video") {
    Shell shell;
    shell.session.settings().sponsorBlock = false;
    shell.youtube.serveMediaBytes(clipOfOnePicture());
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.refuseMediaAfter(140, 2);  // the probe and the first range, some 3 s
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const std::size_t before = asked(shell, "/youtubei/v1/player");
    shell.youtube.delayPlayer(500);
    shell.session.synchronous = false;
    shell.press(Action::Confirm);
    playFor(shell, 12000, [&] { return asked(shell, "/youtubei/v1/player") > before; });
    shell.session.synchronous = true;
    REQUIRE(asked(shell, "/youtubei/v1/player") > before);
    shell.youtube.refuseMediaAfter(140, 2);
    const std::size_t media = asked(shell, "/media/137");
    playFor(shell, 8000, [&] { return asked(shell, "/media/137") >= media + 2; });
    REQUIRE_FALSE(shell.application->hasModal());
    const std::size_t players = asked(shell, "/youtubei/v1/player");
    shell.press(Action::Confirm);
    playFor(shell, 8000, [&] {
        return shell.application->hasModal() || shell.application->depth() != 2 ||
               asked(shell, "/youtubei/v1/player") > players;
    });
    CHECK(shell.application->hasModal());
    CHECK(shell.application->depth() == 2);
    CHECK(asked(shell, "/youtubei/v1/player") == players);
}

TEST_CASE("player: a seek back sent once the picture ran out is not taken for a cut") {
    Shell shell;
    shell.session.settings().sponsorBlock = false;
    shell.youtube.serveMedia("media/long.mp4");
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.refuseMediaAfter(137, 2);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const std::size_t before = asked(shell, "/youtubei/v1/player");
    shell.press(Action::Confirm);
    shell.press(Action::Left);  // waits for its time, and the app's clock stands still:
    for (int i = 0; i < 300; ++i) {  // the sound goes on past the picture's last second
        picture(shell);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(asked(shell, "/youtubei/v1/player") == before);
    shell.frames(60);
    picture(shell);  // the seek goes out here
    CHECK(asked(shell, "/youtubei/v1/player") == before);
}

namespace {

// the waiting spinner over the player's picture
bool spins(Shell& shell) {
    std::vector<ui::Spinner*> all;
    findViews<ui::Spinner>(*shell.application->top(), all);
    REQUIRE_FALSE(all.empty());
    return all.front()->visible;
}

// the frames without it, the frame loop running for `ms`
int framesWithoutSpinner(Shell& shell, int ms) {
    int without = 0;
    playFor(shell, ms, [&] {
        without += spins(shell) ? 0 : 1;
        return false;
    });
    return without;
}

// `clip` playing, one range of its file `itag` answered `holdMs` late (0: none).
void playWithHeldRange(Shell& shell, const std::string& clip, int itag, int holdMs) {
    shell.session.settings().sponsorBlock = false;
    shell.session.settings().autoplay = false;
    shell.youtube.serveMedia(clip);
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    if (holdMs > 0) {
        shell.youtube.holdRangeAt(200000, holdMs, itag);  // in the second range: some 3 s come with the first
    }
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);
}

}  // namespace

TEST_CASE("player: a jump that waits for its data shows the spinner, until the picture moves again") {
    Shell shell;
    playWithHeldRange(shell, "media/long.mp4", 137, 7000);
    playFor(shell, 700);
    CHECK_FALSE(spins(shell));
    shell.press(Action::R1);  // ten seconds on: past what came
    playFor(shell, 2500, [&] { return spins(shell); });
    REQUIRE(spins(shell));
    shell.press(Action::Confirm);  // paused: the user's own stop, nothing turns
    playFor(shell, 700);
    CHECK_FALSE(spins(shell));
    shell.press(Action::Confirm);
    playFor(shell, 1500, [&] { return spins(shell); });
    REQUIRE(spins(shell));
    playFor(shell, 9000, [&] { return !spins(shell); });
    REQUIRE_FALSE(spins(shell));
    bool spun = false;
    CHECK(playFor(shell, 1000, [&] {
              spun = spun || spins(shell);
              return false;
          }) > 5);
    CHECK_FALSE(spun);
    CHECK_FALSE(shell.application->hasModal());
}

TEST_CASE("player: a jump goes out: the bar stays at its target, it does not show the old place again") {
    Shell shell;
    playWithHeldRange(shell, "media/long.mp4", 0, 0);
    playFor(shell, 300);
    double at = 0;
    for (const Action button : {Action::R1, Action::L1}) {
        CAPTURE(button == Action::R1);
        const double from = at;
        shell.press(button);
        const double target = barPosition(shell);
        REQUIRE(std::abs(target - from) > 8);
        int away = 0;
        playFor(shell, 1200, [&] {
            at = barPosition(shell);
            away += std::abs(at - target) > 3 ? 1 : 0;
            return false;
        });
        CHECK(away == 0);
    }
}

TEST_CASE("player: the separate sound run dry holds the picture: the spinner shows, until both go on") {
    Shell shell;
    playWithHeldRange(shell, "media/long.mp4", 140, 7000);
    playFor(shell, 1000);
    CHECK_FALSE(spins(shell));
    playFor(shell, 5000, [&] { return spins(shell); });
    REQUIRE(spins(shell));
    CHECK(playFor(shell, 300) == 0);
    CHECK(spins(shell));
    playFor(shell, 9000, [&] { return !spins(shell); });
    REQUIRE_FALSE(spins(shell));
    CHECK(playFor(shell, 1000) > 5);
    CHECK_FALSE(shell.application->hasModal());
}

TEST_CASE("player: no spinner in normal playback, at a pause, at 2x, at one picture a second, nor at the end") {
    struct Case {
        const char* clip;
        int speed;
        int ms;
    };
    for (const Case& played : {Case{"media/slow.mp4", 100, 3500}, Case{"media/clip.mp4", 200, 3500}}) {
        CAPTURE(std::string(played.clip));
        Shell shell;
        shell.session.settings().speedPercent = played.speed;
        playWithHeldRange(shell, played.clip, 0, 0);
        playFor(shell, 300);  // (the sound starts)
        int spun = 0;
        const auto look = [&] {
            const bool open = shell.application->videoSource() != nullptr;  // (the player leaves at the end)
            spun += open && spins(shell) ? 1 : 0;
            return !open;
        };
        CHECK(playFor(shell, played.ms, look) > 1);
        if (shell.application->videoSource() != nullptr) {
            shell.press(Action::Confirm);
            playFor(shell, 1000, look);
        }
        CHECK(spun == 0);
    }
}

TEST_CASE("player: no spinner while a live plays") {
    Shell shell;
    shell.youtube.setPlayer(
        "VISIONOS", R"({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"Live","isLive":true,)"
                    R"("channelId":"UCSJ4gkVC6NrvII8umztf0Ow"},"streamingData":{"hlsManifestUrl":")" +
                        shell.youtube.baseUrl() + R"(/hls/live.m3u8"}})");
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);
    playFor(shell, 300);  // (the sound starts)
    int spun = 0;
    CHECK(playFor(shell, 2500, [&] {
              spun += spins(shell) ? 1 : 0;
              return false;
          }) > 20);
    CHECK(spun == 0);
}

TEST_CASE("player: a file cut on the way: the spinner stays while new addresses are asked, never behind the error") {
    for (const int itag : {137, 140}) {
        CAPTURE(itag);
        Shell shell;
        playUntilCut(shell, itag);
        playFor(shell, 100);
        int still = 0;
        playFor(shell, 1000, [&] {
            still += spins(shell) ? 0 : 1;
            return false;
        });
        CHECK(still == 0);
        playFor(shell, 8000, [&] { return shell.application->hasModal(); });
        REQUIRE(shell.application->hasModal());
        playFor(shell, 1000, [&] { return spins(shell); });
        CHECK_FALSE(spins(shell));
    }
}

TEST_CASE("player: Play pressed while new addresses are asked for: the spinner is back once the rest was shown") {
    Shell shell;
    playUntilCut(shell, 137, 7000);
    playFor(shell, 300);
    REQUIRE(spins(shell));
    shell.press(Action::Confirm);
    playFor(shell, 2000);  // under a second of picture was left, then the sound goes on alone
    CHECK(framesWithoutSpinner(shell, 1500) == 0);
    shell.press(Action::Confirm);  // paused by hand: it does not come and go with each press
    CHECK(framesWithoutSpinner(shell, 500) == 0);
}

TEST_CASE("player: Try again when nothing ever played: the spinner at once, until the picture") {
    Shell shell;
    shell.session.settings().sponsorBlock = false;
    for (const char* name : {"VISIONOS", "ANDROID_VR", "IOS", "ANDROID"}) {
        shell.youtube.setPlayer(name, R"({"playabilityStatus":{"status":"ERROR","reason":"Video unavailable"}})");
    }
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(shell.application->hasModal());
    CHECK_FALSE(spins(shell));
    shell.youtube.serveMedia("media/long.mp4");
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.delayPlayer(2000);
    shell.session.synchronous = false;
    pressAnywhere(shell, "Try again");
    shell.session.synchronous = true;
    CHECK(framesWithoutSpinner(shell, 1000) == 0);
    playFor(shell, 8000, [&] { return !spins(shell); });
    CHECK_FALSE(spins(shell));
    CHECK_FALSE(shell.application->hasModal());
}

TEST_CASE("player: paused by the user while the picture's file is dry: no spinner; played again, it is back") {
    Shell shell;
    playWithHeldRange(shell, "media/long.mp4", 137, 8000);
    playFor(shell, 6000, [&] { return spins(shell); });
    REQUIRE(spins(shell));
    shell.press(Action::Confirm);
    playFor(shell, 100);
    int spun = 0;
    playFor(shell, 700, [&] {
        spun += spins(shell) ? 1 : 0;
        return false;
    });
    CHECK(spun == 0);
    shell.press(Action::Confirm);
    playFor(shell, 1000, [&] { return spins(shell); });
    REQUIRE(spins(shell));
    CHECK(playFor(shell, 200) == 0);  // (its range is still held)
    playFor(shell, 9000, [&] { return !spins(shell); });
    REQUIRE_FALSE(spins(shell));
    CHECK(playFor(shell, 1000) > 5);
}

namespace {

// 720p chosen in the player that shows, its streams coming `delayMs` later from a worker.
void askQuality720(Shell& shell, int delayMs) {
    shell.press(Action::Down);
    pressAnywhere(shell, "Settings");
    pressAnywhere(shell, "Quality");
    shell.session.youtube().forgetStreams("dQw4w9WgXcQ");
    shell.youtube.delayPlayer(delayMs);
    shell.session.synchronous = false;
    pressAnywhere(shell, "720p");
    shell.session.synchronous = true;
    shell.press(Action::Back);
    shell.frames(3);
    REQUIRE_FALSE(shell.application->hasModal());
}

// `clip` playing, then another quality asked for.
void chooseQualityWhilePlaying(Shell& shell, const std::string& clip, int delayMs) {
    shell.session.settings().sponsorBlock = false;
    shell.session.settings().autoplay = false;
    shell.youtube.serveMedia(clip);
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 136, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);
    askQuality720(shell, delayMs);
}

}  // namespace

TEST_CASE("player: another quality: the picture goes on meanwhile; refused, it stops behind the error") {
    Shell shell;
    chooseQualityWhilePlaying(shell, "media/long.mp4", 1500);
    shell.youtube.refuseMedia(136);
    shell.youtube.refuseMedia(137);
    CHECK(playFor(shell, 1000) > 5);
    CHECK_FALSE(shell.application->hasModal());
    playFor(shell, 8000, [&] { return shell.application->hasModal(); });
    REQUIRE(shell.application->hasModal());
    playFor(shell, 300);
    CHECK(playFor(shell, 500) == 0);
}

TEST_CASE("player: the video ends while another quality is asked for: the player stays, the new streams play") {
    for (const app::RepeatMode repeat : {app::RepeatMode::Off, app::RepeatMode::Endless}) {
        CAPTURE(repeat == app::RepeatMode::Endless);
        Shell shell;
        shell.session.repeat = repeat;
        chooseQualityWhilePlaying(shell, "media/clip.mp4", 6000);
        playFor(shell, 5000);  // the clip lasts 4 s
        CHECK(shell.application->depth() == 2);
        CHECK_FALSE(shell.application->hasModal());
        playFor(shell, 8000, [&] { return asked(shell, "/media/136") >= 2; });
        CHECK(asked(shell, "/media/136") >= 2);
        CHECK(shell.application->depth() == 2);
        shell.press(Action::Down);
        playFor(shell, 100);
        CHECK(barPosition(shell) < 2);  // from where they were asked for, not from the end
        CHECK(shell.session.repeat == repeat);
    }
}

TEST_CASE("player: the video ends or is cut while another quality is asked for: the spinner over its last picture") {
    for (const bool cut : {false, true}) {
        CAPTURE(cut);
        Shell shell;
        if (cut) {
            shell.youtube.refuseMediaAfter(137, 2);  // some 3 s of picture, then the sound alone
        }
        chooseQualityWhilePlaying(shell, cut ? "media/long.mp4" : "media/clip.mp4", 7500);
        playFor(shell, 5200);  // the clip lasts 4 s
        CHECK(framesWithoutSpinner(shell, 1000) == 0);
    }
}

TEST_CASE("player: one picture a second while another quality is asked for: the spinner does not come and go") {
    Shell shell;
    chooseQualityWhilePlaying(shell, "media/slow.mp4", 5000);
    playFor(shell, 1300);  // (until the next picture)
    int spun = 0;
    CHECK(playFor(shell, 2500, [&] {
              spun += spins(shell) ? 1 : 0;
              return false;
          }) > 0);
    CHECK(spun == 0);
}

TEST_CASE("player: Down selects the timeline, Down again the icons, Up climbs back one level at a time") {
    Shell shell;
    openDemo(shell);
    shell.press(Action::Down);
    REQUIRE(focusedTimeline(shell) != nullptr);
    CHECK(focusedTimeline(shell)->selected());
    CHECK(shows(*shell.application, "Demo"));  // the bar shows with it
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK_FALSE(timelineOf(shell)->selected());
    shell.press(Action::Up);
    CHECK(focusedTimeline(shell) != nullptr);
    shell.press(Action::Up);
    picture(shell);
    CHECK(focusedTimeline(shell) == nullptr);
    CHECK(focusedIcon(shell) == nullptr);
    CHECK_FALSE(shows(*shell.application, "Demo"));
    shell.press(Action::Up);  // on the video alone, Up selects the timeline too
    CHECK(focusedTimeline(shell) != nullptr);
}

TEST_CASE("player: on the selected timeline, Left and Right seek; playing, the bar hides past its delay (1.8)") {
    Shell shell;
    openDemo(shell);
    shell.press(Action::Down);
    REQUIRE(focusedTimeline(shell) != nullptr);
    shell.press(Action::Confirm);  // play / pause, as on the video
    shell.press(Action::Right);
    CHECK(focusedTimeline(shell) != nullptr);  // Right seeks, it does not move the focus
    shell.frames(300);  // 5 s, more than the bar's 4 s
    picture(shell);
    CHECK(focusedTimeline(shell) == nullptr);  // the focus went back to the video
    CHECK_FALSE(shows(*shell.application, "Demo"));
}

// Down to see where the video is, then the d-pad or the left stick along the timeline: 1.6.0 put the focus on the
// icons there, where Left and Right only went from one icon to the next (only L1 / R1 sought)
TEST_CASE("player: with the bar brought up by Down, the d-pad and the left stick scrub along the timeline") {
    Shell shell;
    openDemo(shell);
    shell.press(Action::Down);
    CHECK(focusedTimeline(shell) != nullptr);
    CHECK(focusedIcon(shell) == nullptr);
    shell.press(Action::Right);
    shell.press(Action::Right);
    CHECK(shows(*shell.application, "0:03"));  // 2 s a press, held at the demo's last second
    shell.press(Action::Left);
    shell.press(Action::Left);
    CHECK(shows(*shell.application, "0:00"));
    CHECK_FALSE(shows(*shell.application, "0:03"));
    // the left stick pushed to the right and let go: a Right
    platform::EventTranslator translator;
    for (const Sint16 x : {Sint16{32767}, Sint16{0}}) {
        SDL_Event motion{};
        motion.type = SDL_CONTROLLERAXISMOTION;
        motion.caxis.axis = SDL_CONTROLLER_AXIS_LEFTX;
        motion.caxis.value = x;
        if (const auto event = translator.translate(motion)) {
            shell.application->handle(*event);
            shell.frames();
        }
    }
    CHECK(shows(*shell.application, "0:02"));  // 2 s on from the start
    CHECK(focusedIcon(shell) == nullptr);
}

TEST_CASE("player: Circle on the timeline or the icons hides everything and the video goes on; on the video it leaves") {
    Shell shell;
    openDemo(shell);
    shell.press(Action::Down);
    REQUIRE(focusedTimeline(shell) != nullptr);
    shell.press(Action::Back);
    picture(shell);
    CHECK(focusedTimeline(shell) == nullptr);
    CHECK_FALSE(shows(*shell.application, "Demo"));
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Down);
    shell.press(Action::Down);
    REQUIRE(focusedIcon(shell) != nullptr);
    shell.press(Action::Back);
    picture(shell);
    CHECK(focusedIcon(shell) == nullptr);
    CHECK(shell.application->videoSource() != nullptr);
    shell.press(Action::Back);  // on the video alone: it leaves
    CHECK(shell.application->videoSource() == nullptr);
}

TEST_CASE("player: the part already loaded shows without pre-load") {
    Shell shell;
    REQUIRE(shell.session.settings().preloadMinutes == 0);
    openDemo(shell);
    shell.press(Action::Down);
    for (int i = 0; i < 30; ++i) {
        picture(shell);
        shell.frames(1);
    }
    REQUIRE(timelineOf(shell) != nullptr);
    CHECK(timelineOf(shell)->loadedUntil() > 0);
}

// ---- repeat (1.8)

namespace {

// a playing video of a list (or a lone one), the bar hidden; the clip lasts 4 s
void playQueue(Shell& shell, std::size_t size, std::size_t index) {
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.settings().sponsorBlock = false;  // the fake's segment 0-5 s would skip the 4 s clip to its end
    const char* ids[] = {"dQw4w9WgXcQ", "jICmkF585LA", "9bZkp7q19f0"};
    auto list = std::make_shared<std::vector<youtube::Video>>();
    for (std::size_t i = 0; i < size; ++i) {
        youtube::Video video;
        video.id = ids[i];
        video.title = std::string("Video ") + ids[i];
        list->push_back(video);
    }
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openQueue(shell.session, list, index);
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);
    shell.press(Action::Down);
    shell.press(Action::Confirm);  // Play: tests open a video paused on its first picture
}

// how many times the player asked YouTube for this video's streams
std::size_t playerRequests(Shell& shell, const std::string& id) {
    std::size_t count = 0;
    for (const auto& r : shell.youtube.requestsTo("/youtubei/v1/player")) {
        count += r.body.find(id) != std::string::npos ? 1 : 0;
    }
    return count;
}

}  // namespace

TEST_CASE("player: repeat cycles its three states, its icon following") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);
    shell.press(Action::Down);
    shell.press(Action::Right);  // Play, then Repeat
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Repeat");
    CHECK(focusedIcon(shell)->icon() == ui::Icon::Repeat);
    CHECK(focusedIcon(shell)->dimmed());
    CHECK(shell.session.repeat == app::RepeatMode::Off);
    shell.press(Action::Confirm);
    shell.frames(3);
    REQUIRE(focusedIcon(shell) != nullptr);
    CHECK(focusedIcon(shell)->label() == "Repeat: endless");
    CHECK(focusedIcon(shell)->icon() == ui::Icon::Repeat);
    CHECK_FALSE(focusedIcon(shell)->dimmed());
    CHECK(shell.session.repeat == app::RepeatMode::Endless);
    shell.press(Action::Confirm);
    shell.frames(3);
    CHECK(focusedIcon(shell)->label() == "Repeat once");
    CHECK(focusedIcon(shell)->icon() == ui::Icon::RepeatOnce);
    CHECK_FALSE(focusedIcon(shell)->dimmed());
    CHECK(shell.session.repeat == app::RepeatMode::Once);
    shell.press(Action::Confirm);
    shell.frames(3);
    CHECK(focusedIcon(shell)->label() == "Repeat");
    CHECK(focusedIcon(shell)->icon() == ui::Icon::Repeat);
    CHECK(focusedIcon(shell)->dimmed());
    CHECK(shell.session.repeat == app::RepeatMode::Off);
}

// the harness shows a new player's first picture paused: that, after the end, is a video opened again
bool startedAgain(Shell& shell) {
    std::vector<ui::IconButton*> all;  // (the bar may be hidden by now)
    findViews<ui::IconButton>(*shell.application->top(), all);
    return !all.empty() && all.front()->label() == "Play";
}

namespace {

// a card of the suggestions, the first one focused (the player's row first)
void openSuggestions(Shell& shell) {
    shell.press(Action::Down);
    shell.press(Action::Down);
    shell.press(Action::Down);
    shell.frames(3);
    REQUIRE(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
}

std::size_t mediaRequests(Shell& shell) { return asked(shell, "/media/137") + asked(shell, "/media/140"); }

// The frame loop until the video plays again from its start by itself (`ms` at most). How many frames had the spinner,
// or no picture, from its end on; -1 when it did not start again. The suggestions are opened: the bar then stays, and
// tells the position at every frame.
int playIntoNextRound(Shell& shell, int ms) {
    if (!shows(*shell.application, "Suggestions")) {
        openSuggestions(shell);
    }
    double last = barPosition(shell);
    bool back = false;
    bool started = false;
    int without = 0;
    playFor(shell, ms, [&] {
        if (shell.application->videoSource() == nullptr) {
            return true;
        }
        const double at = barPosition(shell);
        back = back || at < last - 1;
        last = at;
        without += back && (spins(shell) || !picture(shell)) ? 1 : 0;
        started = back && at > 0.3;
        return started;
    });
    return started ? without : -1;
}

bool saysSkipped(Shell& shell) { return shell.application->toastText().rfind("Skipped", 0) == 0; }

// the video's place kept on the console: at its end, watched
bool keptAsWatched(Shell& shell) {
    const auto progress = shell.session.progress().find("dQw4w9WgXcQ");
    return progress && progress->position > 0 && progress->position == progress->duration;
}

}  // namespace

TEST_CASE("player: a lone video that repeats plays again from what is loaded: nothing read again, no spinner") {
    Shell shell;
    shell.session.repeat = app::RepeatMode::Endless;
    playQueue(shell, 1, 0);
    CHECK_FALSE(keptAsWatched(shell));
    const std::size_t before = mediaRequests(shell);
    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        CHECK(playIntoNextRound(shell, 9000) == 0);
        CHECK(keptAsWatched(shell));
    }
    CHECK(mediaRequests(shell) == before);
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 1);
    CHECK(shell.application->depth() == 2);  // the same player, still on
    CHECK(shell.session.repeat == app::RepeatMode::Endless);
}

TEST_CASE("player: a pre-loaded video that repeats stays loaded, its bar and its text at every frame" *
          doctest::skip(PLAYTUBE_SKIP_PRELOAD_TEST != 0)) {
    Shell shell;
    core::setDataRoot(shell.dir.path);
    shell.session.settings().preloadMinutes = app::kPreloadWhole;
    shell.session.repeat = app::RepeatMode::Endless;
    playQueue(shell, 1, 0);
    openSuggestions(shell);
    const auto loaded = [&] {
        return showsSomewhere(*shell.application, "Loaded") && !showsSomewhere(*shell.application, "%");
    };
    playFor(shell, 3000, loaded);
    const std::size_t before = mediaRequests(shell);
    int frames = 0;
    int less = 0;
    double last = 0;
    bool again = false;
    playFor(shell, 9000, [&] {
        const app::SegmentBar* bar = timelineOf(shell);
        ++frames;
        less += bar->loadedUntil() < 3.9 || !loaded() ? 1 : 0;
        again = again || bar->position() < last - 1;
        last = bar->position();
        return again && last > 1;
    });
    CHECK(again);
    CHECK(frames > 20);
    CHECK(less == 0);
    CHECK(mediaRequests(shell) == before);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    core::setDataRoot({});
}

TEST_CASE("player: a repeated video skips its sponsors again, one that ends it too") {
    Shell shell;
    shell.youtube.setSegments({{0, 5}, {14, 16}});
    shell.youtube.serveMedia("media/long.mp4");  // 16 s
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.repeat = app::RepeatMode::Endless;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);
    openSuggestions(shell);
    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        playFor(shell, 6000, [&] { return barPosition(shell) > 7; });  // (from 5: long enough to be repeated)
        REQUIRE(barPosition(shell) > 7);
        shell.press(Action::Up);
        shell.press(Action::Up);
        shell.press(Action::R1);  // into the last one: the end
        openSuggestions(shell);
        bool back = false;
        double from = 0;
        playFor(shell, 6000, [&] {
            const double at = barPosition(shell);
            back = back || (from > 10 && at < 9);
            from = at;
            return back && at > 0.1;
        });
        CHECK(back);
        CHECK(from >= 4.9);  // the first one was skipped again
        CHECK(from < 7);
    }
    CHECK(shell.application->depth() == 2);
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 1);
}

TEST_CASE("player: a resumed video that repeats is opened again from its start, then plays again from what is loaded") {
    Shell shell;
    shell.session.progress().set("dQw4w9WgXcQ", 32, 64, shell.session.now());
    shell.session.settings().sponsorBlock = false;
    shell.session.settings().speedPercent = 200;
    shell.session.repeat = app::RepeatMode::Endless;
    shell.youtube.serveMedia("media/minute.mp4");
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    const auto toItsEnd = [&] {  // two seconds of it, then its last one
        shell.press(Action::Confirm);
        playFor(shell, 1200);
        for (int i = 0; i < 7; ++i) {
            shell.press(Action::R1);
        }
    };
    toItsEnd();
    playFor(shell, 6000, [&] { return startedAgain(shell); });
    REQUIRE(startedAgain(shell));
    shell.press(Action::Down);
    playFor(shell, 100);
    CHECK(barPosition(shell) < 1);
    shell.press(Action::Up);
    toItsEnd();
    const std::size_t before = mediaRequests(shell);
    CHECK(playIntoNextRound(shell, 6000) == 0);
    CHECK(mediaRequests(shell) == before);
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 1);
}

TEST_CASE("player: a resumed video that ends does not say that it skips the sponsor of its start") {
    Shell shell;
    shell.session.progress().set("dQw4w9WgXcQ", 32, 64, shell.session.now());
    shell.session.settings().autoplay = false;
    shell.youtube.serveMedia("media/minute.mp4");
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");  // (the fake's sponsor: 0-5 s)
    shell.frames(10);
    REQUIRE(picture(shell));
    for (int i = 0; i < 4; ++i) {
        shell.press(Action::R1);  // to the last second
    }
    playFor(shell, 800);
    shell.press(Action::Confirm);
    playFor(shell, 6000, [&] { return shell.application->videoSource() == nullptr; });
    CHECK(shell.application->videoSource() == nullptr);
    CHECK_FALSE(saysSkipped(shell));  // (closed at its end, the video has no position, told as 0)
}

TEST_CASE("player: another quality asked for as a repeated video ends: the new one goes on there, not from the start") {
    enum class Case { Resumed, LateSponsor, Jump };  // a sponsor at 0:00 not met in this round, or a jump of the user's
    for (const Case run : {Case::Resumed, Case::LateSponsor, Case::Jump}) {
        CAPTURE(static_cast<int>(run));
        Shell shell;
        if (run == Case::Resumed) {  // (else loaded whole: the player holds it at its end)
            shell.session.progress().set("dQw4w9WgXcQ", 32, 64, shell.session.now());
        }
        shell.session.settings().sponsorBlock = run != Case::Jump;  // (the fake's part: 0-5 s)
        shell.session.repeat = app::RepeatMode::Endless;
        shell.youtube.serveMedia("media/minute.mp4");
        shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 136, 140}));
        shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
        if (run == Case::LateSponsor) {  // told once the user has jumped over it
            shell.youtube.delaySegments(1000);
            shell.session.synchronous = false;
        }
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        if (run == Case::LateSponsor) {
            playFor(shell, 5000, [&] { return picture(shell); });
            shell.press(Action::Confirm);  // paused, as the tests' player is
        }
        REQUIRE(picture(shell));
        for (int i = 0; i < 7; ++i) {
            shell.press(Action::R1);  // to the last second
        }
        playFor(shell, run == Case::LateSponsor ? 2000 : 800);
        CHECK_FALSE(saysSkipped(shell));
        shell.press(Action::Confirm);
        askQuality720(shell, 3500);
        shell.press(Action::Down);
        playFor(shell, 100);
        REQUIRE(barPosition(shell) > 62);
        bool skipped = false;
        playFor(shell, 2000, [&] {  // it ends meanwhile
            skipped = skipped || saysSkipped(shell);
            return false;
        });
        CHECK_FALSE(skipped);
        if (run == Case::Jump) {
            shell.press(Action::L1);
        }
        playFor(shell, 6000, [&] { return asked(shell, "/media/136") >= 2; });
        REQUIRE(asked(shell, "/media/136") >= 2);
        shell.press(Action::Down);
        playFor(shell, 100);
        CHECK(barPosition(shell) > 62);
    }
}

TEST_CASE("player: repeat on, a jump past the loaded part, both files refused there: new addresses, not the end") {
    Shell shell;
    shell.session.settings().sponsorBlock = false;
    shell.session.repeat = app::RepeatMode::Endless;
    shell.youtube.serveMedia("media/long.mp4");  // 16 s
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.holdRangeAt(200000, 1500, 137);  // on their way when the addresses die: nothing refused before the jump
    shell.youtube.holdRangeAt(200001, 1500, 140);
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);
    playFor(shell, 600);
    shell.youtube.refuseMediaAfter(137, 0);
    shell.youtube.refuseMediaAfter(140, 0);
    const std::size_t before = asked(shell, "/youtubei/v1/player");
    shell.youtube.delayPlayer(800);
    shell.session.synchronous = false;
    shell.press(Action::Right);  // past the first range (some 3 s), and more than ten seconds before the end
    shell.press(Action::Right);
    const auto over = [&] { return shell.application->hasModal() || shell.application->videoSource() == nullptr; };
    playFor(shell, 5000, [&] { return asked(shell, "/youtubei/v1/player") > before || over(); });
    CHECK(asked(shell, "/youtubei/v1/player") > before);
    shell.youtube.refuseMediaAfter(137, 1000);
    shell.youtube.refuseMediaAfter(140, 1000);
    shell.session.synchronous = true;
    const std::size_t media = asked(shell, "/media/137");
    playFor(shell, 6000, [&] { return asked(shell, "/media/137") >= media + 2 || over(); });
    REQUIRE_FALSE(over());
    CHECK_FALSE(keptAsWatched(shell));
    CHECK(shell.session.repeat == app::RepeatMode::Endless);
    shell.press(Action::Down);
    playFor(shell, 100);
    CHECK(barPosition(shell) > 0.3);  // from the jump's target, or from where it was made if all was over at once
    CHECK(barPosition(shell) < 6);
}

TEST_CASE("player: the repeat button pressed in the video's last second counts, on or off") {
    for (const bool on : {true, false}) {
        CAPTURE(on);
        Shell shell;
        shell.session.settings().sponsorBlock = false;
        shell.session.settings().autoplay = false;
        shell.session.repeat = on ? app::RepeatMode::Off : app::RepeatMode::Endless;
        shell.youtube.serveMedia("media/long.mp4");
        shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
        shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
        app::openVideo(shell.session, "dQw4w9WgXcQ");
        shell.frames(10);
        REQUIRE(picture(shell));
        shell.press(Action::Confirm);
        playFor(shell, 2500);  // (long enough to be repeated)
        shell.press(Action::Confirm);  // paused, then to the last second
        shell.press(Action::R1);
        shell.press(Action::R1);
        playFor(shell, 1000);
        shell.press(Action::Down);
        REQUIRE(barPosition(shell) > 14.5);
        const std::size_t before = mediaRequests(shell);
        pressAnywhere(shell, on ? "Repeat" : "Repeat: endless");
        if (!on) {
            pressAnywhere(shell, "Repeat once");
        }
        REQUIRE(shell.session.repeat == (on ? app::RepeatMode::Endless : app::RepeatMode::Off));
        pressAnywhere(shell, "Play");
        if (on) {
            CHECK(playIntoNextRound(shell, 6000) == 0);
        } else {
            playFor(shell, 6000, [&] { return shell.application->videoSource() == nullptr; });
            CHECK(shell.application->videoSource() == nullptr);
        }
        CHECK(mediaRequests(shell) == before);
    }
}

TEST_CASE("player: signed in, each round of a repeated video goes into the account's history as watched") {
    Shell shell;
    signIn(shell);
    shell.session.settings().speedPercent = 200;
    shell.session.repeat = app::RepeatMode::Endless;
    playQueue(shell, 1, 0);
    CHECK(playIntoNextRound(shell, 9000) == 0);
    CHECK(playIntoNextRound(shell, 9000) == 0);
    shell.press(Action::Back);
    shell.press(Action::Back);
    shell.press(Action::Back);
    REQUIRE(shell.application->videoSource() == nullptr);
    CHECK(shell.youtube.requestsTo("/api/stats/playback").size() == 1);
    int whole = 0;
    std::string reports;
    for (const auto& part : shell.youtube.requestsTo("/api/stats/watchtime")) {
        reports += part.target + "\n";
        const auto value = [&part](const char* key) {
            const std::size_t at = part.target.find(key);
            return at == std::string::npos ? -1.0 : std::atof(part.target.c_str() + at + 4);
        };
        // (its end is the sound's, a little after 4 s)
        whole += value("&st=") >= 0 && value("&st=") < 1 && value("&et=") > 3 && value("&et=") < 4.2 ? 1 : 0;
    }
    CAPTURE(reports);
    CHECK(whole == 2);
}

TEST_CASE("player: repeat once plays the video once more, then the button is off") {
    Shell shell;
    shell.session.settings().autoplay = false;
    shell.session.repeat = app::RepeatMode::Once;
    playQueue(shell, 1, 0);
    CHECK(playIntoNextRound(shell, 9000) == 0);
    CHECK(shell.session.repeat == app::RepeatMode::Once);  // the "1" stays through the replay
    const std::size_t before = mediaRequests(shell);
    playFor(shell, 9000, [&] { return shell.application->videoSource() == nullptr; });
    CHECK(shell.application->videoSource() == nullptr);  // after the second end the player ends as usual
    CHECK(mediaRequests(shell) == before);
    CHECK(shell.session.repeat == app::RepeatMode::Off);
}

TEST_CASE("player: repeat on a playlist goes back to its first video after the last, autoplay off") {
    Shell shell;
    shell.session.settings().autoplay = false;
    shell.session.repeat = app::RepeatMode::Endless;
    playQueue(shell, 2, 1);  // its last video
    REQUIRE(playerRequests(shell, "jICmkF585LA") == 1);
    bool first = false;
    for (int i = 0; i < 1500 && !first; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
        picture(shell);
        first = playerRequests(shell, "dQw4w9WgXcQ") > 0;
    }
    CHECK(first);
    CHECK(shell.application->videoSource() != nullptr);
    CHECK(shell.session.repeat == app::RepeatMode::Endless);  // kept from one video of the list to the next
    shell.press(Action::Back);
    shell.press(Action::Back);
}

namespace {

bool sameColor(ui::Color a, ui::Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

}  // namespace

TEST_CASE("player: a playlist's Shuffle plays a mixed list, and the repeat goes through that order again") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.settings().sponsorBlock = false;  // the fake's segment would skip the 4 s clip to its end
    shell.session.settings().autoplay = false;
    shell.session.repeat = app::RepeatMode::Endless;
    youtube::Video playlist;
    playlist.playlist = true;
    playlist.id = "PLaklDK5Yxuss";
    app::openPlaylist(shell.session, playlist);
    shell.frames(5);
    auto* grid = findView<ui::Grid>(*shell.application->top());
    REQUIRE(grid != nullptr);
    const std::vector<youtube::Video> listed = static_cast<app::VideosSource*>(grid->source())->videos();
    REQUIRE(listed.size() > 2);
    shell.session.random.seed(3);
    std::mt19937 copy = shell.session.random;
    std::vector<std::string> expected;
    for (const youtube::Video& video : app::shuffled(listed, copy)) {
        expected.push_back(video.id);
    }
    REQUIRE(expected.front() != listed.front().id);
    expected.push_back(expected.front());  // then round again, in the same order
    ui::View* play = findPressable(shell.application->root(), "Play all");
    ui::View* shuffle = findPressable(shell.application->root(), "Shuffle");
    REQUIRE(play != nullptr);
    REQUIRE(shuffle != nullptr);
    CHECK(shell.application->focus().focused() == play);  // the page's first focus stays
    CHECK(sameColor(shuffle->background, ui::theme().control));
    shell.press(Action::Right);
    REQUIRE(shell.application->focus().focused() == shuffle);
    CHECK(sameColor(play->background, ui::theme().control));  // neutral once the focus left it
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Down);
    shell.press(Action::Down);
    shell.press(Action::Confirm);  // Play: tests open a video paused on its first picture
    std::vector<std::string> played;
    for (int i = 0; i < 6000 && played.size() < expected.size(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
        picture(shell);
        if (startedAgain(shell)) {
            shell.press(Action::Confirm);
        }
        played.clear();
        for (const auto& request : shell.youtube.requestsTo("/youtubei/v1/player")) {
            for (const youtube::Video& video : listed) {
                if (request.body.find(video.id) != std::string::npos && (played.empty() || played.back() != video.id)) {
                    played.push_back(video.id);
                }
            }
        }
    }
    CHECK(played == expected);
    shell.press(Action::Back);
    shell.press(Action::Back);
}

TEST_CASE("player: Up from a playlist's first video reaches Play all, not the button beside it") {
    Shell shell;
    youtube::Video playlist;
    playlist.playlist = true;
    playlist.id = "PLaklDK5Yxuss";
    app::openPlaylist(shell.session, playlist);
    shell.frames(5);
    ui::View* play = findPressable(shell.application->root(), "Play all");
    REQUIRE(play != nullptr);
    shell.press(Action::Down);
    REQUIRE(dynamic_cast<app::VideoCard*>(shell.application->focus().focused()) != nullptr);
    shell.press(Action::Up);
    CHECK(shell.application->focus().focused() == play);
}

namespace {

// a playlist's page as the fake serves it: one tile per id, a live for "live…", more pages after it when `more`
std::string playlistTiles(const std::vector<std::string>& ids, bool more = false) {
    std::string tiles;
    for (const std::string& id : ids) {
        const bool live = id.rfind("live", 0) == 0;
        tiles += std::string(tiles.empty() ? "" : ",") +
                 R"({"tileRenderer":{"contentType":"TILE_CONTENT_TYPE_VIDEO","contentId":")" + id +
                 R"(","metadata":{"tileMetadataRenderer":{"title":{"simpleText":")" + id +
                 R"("}}},"header":{"tileHeaderRenderer":{"thumbnailOverlays":[{"thumbnailOverlayTimeStatusRenderer":)" +
                 (live ? R"({"style":"LIVE"})" : R"({"text":{"simpleText":"2:39"},"style":"DEFAULT"})") + "}]}}}}";
    }
    const std::string next = more ? R"(,"continuations":[{"nextContinuationData":{"continuation":"next"}}])" : "";
    return R"({"contents":{"playlistVideoListRenderer":{"contents":[)" + tiles + "]" + next + "}}}";
}

void openFakePlaylist(Shell& shell) {
    youtube::Video playlist;
    playlist.playlist = true;
    playlist.id = "PLaklDK5Yxuss";
    app::openPlaylist(shell.session, playlist);
    shell.frames(5);
}

}  // namespace

TEST_CASE("player: a playlist with fewer than two videos to play has no Shuffle") {
    Shell shell;
    SUBCASE("one video") { shell.youtube.setPlaylist(playlistTiles({"aaaaaaaaaaa"})); }
    SUBCASE("a video and a live") { shell.youtube.setPlaylist(playlistTiles({"aaaaaaaaaaa", "liveaaaaaaa"})); }
    openFakePlaylist(shell);
    CHECK(findPressable(shell.application->root(), "Play all") != nullptr);
    CHECK(findPressable(shell.application->root(), "Shuffle") == nullptr);
}

TEST_CASE("player: a playlist's Shuffle leaves the lives out, so the mixed list goes on") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.youtube.setPlaylist(playlistTiles({"aaaaaaaaaaa", "liveaaaaaaa", "bbbbbbbbbbb", "ccccccccccc"}));
    openFakePlaylist(shell);
    auto* grid = findView<ui::Grid>(*shell.application->top());
    REQUIRE(grid != nullptr);
    const std::vector<youtube::Video> listed = static_cast<app::VideosSource*>(grid->source())->videos();
    REQUIRE(listed.size() == 4);
    REQUIRE(listed[1].live);
    unsigned seed = 0;  // one that would draw the live first
    for (;; ++seed) {
        REQUIRE(seed < 1000);
        std::mt19937 trial(seed);
        if (app::shuffled(listed, trial).front().live) {
            break;
        }
    }
    shell.session.random.seed(seed);
    std::mt19937 copy = shell.session.random;
    std::vector<youtube::Video> played = listed;
    played.erase(played.begin() + 1);
    std::vector<std::string> expected;
    for (const youtube::Video& video : app::shuffled(played, copy)) {
        expected.push_back(video.id);
    }
    pressAnywhere(shell, "Shuffle");
    shell.frames(10);
    REQUIRE(picture(shell));
    const auto players = shell.youtube.requestsTo("/youtubei/v1/player");
    REQUIRE_FALSE(players.empty());
    CHECK(players.front().body.find(expected.front()) != std::string::npos);
    for (int i = 0; i < 3; ++i) {  // the timeline, the row, then the cards of what plays next
        shell.press(Action::Down);
        shell.frames(3);
    }
    std::vector<ui::VirtualList*> lists;
    findViews<ui::VirtualList>(*shell.application->top(), lists);
    std::vector<std::string> next;
    for (ui::VirtualList* list : lists) {
        if (auto* source = dynamic_cast<app::VideosSource*>(list->source())) {
            for (const youtube::Video& video : source->videos()) {
                next.push_back(video.id);
            }
        }
    }
    CHECK(std::find(next.begin(), next.end(), "liveaaaaaaa") == next.end());
    REQUIRE(next.size() >= 2);  // the rest of the list first, then what YouTube relates to the video
    next.resize(2);
    CHECK(next == std::vector<std::string>(expected.begin() + 1, expected.end()));
    shell.press(Action::Back);
    shell.press(Action::Back);
    shell.press(Action::Back);
}

TEST_CASE("player: Shuffle appears when a later page brings a second video, the focus staying put") {
    Shell shell;
    shell.youtube.setPlaylist(playlistTiles({"aaaaaaaaaaa"}, true), playlistTiles({"bbbbbbbbbbb", "ccccccccccc"}));
    openFakePlaylist(shell);
    REQUIRE(findPressable(shell.application->root(), "Shuffle") == nullptr);  // one video so far
    shell.press(Action::Down);  // on the only card, near the end: the next page is asked for
    shell.frames(5);
    auto* card = dynamic_cast<app::VideoCard*>(shell.application->focus().focused());
    REQUIRE(card != nullptr);
    std::vector<std::string> labels;
    texts(*card, labels);
    CHECK(std::find(labels.begin(), labels.end(), "aaaaaaaaaaa") != labels.end());
    CHECK(findPressable(shell.application->root(), "Shuffle") != nullptr);
    shell.press(Action::Up);
    CHECK(shell.application->focus().focused() == findPressable(shell.application->root(), "Play all"));
}

TEST_CASE("player: a Short has no repeat button") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    youtube::Video only;
    only.id = "dQw4w9WgXcQ";
    only.isShort = true;
    app::openShorts(shell.session, std::make_shared<const std::vector<youtube::Video>>(1, only), 0);
    shell.frames(10);
    std::vector<ui::IconButton*> all;
    findViews<ui::IconButton>(*shell.application->top(), all);
    REQUIRE_FALSE(all.empty());
    for (const ui::IconButton* icon : all) {
        CHECK(icon->label().rfind("Repeat", 0) == std::string::npos);
    }
    shell.press(Action::Back);
}

TEST_CASE("player: an error turns the repeat off") {
    Shell shell;
    shell.session.repeat = app::RepeatMode::Endless;
    app::openVideo(shell.session, "dQw4w9WgXcQ");  // refused by every client
    shell.frames(10);
    REQUIRE(shell.application->hasModal());
    CHECK(shell.session.repeat == app::RepeatMode::Off);
    shell.press(Action::Back);
    shell.frames(3);
}

TEST_CASE("player: leaving the player turns the repeat off") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.repeat = app::RepeatMode::Once;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    CHECK(shell.session.repeat == app::RepeatMode::Once);  // it lasts while the player plays
    shell.press(Action::Back);  // on the video alone: it leaves
    shell.frames(3);
    CHECK(shell.application->videoSource() == nullptr);
    CHECK(shell.session.repeat == app::RepeatMode::Off);
}

// ---- repeat, fix round 1

namespace {

// plays on whatever the harness paused on a first picture, until the player is left (or `limit` frames)
bool playUntilLeft(Shell& shell, int limit) {
    for (int i = 0; i < limit && shell.application->videoSource() != nullptr; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
        picture(shell);
        if (shell.application->videoSource() != nullptr && startedAgain(shell)) {
            shell.press(Action::Confirm);
        }
    }
    return shell.application->videoSource() == nullptr;
}

const ui::IconButton* repeatButton(Shell& shell) {
    std::vector<ui::IconButton*> all;
    findViews<ui::IconButton>(*shell.application->top(), all);
    for (const ui::IconButton* icon : all) {
        if (icon->label().rfind("Repeat", 0) == 0) {
            return icon;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("player: a related suggestion turns the repeat off, and its player shows it off") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.repeat = app::RepeatMode::Endless;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    openSuggestions(shell);
    shell.press(Action::Confirm);
    shell.frames(10);
    REQUIRE(playerRequests(shell, "dQw4w9WgXcQ") == 1);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() == 2);  // the other video's
    CHECK(shell.session.repeat == app::RepeatMode::Off);
    const ui::IconButton* button = repeatButton(shell);
    REQUIRE(button != nullptr);
    CHECK(button->label() == "Repeat");
    CHECK(button->dimmed());
    shell.press(Action::Back);
    shell.press(Action::Back);
}

TEST_CASE("player: a card of the same list keeps the repeat") {
    Shell shell;
    shell.session.repeat = app::RepeatMode::Endless;
    playQueue(shell, 3, 0);
    shell.press(Action::Confirm);  // (paused again by the first press of playQueue: pause, then play)
    shell.press(Action::Down);
    shell.press(Action::Down);
    openSuggestions(shell);
    shell.press(Action::Confirm);  // the first card: the list's second video
    shell.frames(10);
    CHECK(playerRequests(shell, "jICmkF585LA") == 1);
    CHECK(shell.session.repeat == app::RepeatMode::Endless);
    const ui::IconButton* button = repeatButton(shell);
    REQUIRE(button != nullptr);
    CHECK(button->label() == "Repeat: endless");
    CHECK_FALSE(button->dimmed());
    shell.press(Action::Back);
    shell.press(Action::Back);
}

TEST_CASE("player: repeat once on a list plays it whole once more, autoplay off, then the player ends as usual") {
    Shell shell;
    shell.session.settings().autoplay = false;
    shell.session.repeat = app::RepeatMode::Once;
    playQueue(shell, 2, 0);
    CHECK(playUntilLeft(shell, 6000));
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 2);
    CHECK(playerRequests(shell, "jICmkF585LA") == 2);
    CHECK(shell.session.repeat == app::RepeatMode::Off);
}

TEST_CASE("player: the repeat of a list skips what the list does not play (lives)") {
    Shell shell;
    shell.session.settings().autoplay = false;
    shell.session.repeat = app::RepeatMode::Endless;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.settings().sponsorBlock = false;
    auto list = std::make_shared<std::vector<youtube::Video>>();
    for (const char* id : {"dQw4w9WgXcQ", "jICmkF585LA", "9bZkp7q19f0"}) {
        youtube::Video video;
        video.id = id;
        video.title = id;
        video.live = std::string(id) == "jICmkF585LA";
        list->push_back(video);
    }
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openQueue(shell.session, list, 0);
    shell.frames(10);
    REQUIRE(picture(shell));
    bool third = false;
    for (int i = 0; i < 3000 && !third; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
        picture(shell);
        if (startedAgain(shell)) {
            shell.press(Action::Confirm);
        }
        third = playerRequests(shell, "9bZkp7q19f0") > 0;
    }
    CHECK(third);
    CHECK(playerRequests(shell, "jICmkF585LA") == 0);  // the live is never asked for
    shell.press(Action::Back);
    shell.press(Action::Back);
}

TEST_CASE("player: a repeated video whose addresses expired asks for new ones, and plays again") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    const auto expiring = [&](std::int64_t expiry) {
        std::string reply = shell.youtube.playerReply({137, 140});
        for (std::size_t at = 0; (at = reply.find("?clen=", at)) != std::string::npos; at += 1) {
            reply.replace(at, 1, "?expire=" + std::to_string(expiry) + "&");
        }
        return reply;
    };
    const std::int64_t opened = *shell.session.fixedClock;
    shell.youtube.setPlayer("VISIONOS", expiring(opened + 3600));  // an hour on
    shell.session.settings().sponsorBlock = false;
    shell.session.repeat = app::RepeatMode::Endless;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);  // plays: the addresses still work
    REQUIRE(playerRequests(shell, "dQw4w9WgXcQ") == 1);
    shell.session.fixedClock = opened + 7200;  // the clip plays on past their time
    shell.youtube.setPlayer("VISIONOS", expiring(opened + 90000));
    playFor(shell, 9000, [&] { return playerRequests(shell, "dQw4w9WgXcQ") >= 2 && startedAgain(shell); });
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 2);
    REQUIRE(startedAgain(shell));
    shell.press(Action::Confirm);
    CHECK(playIntoNextRound(shell, 9000) == 0);  // and the round after, from what is loaded
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 2);
}

TEST_CASE("player: a round that hardly plays ends the repeat, however long the one before it played") {
    Shell shell;
    shell.session.settings().autoplay = false;
    shell.session.settings().speedPercent = 200;
    shell.session.repeat = app::RepeatMode::Endless;
    shell.youtube.setSegments({{0, 15}});  // a second is left of the 16
    shell.youtube.serveMedia("media/long.mp4");
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    playFor(shell, 500);
    shell.press(Action::L1);  // back into the sponsor, which then plays
    playFor(shell, 500);
    shell.press(Action::Down);
    REQUIRE(barPosition(shell) < 6);
    pressAnywhere(shell, "Play");
    openSuggestions(shell);
    playFor(shell, 6000, [&] { return barPosition(shell) > 9; });
    REQUIRE(barPosition(shell) > 9);
    shell.press(Action::Up);
    shell.press(Action::Up);
    shell.press(Action::R1);
    openSuggestions(shell);
    CHECK(playIntoNextRound(shell, 6000) == 0);
    CHECK(shell.session.repeat == app::RepeatMode::Endless);
    playFor(shell, 6000, [&] { return shell.application->videoSource() == nullptr; });
    CHECK(shell.application->videoSource() == nullptr);  // the sponsor skipped, its last second is no round
    CHECK(shell.session.repeat == app::RepeatMode::Off);
}

TEST_CASE("player: a video that ends without playing (SponsorBlock covers it all) is not repeated") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));  // the fake's segment: 0-5 s
    shell.session.repeat = app::RepeatMode::Endless;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);
    CHECK(playUntilLeft(shell, 1000));
    CHECK(shell.session.repeat == app::RepeatMode::Off);
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 1);
}

TEST_CASE("player: after repeat once the next video is announced by its card, as usual") {
    Shell shell;
    youtube::Video queued;
    queued.id = "jICmkF585LA";
    queued.title = "Queued";
    shell.session.watchQueue().push_back(queued);
    shell.session.repeat = app::RepeatMode::Once;
    playQueue(shell, 1, 0);
    picture(shell);
    CHECK_FALSE(shows(*shell.application, "Up next"));  // the first time round the video starts again: no card
    CHECK(playIntoNextRound(shell, 9000) == 0);
    bool card = false;
    bool next = false;
    playFor(shell, 9000, [&] {
        card = card || shows(*shell.application, "Up next");
        next = playerRequests(shell, "jICmkF585LA") > 0;
        return next;
    });
    CHECK(card);  // the replay's last lap announces the queue's video
    CHECK(next);
    shell.press(Action::Back);
    shell.press(Action::Back);
}

// ---- repeat, the final review's fixes

TEST_CASE("player: ○ on the Up next card turns the repeat off, and the list does not go on") {
    Shell shell;
    shell.session.settings().autoplay = false;
    youtube::Video queued;  // (a card for a clip this short: the queue's rule; the repeat announces the list's next)
    queued.id = "9bZkp7q19f0";
    queued.title = "Queued";
    shell.session.watchQueue().push_back(queued);
    shell.session.repeat = app::RepeatMode::Endless;
    playQueue(shell, 2, 0);
    bool card = false;
    for (int i = 0; i < 1500 && !card; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
        picture(shell);
        card = shows(*shell.application, "Up next");
    }
    REQUIRE(card);
    shell.press(Action::Back);  // the card goes, and the repeat with it
    CHECK_FALSE(shows(*shell.application, "Up next"));
    CHECK(shell.session.repeat == app::RepeatMode::Off);
    const ui::IconButton* button = repeatButton(shell);
    REQUIRE(button != nullptr);
    CHECK(button->label() == "Repeat");
    CHECK(button->dimmed());
    CHECK(playUntilLeft(shell, 1500));  // the end: the player ends as usual
    CHECK(playerRequests(shell, "jICmkF585LA") == 0);
    CHECK(playerRequests(shell, "9bZkp7q19f0") == 0);
}

TEST_CASE("player: a list whose only playable video is the one playing repeats it in place, nothing asked again") {
    Shell shell;
    shell.session.settings().autoplay = false;
    shell.session.repeat = app::RepeatMode::Endless;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.settings().sponsorBlock = false;
    auto list = std::make_shared<std::vector<youtube::Video>>();
    for (const char* id : {"dQw4w9WgXcQ", "jICmkF585LA"}) {
        youtube::Video video;
        video.id = id;
        video.title = id;
        video.live = std::string(id) == "jICmkF585LA";  // the list does not play it
        list->push_back(video);
    }
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openQueue(shell.session, list, 0);
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.press(Action::Confirm);  // on the video: plays
    CHECK(playIntoNextRound(shell, 9000) == 0);
    CHECK(playIntoNextRound(shell, 9000) == 0);
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 1);
    CHECK(shell.youtube.requestsTo("/youtubei/v1/player").size() == 1);
    CHECK(shell.session.repeat == app::RepeatMode::Endless);
    shell.press(Action::Back);
    shell.press(Action::Back);
}

TEST_CASE("player: a pause longer than the repeat's minimum, then an end at once, is not repeated") {
    Shell shell;
    shell.youtube.servePlayableMedia();
    shell.youtube.setPlayer("VISIONOS", shell.youtube.playerReply({137, 140}));
    shell.session.settings().sponsorBlock = false;
    shell.session.repeat = app::RepeatMode::Endless;
    shell.application->replace(app::makeTab(shell.session, app::Tab::Settings));
    app::openVideo(shell.session, "dQw4w9WgXcQ");
    shell.frames(10);
    REQUIRE(picture(shell));
    shell.frames(240);  // paused on its first picture for 4 s, far more than the repeat's minimum
    shell.press(Action::Right);  // to the clip's last second
    shell.press(Action::Right);
    shell.press(Action::Right);
    shell.frames(3);
    shell.press(Action::Confirm);  // plays: the end comes at once
    CHECK(playUntilLeft(shell, 1000));
    CHECK(shell.session.repeat == app::RepeatMode::Off);
    CHECK(playerRequests(shell, "dQw4w9WgXcQ") == 1);
}
