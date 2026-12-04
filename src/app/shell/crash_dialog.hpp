#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "app/crash_report.hpp"
#include "app/shell/session.hpp"
#include "ui/application.hpp"

namespace playtube::app {

// crash.txt (`crashText`, "" when there is none) looked at, at a start: the link to offer when it holds a crash not
// seen yet (app::takeCrashReport); saves the settings when they changed.
std::optional<CrashOfferInfo> newCrashReport(AppSession& session, std::string_view crashText, const ConsoleInfo& console);

// "It seems Playtube has crashed" with a QR code of the offer's link (a GitHub issue filled in with where it
// stopped), over the screen shown. Showing it passes the crash for good: it is never offered again. "Done" and
// "Not now" close it (the next crash will be offered); "Don't ask again" turns the offers off (Settings › About
// turns them back on).
void showCrashDialog(AppSession& session, const CrashOfferInfo& offer);

// Both at once; answers whether the dialog was shown.
bool offerCrashReport(AppSession& session, std::string_view crashText, const ConsoleInfo& console);

// The dialog belongs to the screen under it and goes with it, and a start goes through several screens (the start
// screen, then the servers or the home): the offer waits until the same screen has been there for a second and a
// half with no dialog open, then shows once. tick() once a frame; true on the frame it shows.
class CrashOffer {
public:
    static constexpr int kSettledFrames = 90;
    explicit CrashOffer(std::optional<CrashOfferInfo> offer) : offer_(std::move(offer)) {}
    bool tick(ui::Application& application, AppSession& session);
    bool waiting() const { return offer_.has_value(); }

private:
    std::optional<CrashOfferInfo> offer_;
    const ui::Screen* screen_ = nullptr;
    int frames_ = 0;
};

}  // namespace playtube::app
