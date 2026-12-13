#include <doctest/doctest.h>

#include <algorithm>
#include <string>

#include "app/crash_report.hpp"
#include "app/settings.hpp"

using namespace playtube;

namespace {
core::CrashRecord record() {
    core::CrashRecord r;
    r.version = "1.3.0";
    r.signal = 11;
    r.base = 0x400000;
    r.address = 0x10;
    r.instruction = 0x40008f;
    r.stack = {0x1474925, 0x400050};
    return r;
}
}  // namespace

TEST_CASE("crash report: the link opens a new issue of the repository with the version, the signal and where") {
    const std::string link = app::crashIssueLink(record(), {"13.52", false});
    CHECK(link.rfind("https://github.com/LowganDev/PlaytubePS4/issues/new?title=Crash%20in%20Playtube%201.3.0&body=", 0) == 0);
    // the question comes first, with room to answer, then a rule and the details
    CHECK(link.find("&body=What%20were%20you%20doing%20when%20Playtube%20crashed%3F%20Write%20it%20here%3A%0A%0A%0A%0A---%0APlaytube%201.3.0%0A") !=
          std::string::npos);
    CHECK(link.find("Playtube%201.3.0%0A") != std::string::npos);
    CHECK(link.find("Firmware%2013.52%0A") != std::string::npos);
    CHECK(link.find("base%20mode%0A") != std::string::npos);
    CHECK(link.find("Signal%2011%0A") != std::string::npos);
    CHECK(link.find("Fault%20address%200x10%0A") != std::string::npos);
    CHECK(link.find("At%200x8f%0A") != std::string::npos);                 // relative to the base
    CHECK(link.find("Stack%200x1074925%200x50") != std::string::npos);
    CHECK(link.find(' ') == std::string::npos);
    CHECK(link.find('\n') == std::string::npos);
    CHECK(link.find('#') == std::string::npos);
}

TEST_CASE("crash report: PS4 Pro mode is said, an unknown firmware is left out") {
    const std::string link = app::crashIssueLink(record(), {"", true});
    CHECK(link.find("Firmware") == std::string::npos);
    CHECK(link.find("PS4%20Pro%20mode%0A") != std::string::npos);
}

TEST_CASE("crash report: characters that would break the link are encoded") {
    core::CrashRecord r = record();
    r.version = "1.3 #&=?%+";
    const std::string link = app::crashIssueLink(r, {"1&2", false});
    const std::string query = link.substr(link.find('?') + 1);
    // only the two separators of the two parameters are left bare
    CHECK(std::count(query.begin(), query.end(), '&') == 1);
    CHECK(std::count(query.begin(), query.end(), '=') == 2);
    CHECK(query.find('#') == std::string::npos);
    CHECK(query.find('+') == std::string::npos);
    CHECK(query.find("%23%26%3D%3F%25%2B") != std::string::npos);
}

TEST_CASE("crash report: at most 24 stack addresses are given, the nearest ones") {
    core::CrashRecord r = record();
    r.stack.clear();
    for (std::uint64_t i = 0; i < 64; ++i) {
        r.stack.push_back(0x400000 + 0x1000000 + i);
    }
    const std::string link = app::crashIssueLink(r, {"13.52", false});
    CHECK(link.size() <= 600);
    CHECK(link.find("0x1000000") != std::string::npos);   // the first
    CHECK(link.find("0x1000017") != std::string::npos);   // the 24th
    CHECK(link.find("0x1000018") == std::string::npos);   // not the 25th
}

TEST_CASE("crash report: an absurd version or firmware is cut, the link stays under the cap and whole") {
    core::CrashRecord r = record();
    r.version = std::string(900, 'v');
    r.stack.clear();
    for (std::uint64_t i = 0; i < 24; ++i) {
        r.stack.push_back(0x400000 + 0x1234567 + i * 0x1111);
    }
    const std::string link = app::crashIssueLink(r, {std::string(900, 'f'), false});
    CHECK(link.size() <= app::kMaxReportLink);
    CHECK(link.find(std::string(17, 'v')) == std::string::npos);
    CHECK(link.find(std::string(17, 'f')) == std::string::npos);
    const std::size_t last = link.rfind("0x");
    REQUIRE(last != std::string::npos);
    CHECK(link.substr(last).size() == 9);  // "0x" and seven digits: a whole address
}

