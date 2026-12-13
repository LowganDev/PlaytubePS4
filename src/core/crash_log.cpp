#include "core/crash_log.hpp"

namespace playtube::core {

namespace {

// The token after "<key> " in `line` ("" when the key is absent).
std::string_view after(std::string_view line, std::string_view key) {
    std::size_t at = 0;
    while ((at = line.find(key, at)) != std::string_view::npos) {
        const bool starts = at == 0 || line[at - 1] == ' ';
        const std::size_t value = at + key.size();
        if (starts && value < line.size() && line[value] == ' ') {
            const std::size_t end = line.find(' ', value + 1);
            return line.substr(value + 1, end == std::string_view::npos ? std::string_view::npos : end - value - 1);
        }
        at = value;
    }
    return {};
}

bool decimal(std::string_view text, std::int64_t& out) {
    if (text.empty() || text.size() > 18) {
        return false;
    }
    std::int64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + (c - '0');
    }
    out = value;
    return true;
}

bool hex(std::string_view text, std::uint64_t& out) {
    if (text.size() < 3 || text.size() > 18 || text[0] != '0' || text[1] != 'x') {
        return false;
    }
    std::uint64_t value = 0;
    for (const char c : text.substr(2)) {
        unsigned digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<unsigned>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<unsigned>(c - 'a') + 10;
        } else {
            return false;
        }
        value = value * 16 + digit;
    }
    out = value;
    return true;
}

bool parseHead(std::string_view line, CrashRecord& record) {
    std::int64_t signal = 0;
    const std::string_view version = after(line, "Playtube");
    if (version.empty() || !decimal(after(line, "time"), record.time) || !decimal(after(line, "signal"), signal) ||
        signal > 255 || !hex(after(line, "base"), record.base) || !hex(after(line, "address"), record.address) ||
        !hex(after(line, "rip"), record.instruction)) {
        return false;
    }
    record.version = std::string(version);
    record.signal = static_cast<int>(signal);
    return true;
}

constexpr std::string_view kHead = "crash: ";
constexpr std::string_view kStack = "stack:";

}  // namespace

CrashScan scanCrashes(std::string_view text, std::size_t from) {
    CrashScan scan;
    scan.end = text.size();
    if (from >= text.size()) {
        return scan;
    }
    // a record starts at its "crash: " mark, wherever it is: the handler may have died while writing the one before
    // (it reads the stack, which can fault again), leaving a line with no end for the next record to follow
    std::size_t mark = text.find(kHead, from);
    bool cut = false;         // the record before ended in the middle of a line
    std::int64_t cutTime = 0;  // and was written then
    while (mark != std::string_view::npos) {
        const std::size_t next = text.find(kHead, mark + kHead.size());
        const std::string_view body = text.substr(mark, next == std::string_view::npos ? std::string_view::npos : next - mark);
        const std::size_t headEnd = body.find('\n');
        CrashRecord record;
        if (headEnd != std::string_view::npos && parseHead(body.substr(0, headEnd), record)) {
            // its stack line, when there is one; an address cut by the end of the record is left out
            std::size_t stack = body.find("\nstack:", headEnd);
            if (stack != std::string_view::npos) {
                stack += 1 + kStack.size();
                const std::size_t lineEnd = body.find('\n', stack);
                const bool whole = lineEnd != std::string_view::npos;
                std::string_view rest = body.substr(stack, whole ? lineEnd - stack : std::string_view::npos);
                while (!rest.empty()) {
                    const std::size_t space = rest.find(' ');
                    const std::string_view token = rest.substr(0, space);
                    const bool last = space == std::string_view::npos;
                    std::uint64_t value = 0;
                    if (!(last && !whole) && hex(token, value) && record.stack.size() < 64) {
                        record.stack.push_back(value);
                    }
                    rest = last ? std::string_view() : rest.substr(space + 1);
                }
            }
            // glued to a cut record of the same moment: the handler's own fault while it read the stack (up to
            // 1.4.2 it was recorded too), which tells nothing: the record before it is the crash
            const bool echo = cut && scan.newest.has_value() && record.time >= cutTime && record.time - cutTime <= 2;
            cut = next != std::string_view::npos && !body.empty() && body.back() != '\n';
            cutTime = record.time;
            if (!echo) {
                scan.newest = std::move(record);
            }
        } else {
            cut = false;
        }
        mark = next;
    }
    return scan;
}

bool versionAtLeast(const std::string& version, int major, int minor) {
    const std::size_t first = version.find('.');
    if (first == std::string::npos) {
        return false;
    }
    const std::size_t second = version.find('.', first + 1);
    std::int64_t a = 0;
    std::int64_t b = 0;
    if (!decimal(std::string_view(version).substr(0, first), a) ||
        !decimal(std::string_view(version).substr(first + 1, second == std::string::npos ? std::string::npos
                                                                                           : second - first - 1),
                 b)) {
        return false;
    }
    return a > major || (a == major && b >= minor);
}

}  // namespace playtube::core
