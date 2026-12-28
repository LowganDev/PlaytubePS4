#include <doctest/doctest.h>

#include <nanovg.h>

#include <algorithm>
#include <memory>
#include <string>

#include "app/shell/chrome.hpp"
#include "app/shell/comments_panel.hpp"
#include "app/shell/screens.hpp"
#include "render/nvg_sw.hpp"
#include "render/raster.hpp"
#include "support/shell_harness.hpp"
#include "ui/nvg_backend.hpp"

using namespace playtube;
using namespace playtube::test;

// "YouTube cannot be reached" is the longest of the error texts: it is read to its end wherever it shows.
namespace {

const char* kLanguages[] = {"en", "fr", "de", "es", "pt", "cs", "ru", "uk", "tr", "vi", "ja", "ko",
                            "zh-Hans", "zh-Hant", "ar"};

// a shell whose texts are measured with the app's fonts
struct RealShell : Shell {
    render::Surface surface{64, 64};
    NVGcontext* vg = render::createSoftwareCanvas(surface);
    ui::NanoVgText text{vg};
    RealShell() {
        REQUIRE(vg != nullptr);
        application.reset();
        application = std::make_unique<ui::Application>(ui::Application::Services{pool, mainQueue, text, nullptr});
    }
    ~RealShell() {
        application.reset();  // it measures with `text`, which draws on the canvas
        render::destroySoftwareCanvas(vg);
    }
    void speak(const char* language) {
        ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", language);
        REQUIRE(text.useFont(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/fonts", language, ui::theme().font));
    }
};

std::string message() { return app::errorText(core::makeError(core::ErrorKind::Network, "down")); }

std::string unspaced(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
    return s;
}

const ui::Label* labelWith(const ui::View& view, const std::string& text) {
    if (const auto* label = dynamic_cast<const ui::Label*>(&view); label != nullptr && label->text() == text) {
        return label;
    }
    for (const auto& child : view.children()) {
        if (const ui::Label* found = labelWith(*child, text)) {
            return found;
        }
    }
    return nullptr;
}

// every word of it is in the label's lines, and the label is on the screen
void checkWhole(const ui::View& under, ui::TextMetrics& metrics) {
    const ui::Label* label = labelWith(under, message());
    REQUIRE(label != nullptr);
    CHECK(label->visible);
    std::string drawn;
    for (const std::string& line : label->lines()) {
        drawn += line;
        CHECK(metrics.measure(line, label->style) <= label->frame.width + 0.5f);
    }
    CHECK(unspaced(drawn) == unspaced(message()));
    const ui::Rect frame = label->absoluteFrame();
    CHECK(frame.x >= 0);
    CHECK(frame.x + frame.width <= 1920);
    CHECK(frame.y + frame.height <= 1080);
}

}  // namespace

TEST_CASE("an unreachable YouTube: the whole message in the comments panel, in the 15 languages") {
    RealShell shell;
    for (const char* language : kLanguages) {
        CAPTURE(language);
        shell.speak(language);
        shell.application->showModal(std::make_unique<app::CommentsPanel>(
            "first", [](const std::string&, app::CommentsPanel::Done done) {
                done(core::makeError(core::ErrorKind::Network, "down"));
            }));
        shell.frames(3);
        checkWhole(shell.application->root(), shell.text);
        shell.application->closeModal();
        shell.frames(3);
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
}

TEST_CASE("an unreachable YouTube: the whole message on the sign-in screen, in the 15 languages") {
    RealShell shell;
    app::AppSession offline{testHttp(), shell.dir.path + "/offline.json", shell.dir.path + "/offline-account.json"};
    youtube::Endpoints nobody;
    nobody.youtube = nobody.oauthRevoke = "http://127.0.0.1:1";  // nothing listens there
    offline.startYoutube("en", nobody);
    offline.synchronous = true;
    for (const char* language : kLanguages) {
        CAPTURE(language);
        shell.speak(language);
        app::openSignIn(offline, {});
        shell.frames(3);
        checkWhole(shell.application->root(), shell.text);
        shell.application->pop();
        shell.frames(3);
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
}

TEST_CASE("an unreachable YouTube: the whole message of a page, in the 15 languages") {
    RealShell shell;
    for (const char* language : kLanguages) {
        CAPTURE(language);
        shell.speak(language);
        ui::Box column(ui::Axis::Column);
        column.padding = app::pagePadding();
        app::addMessage(column, message());
        column.place({0, 0, 1920, 1080}, shell.text);
        checkWhole(column, shell.text);
    }
    ui::translator().load(std::string(PLAYTUBE_SOURCE_DIR) + "/resources/i18n", "en");
}
