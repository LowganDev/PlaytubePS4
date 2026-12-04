#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace playtube::core {

// One fault as the handler of core/signals.cpp wrote it to crash.txt.
struct CrashRecord {
    std::string version;  // of the app that crashed, "2.4.0"
    std::int64_t time = 0;  // seconds since 1970, as written
    int signal = 0;
    std::uint64_t base = 0;         // where the app was loaded
    std::uint64_t address = 0;      // the faulting address
    std::uint64_t instruction = 0;  // the instruction's address (absolute)
    std::vector<std::uint64_t> stack;  // the code addresses found on the stack (absolute)
};

struct CrashScan {
    std::optional<CrashRecord> newest;  // the last complete record at or after `from`
    std::size_t end = 0;                // where the next scan starts
};

// The records of `text` (crash.txt) that start at or after `from`. A record counts once its first line is whole;
// its stack may be missing or cut short (the handler reads the stack, which can fault again and end the app in the
// middle of the line): the addresses read whole are kept. `from` beyond the text gives nothing.
CrashScan scanCrashes(std::string_view text, std::size_t from);

// Whether `version` ("major.minor.patch") is at least major.minor; false when it does not read as a version.
bool versionAtLeast(const std::string& version, int major, int minor);

}  // namespace playtube::core
