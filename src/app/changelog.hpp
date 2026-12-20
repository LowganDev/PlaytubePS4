#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace playtube::app {

// One line of a version's notes: an entry, or the heading of the entries that follow ("Features", from a
// "### Features" line).
struct Note {
    std::string text;
    bool heading = false;
    bool operator==(const Note& other) const { return text == other.text && heading == other.heading; }
};

// What a version brought: "1.5.1", its date as the changelog writes it ("2026-12-16", may be empty), its notes.
struct VersionNotes {
    std::string version;
    std::string date;
    std::vector<Note> entries;
};

// Bounds on a text that comes from elsewhere (a release's notes from GitHub).
constexpr std::size_t kMaxNoteEntries = 60;
constexpr std::size_t kMaxNoteLength = 2000;

// The notes of a text: an entry per "- " or "* " line, its wrapped lines joined to it with a space; a text
// without such lines is one entry per paragraph. A "### " line is a heading (left out when empty) that closes the
// entry before it. Bounded by kMaxNoteEntries and kMaxNoteLength.
std::vector<Note> parseNotes(std::string_view text);

// CHANGELOG.md: a version per "## <version> (<date>)" heading, newest first as written, with its notes
// (parseNotes of what follows the heading). Lines before the first version are left out.
std::vector<VersionNotes> parseChangelog(std::string_view text);

}  // namespace playtube::app
