#include "app/changelog.hpp"

#include <algorithm>

#include "core/utf.hpp"

namespace playtube::app {

namespace {

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

// `entry` cut to kMaxNoteLength bytes, never inside a character
void bound(std::string& text) {
    if (text.size() > kMaxNoteLength) {
        text = std::string(core::utf8Prefix(text, kMaxNoteLength));
    }
}

}  // namespace

std::vector<Note> parseNotes(std::string_view text) {
    std::vector<Note> entries;
    bool open = false;  // the last entry may take the next line (a wrapped one)
    std::size_t start = 0;
    while (start <= text.size() && entries.size() <= kMaxNoteEntries) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view raw = text.substr(start, end - start);
        start = end + 1;
        const std::string_view line = trim(raw);
        if (line.empty()) {
            open = false;
            continue;
        }
        if (line == "###" || line.compare(0, 4, "### ") == 0) {  // a bare "###" is a heading without text
            const std::string_view title = trim(line.substr(std::min<std::size_t>(4, line.size())));
            open = false;
            if (!title.empty()) {
                entries.push_back({std::string(title), true});
                bound(entries.back().text);
            }
            if (end == text.size()) {
                break;
            }
            continue;
        }
        const bool bullet = line.size() >= 2 && (line[0] == '-' || line[0] == '*') && line[1] == ' ';
        const std::string_view content = bullet ? trim(line.substr(2)) : line;
        if (!bullet && open && !entries.empty()) {
            if (entries.back().text.size() < kMaxNoteLength) {
                entries.back().text += ' ';
                entries.back().text += content;
            }
        } else {
            entries.push_back({std::string(content), false});
        }
        bound(entries.back().text);
        open = true;
        if (end == text.size()) {
            break;
        }
    }
    if (entries.size() > kMaxNoteEntries) {
        entries.resize(kMaxNoteEntries);
    }
    return entries;
}

std::vector<VersionNotes> parseChangelog(std::string_view text) {
    std::vector<VersionNotes> versions;
    std::size_t at = 0;
    // the start of each "## " line
    auto nextHeading = [&text](std::size_t from) {
        while (from < text.size()) {
            if (text.compare(from, 3, "## ") == 0) {
                return from;
            }
            const std::size_t end = text.find('\n', from);
            if (end == std::string_view::npos) {
                break;
            }
            from = end + 1;
        }
        return std::string_view::npos;
    };
    at = nextHeading(0);
    while (at != std::string_view::npos) {
        std::size_t lineEnd = text.find('\n', at);
        if (lineEnd == std::string_view::npos) {
            lineEnd = text.size();
        }
        const std::string_view heading = trim(text.substr(at + 3, lineEnd - at - 3));
        const std::size_t next = lineEnd < text.size() ? nextHeading(lineEnd + 1) : std::string_view::npos;
        const std::size_t bodyStart = std::min(lineEnd + 1, text.size());
        const std::string_view body =
            text.substr(bodyStart, (next == std::string_view::npos ? text.size() : next) - bodyStart);
        VersionNotes version;
        const std::size_t paren = heading.find(" (");
        version.version = std::string(trim(heading.substr(0, paren)));
        if (paren != std::string_view::npos && heading.back() == ')') {
            version.date = std::string(trim(heading.substr(paren + 2, heading.size() - paren - 3)));
        }
        version.entries = parseNotes(body);
        if (!version.version.empty()) {
            versions.push_back(std::move(version));
        }
        at = next;
    }
    return versions;
}

}  // namespace playtube::app