TEST_CASE("crash report: addresses below the base are given as they are") {
    core::CrashRecord r = record();
    r.instruction = 0x1000;  // not in the app: no meaningless subtraction
    CHECK(app::crashIssueLink(r, {"", false}).find("At%200x1000%20(absolute)%0A") != std::string::npos);
}

namespace {
const std::string kNew =
    "crash: Playtube 1.3.0 time 1795980287 signal 11 base 0x400000 address 0x0 rip 0x40008f rsp 0x1 rbp 0x2\n"
    "context: 0x0\nstack: 0x1474925 0x400050\n";
const std::string kOld =
    "crash: Playtube 1.2.2 time 1795900000 signal 11 base 0x400000 address 0x0 rip 0x400096 rsp 0x1 rbp 0x2\n"
    "context: 0x0\nstack: 0x400050\n";
}  // namespace

TEST_CASE("crash report at start: a new crash is offered at each start until it is answered") {
    app::Settings settings;
    bool changed = false;
    const auto offer = app::takeCrashReport(settings, kNew, {"13.52", false}, changed);
    REQUIRE(offer.has_value());
    CHECK(offer->link.find("At%200x8f") != std::string::npos);
    CHECK(offer->end == static_cast<std::int64_t>(kNew.size()));
    CHECK_FALSE(changed);  // the app closed before the dialog was shown: nothing is passed
    CHECK(settings.crashSeen == 0);
    CHECK(app::takeCrashReport(settings, kNew, {"13.52", false}, changed).has_value());  // the next start: again
    settings.crashSeen = offer->end;  // the dialog was shown
    CHECK_FALSE(app::takeCrashReport(settings, kNew, {"13.52", false}, changed).has_value());
    CHECK_FALSE(changed);
}

TEST_CASE("crash report at start: a crash of a version before 1.3 is never offered") {
    app::Settings settings;
    bool changed = false;
    CHECK_FALSE(app::takeCrashReport(settings, kOld, {"", false}, changed).has_value());
    CHECK(changed);  // but it is passed for good
    CHECK(settings.crashSeen == static_cast<std::int64_t>(kOld.size()));
    const std::string both = kOld + kNew;
    const auto offer = app::takeCrashReport(settings, both, {"", false}, changed);
    REQUIRE(offer.has_value());  // a later crash of this version is
    CHECK(offer->link.find("Playtube%201.3.0") != std::string::npos);
}

TEST_CASE("crash report at start: with the offers turned off nothing shows, and the crash is still passed") {
    app::Settings settings;
    settings.crashReports = false;
    bool changed = false;
    CHECK_FALSE(app::takeCrashReport(settings, kNew, {"", false}, changed).has_value());
    CHECK(settings.crashSeen == static_cast<std::int64_t>(kNew.size()));
    settings.crashReports = true;
    CHECK_FALSE(app::takeCrashReport(settings, kNew, {"", false}, changed).has_value());  // not brought back
}

TEST_CASE("crash report at start: no file, a record cut in its first line, a file shorter than what was seen") {
    app::Settings settings;
    bool changed = false;
    CHECK_FALSE(app::takeCrashReport(settings, "", {"", false}, changed).has_value());
    CHECK_FALSE(changed);
    const std::string cut = kNew.substr(0, 40);
    CHECK_FALSE(app::takeCrashReport(settings, cut, {"", false}, changed).has_value());
    CHECK(settings.crashSeen == static_cast<std::int64_t>(cut.size()));
    // crash.txt was deleted, then a new crash was written: shorter than what was seen
    settings.crashSeen = 100000;
    const auto offer = app::takeCrashReport(settings, kNew, {"", false}, changed);
    REQUIRE(offer.has_value());
    CHECK(offer->end == static_cast<std::int64_t>(kNew.size()));
}

TEST_CASE("crash report: a fault address that is neither near zero nor in the app is not given") {
    core::CrashRecord r = record();
    r.address = 0x6d6f632e72657672;  // bytes of a text taken for a pointer: could be anything of the user's
    const std::string link = app::crashIssueLink(r, {"", false});
    CHECK(link.find("Fault%20address%20elsewhere%0A") != std::string::npos);
    CHECK(link.find("6d6f") == std::string::npos);
    r.address = 0x400123;  // inside the app: relative
    CHECK(app::crashIssueLink(r, {"", false}).find("Fault%20address%20app%2B0x123%0A") != std::string::npos);
    r.address = 0xfff;  // a null pointer and a small offset: as it is
    CHECK(app::crashIssueLink(r, {"", false}).find("Fault%20address%200xfff%0A") != std::string::npos);
}
