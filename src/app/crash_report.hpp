#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/crash_log.hpp"

namespace playtube::app {

// What the report says of the console; firmware "" when it is not known.
struct ConsoleInfo {
    std::string firmware;
    bool proMode = false;
};

// The longest link put in a QR code that a phone still reads from across a room.
constexpr std::size_t kMaxReportLink = 1200;
// The stack addresses given: the nearest calls are what tells where the app was; more would only shrink the
// code's modules on the screen.
constexpr std::size_t kMaxReportStack = 24;

// The address of a new GitHub issue, filled in with the crash: the app's version, the console's firmware and mode,
// the signal, the faulting address, and where the app was (the instruction and the stack's code addresses, each
// made relative to where the app was loaded). Nothing else: no log, server, account or title. At most
// kMaxReportLink characters: the stack list is shortened to fit, always at a whole address.
std::string crashIssueLink(const core::CrashRecord& record, const ConsoleInfo& console);

struct Settings;

// A crash to offer: the link, and where crash.txt ends (settings.crashSeen once the user has answered).
struct CrashOfferInfo {
    std::string link;
    std::int64_t end = 0;
};

// At a start: `crashText` is crash.txt as it is now. Answers the crash to offer when one was recorded after
// settings.crashSeen by this major.minor or a later one and the offers are on; settings.crashSeen then stays where
// it is until the dialog is shown (the app closed before that: offered at the next start).
// With nothing to offer, crashSeen moves to the end of the text and `changed` says the settings need saving.
std::optional<CrashOfferInfo> takeCrashReport(Settings& settings, std::string_view crashText, const ConsoleInfo& console,
                                              bool& changed);

}  // namespace playtube::app
