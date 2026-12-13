#include "app/crash_report.hpp"

#include "app/settings.hpp"

#include <cstdint>
#include <cstdio>

namespace playtube::app {

namespace {

constexpr char kNewIssue[] = "https://github.com/LowganDev/PlaytubePS4/issues/new";

std::string encode(const std::string& text) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        const bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') ||
                           byte == '-' || byte == '_' || byte == '.' || byte == '~' || byte == '(' || byte == ')';
        if (plain) {
            out += c;
        } else {
            out += '%';
            out += kHex[byte >> 4];
            out += kHex[byte & 0xF];
        }
    }
    return out;
}

std::string hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

}  // namespace

std::string crashIssueLink(const core::CrashRecord& record, const ConsoleInfo& console) {
    // inside the app: relative to where it was loaded (what the executable's addresses are); elsewhere: as it is
    const auto relative = [&record](std::uint64_t address) { return address >= record.base ? address - record.base : address; };
    // what was read from a file is not trusted to be short
    const std::string version = record.version.substr(0, 16);
    const std::string firmware = console.firmware.substr(0, 16);
    // first, where the reporter writes: the addresses alone do not tell what was on the screen
    std::string body = "What were you doing when Playtube crashed? Write it here:\n\n\n\n---\n";
    body += "Playtube " + version + "\n";
    if (!firmware.empty()) {
        body += "Firmware " + firmware + "\n";
    }
    body += console.proMode ? "PS4 Pro mode\n" : "base mode\n";
    body += "Signal " + std::to_string(record.signal) + "\n";
    // a null pointer and its small offsets as they are, an address in the app relative to it; any other could be
    // bytes of the user's data taken for a pointer, and is not given
    constexpr std::uint64_t kNearZero = 0x10000;
    constexpr std::uint64_t kAppSpan = std::uint64_t{256} << 20;
    std::string fault = "elsewhere";
    if (record.address < kNearZero) {
        fault = hex(record.address);
    } else if (record.address >= record.base && record.address - record.base < kAppSpan) {
        fault = "app+" + hex(record.address - record.base);
    }
    body += "Fault address " + fault + "\n";
    body += "At " + hex(relative(record.instruction)) + (record.instruction >= record.base ? "" : " (absolute)") + "\n";
    std::string link = std::string(kNewIssue) + "?title=" + encode("Crash in Playtube " + version) + "&body=" + encode(body);
    bool first = true;
    std::size_t given = 0;
    for (const std::uint64_t address : record.stack) {
        if (given++ == kMaxReportStack) {
            break;
        }
        const std::string piece = encode(first ? "Stack " + hex(relative(address)) : " " + hex(relative(address)));
        if (link.size() + piece.size() > kMaxReportLink) {
            break;
        }
        link += piece;
        first = false;
    }
    return link;
}

std::optional<CrashOfferInfo> takeCrashReport(Settings& settings, std::string_view crashText, const ConsoleInfo& console,
                                              bool& changed) {
    // a file shorter than what was seen is another file (the old one was removed): from its start
    const std::size_t from = settings.crashSeen > static_cast<std::int64_t>(crashText.size())
                                 ? 0
                                 : static_cast<std::size_t>(settings.crashSeen);
    const core::CrashScan scan = core::scanCrashes(crashText, from);
    const auto end = static_cast<std::int64_t>(scan.end);
    if (scan.newest && settings.crashReports && core::versionAtLeast(scan.newest->version, 1, 3)) {
        return CrashOfferInfo{crashIssueLink(*scan.newest, console), end};
    }
    if (end != settings.crashSeen) {
        settings.crashSeen = end;
        changed = true;
    }
    return std::nullopt;
}

}  // namespace playtube::app
